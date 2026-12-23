#include "lensforge/backends/gstreamer/gstreamer_media_pipeline.hpp"
#include "lensforge/camera/camera_controller.hpp"
#include "lensforge/config/application_config.hpp"
#include "lensforge/config/config_file.hpp"
#include "lensforge/config/config_toml.hpp"
#include "lensforge/config/identity_store.hpp"
#include "lensforge/config/state_directory.hpp"
#include "lensforge/core/device_identity.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/services/rtsp/rtsp_server.hpp"

#include <charconv>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <glib-unix.h>
#include <glib.h>
#include <memory>
#include <optional>
#include <string_view>
#include <sys/stat.h>
#include <system_error>
#include <utility>

namespace {

constexpr std::string_view kFirmwareVersion = "0.1.0";

using MainLoopPtr = std::unique_ptr<GMainLoop, decltype(&g_main_loop_unref)>;

class SourceGuard final {
public:
  explicit SourceGuard(guint id) noexcept : id_{id} {}

  ~SourceGuard() {
    if (id_ != 0) {
      g_source_remove(id_);
    }
  }

  // delete copy constructor and copy assignment operator
  SourceGuard(const SourceGuard &) = delete;
  SourceGuard &operator=(const SourceGuard &) = delete;

  // delete move constructor and move assignment operator
  SourceGuard(const SourceGuard &&) = delete;
  SourceGuard &operator=(const SourceGuard &&) = delete;

  [[nodiscard]] bool valid() const noexcept { return id_ != 0; }

private:
  guint id_;
};

struct ApplicationContext {
  GMainLoop *loop;

  lensforge::camera::CameraController *controller;

  bool monitor_failed{false};
};

gboolean on_shutdown(gpointer user_data) noexcept {
  auto *loop = static_cast<GMainLoop *>(user_data);

  g_main_loop_quit(loop);
  return G_SOURCE_CONTINUE;
}

gboolean monitor_camera(gpointer user_data) noexcept {
  auto &context = *static_cast<ApplicationContext *>(user_data);

  try {
    const auto status = context.controller->status();

    if (status.state == lensforge::camera::ControllerState::Faulted ||
        status.state == lensforge::camera::ControllerState::Stopped) {
      g_printerr("Camera producer is no longer running\n");

      context.monitor_failed = true;

      g_main_loop_quit(context.loop);
    }
  } catch (const std::exception &exception) {
    g_printerr("Camera monitoring failed: %s\n", exception.what());

    context.monitor_failed = true;
    g_main_loop_quit(context.loop);
  } catch (...) {
    g_printerr("Camera monitoring failed\n");

    context.monitor_failed = true;
    g_main_loop_quit(context.loop);
  }

  return G_SOURCE_CONTINUE;
}

enum class StartupMode : std::uint8_t { Run, CheckConfig, DumpConfig, Help };

struct StartupOptions {
  std::optional<std::filesystem::path> config_path;
  std::optional<std::uint16_t> port;

  StartupMode mode{StartupMode::Run};
};

std::unexpected<lensforge::core::Error> invalid_argument(std::string message) {
  return std::unexpected(lensforge::core::Error{
      lensforge::core::ErrorCode::InvalidArgument, std::move(message)});
}

lensforge::core::Result<StartupOptions> parse_arguments(int argc,
                                                        char *argv[]) {
  StartupOptions options{};

  if (argc == 2) {
    const std::string_view argument{argv[1]};

    if (argument == "--help" || argument == "-h") {
      options.mode = StartupMode::Help;
      return options;
    }
  }

  for (int idx = 1; idx < argc; ++idx) {
    const std::string_view argument{argv[idx]};

    if (argument == "--config") {
      if (options.config_path) {
        return invalid_argument("Duplicate --config option");
      }

      if (idx + 1 >= argc) {
        return invalid_argument("Missing configuration file path");
      }

      const std::string_view value{argv[++idx]};

      if (value.empty() || value.starts_with("--")) {
        return invalid_argument("Missing configuration file path");
      }

      options.config_path = std::filesystem::path{value};
    } else if (argument == "--port") {
      if (options.port) {
        return invalid_argument("Duplicate --port option");
      }

      if (idx + 1 >= argc) {
        return invalid_argument("Missing RTSP port");
      }

      const std::string_view value{argv[++idx]};

      unsigned int port{};

      const auto [end, error] =
          std::from_chars(value.data(), value.data() + value.size(), port);

      if (error != std::errc{} || end != value.data() + value.size() ||
          port > 65535U) {
        return invalid_argument("Invalid RTSP port");
      }

      options.port = static_cast<std::uint16_t>(port);
    } else if (argument == "--check-config" || argument == "--dump-config") {
      if (options.mode != StartupMode::Run) {
        return invalid_argument("Duplicate or conflicting startup modes");
      }

      options.mode = argument == "--check-config" ? StartupMode::CheckConfig
                                                  : StartupMode::DumpConfig;
    } else {
      return invalid_argument("Unknown argument: " + std::string{argument});
    }
  }

  return options;
}

void print_usage() {
  g_print("Usage: lensforge [OPTIONS]\n"
          "\n"
          "Options:\n"
          "  --config PATH     Load a TOML configuration file\n"
          "  --port PORT       Override RTSP port (0-65535)\n"
          "  --check-config    Validate configuration and exit\n"
          "  --dump-config     Print effective TOML and exit\n"
          "  --help, -h        Display this help message\n");
}

lensforge::core::Result<lensforge::config::ApplicationConfig>
build_effective_config(const StartupOptions &options) {
  lensforge::config::ApplicationConfig settings{};

  // config files override compiled defaults
  if (options.config_path) {
    auto loaded = lensforge::config::load_config_file(*options.config_path);

    if (!loaded) {
      return std::unexpected(std::move(loaded.error()));
    }

    settings = std::move(*loaded);
  }

  // explicit CLI arguments override file settings
  if (options.port) {
    settings.rtsp.port = *options.port;
  }

  auto valid = lensforge::config::validate_application_config(settings);
  if (!valid) {
    return std::unexpected(std::move(valid.error()));
  }

  return settings;
}

int run_application(const lensforge::config::ApplicationConfig &settings,
                    const lensforge::core::DeviceIdentity &identity) {
  const auto valid = lensforge::config::validate_application_config(settings);

  if (!valid) {
    g_printerr("Invalid application configuration: %s\n",
               valid.error().message.c_str());
    return 1;
  }

  MainLoopPtr loop{g_main_loop_new(nullptr, FALSE), &g_main_loop_unref};

  if (!loop) {
    g_printerr("Failed to create application loop\n");
    return 1;
  }

  auto controller = std::make_shared<lensforge::camera::CameraController>(
      std::make_unique<
          lensforge::backends::gstreamer::GStreamerMediaPipeline>());

  ApplicationContext context{.loop = loop.get(),
                             .controller = controller.get()};

  const SourceGuard sigint{g_unix_signal_add(SIGINT, &on_shutdown, loop.get())};
  const SourceGuard sigterm{
      g_unix_signal_add(SIGTERM, &on_shutdown, loop.get())};

  if (!sigint.valid() || !sigterm.valid()) {
    g_printerr("Failed to register signal handlers\n");
    return 1;
  }

  g_print("Starting LensForge\n");

  g_print("Device UUID: %s\n", identity.device_id.c_str());
  g_print("Device model: %s\n", identity.model.c_str());
  g_print("Firmware version: %s\n", identity.firmware_version.c_str());

  g_print("Starting synthetic camera\n");

  const auto camera_started = controller->start(settings.encoder);

  if (!camera_started) {
    g_printerr("Camera startup failed: %s\n",
               camera_started.error().message.c_str());

    return 1;
  }

  g_print("Camera producer running\n");

  lensforge::services::rtsp::RtspServer server{controller, settings.rtsp.port};

  const auto rtsp_started = server.start();

  if (!rtsp_started) {
    g_printerr("RTSP startup failed: %s\n",
               rtsp_started.error().message.c_str());

    const auto stopped = controller->stop();

    if (!stopped) {
      g_printerr("Camera cleanup failed: %s\n",
                 stopped.error().message.c_str());
    }

    return 1;
  }

  const SourceGuard monitor{g_timeout_add(250, &monitor_camera, &context)};

  if (!monitor.valid()) {
    g_printerr("Failed to register camera monitor\n");

    server.stop();
    static_cast<void>(controller->stop());
    return 1;
  }

  g_print("RTSP service running\n");
  g_print("Stream: rtsp://127.0.0.1:%u/live\n",
          static_cast<unsigned int>(server.bound_port()));
  g_print("LensForge is running\n");
  g_print("Press Ctrl+C to stop\n");

  std::fflush(stdout);

  g_main_loop_run(loop.get());

  g_print("Stopping LensForge\n");

  // stop network consumption before camera production
  server.stop();

  g_print("RTSP service stopped\n");

  const auto camera_stopped = controller->stop();

  if (!camera_stopped) {
    g_printerr("Camera shutdown reported an error: %s\n",
               camera_stopped.error().message.c_str());
    return 1;
  }

  g_print("Camera producer stopped\n");
  g_print("LensForge stopped\n");

  return context.monitor_failed ? 1 : 0;
}

} // namespace

int main(int argc, char *argv[]) {
  try {
    const auto options = parse_arguments(argc, argv);
    if (!options) {
      g_printerr("Argument error: %s\n"
                 "Run lensforge --help for usage.\n",
                 options.error().message.c_str());

      return 1;
    }

    if (options->mode == StartupMode::Help) {
      print_usage();
      return 0;
    }

    const auto settings = build_effective_config(*options);
    if (!settings) {
      g_printerr("Configuration error: %s\n", settings.error().message.c_str());
      return 1;
    }

    if (options->mode == StartupMode::CheckConfig) {
      g_print("Configuration is valid "
              "(application-level checks only)\n");

      return 0;
    }

    if (options->mode == StartupMode::DumpConfig) {
      const auto document = lensforge::config::serialize_config_toml(*settings);
      if (!document) {
        g_printerr("Serialization error: %s\n",
                   document.error().message.c_str());

        return 1;
      }

      g_print("%s", document->c_str());
      return 0;
    }

    const auto state_directory = lensforge::config::resolve_state_directory();
    if (!state_directory) {
      g_printerr("State directory error: %s\n",
                 state_directory.error().message.c_str());

      return 1;
    }

    // create conventional parent directories if needed
    // identity store creates private final directory
    std::error_code directory_error;

    std::filesystem::create_directories(state_directory->parent_path(),
                                        directory_error);

    if (directory_error) {
      g_printerr("State directory error: %s\n",
                 directory_error.message().c_str());

      return 1;
    }

    const auto identity = lensforge::config::load_or_create_identity(
        *state_directory, kFirmwareVersion);
    if (!identity) {
      g_printerr("Identity error: %s\n", identity.error().message.c_str());
      return 1;
    }

    if (identity->created) {
      g_print("Created permanent device identity\n");
    } else {
      g_print("Loaded permanent device identity\n");
    }

    if (identity->directory_sync_error) {
      g_printerr("Identity durability warning: %s\n",
                 identity->directory_sync_error.message().c_str());
    }

    if (identity->temporary_cleanup_error) {
      g_printerr("Identity temporary file cleanup warning: %s\n",
                 identity->temporary_cleanup_error.message().c_str());
    }

    return run_application(*settings, identity->identity);
  } catch (const std::exception &exception) {
    g_printerr("LensForge fatal error: %s\n", exception.what());
    return 1;
  } catch (...) {
    g_printerr("Unexpected LensForge fatal error\n");
    return 1;
  }
}
