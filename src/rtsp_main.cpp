#include "lensforge/backends/gstreamer/gstreamer_media_pipeline.hpp"
#include "lensforge/camera/camera_controller.hpp"
#include "lensforge/core/video_types.hpp"
#include "lensforge/services/rtsp/rtsp_server.hpp"

#include <charconv>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <glib-unix.h>
#include <glib.h>

#include <memory>
#include <string_view>
#include <sys/stat.h>
#include <system_error>

namespace {

using MainLoopPtr = std::unique_ptr<GMainLoop, decltype(&g_main_loop_unref)>;

constexpr lensforge::core::EncoderConfig kEncoderConfig{
    .codec = lensforge::core::VideoCodec::H264,
    .resolution = {1280, 720},
    .frame_rate = {30, 1},
    .target_bitrate = {2'000'000}};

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

int run_application(std::uint16_t port) {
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
  g_print("Starting synthetic camera\n");

  const auto camera_started = controller->start(kEncoderConfig);

  if (!camera_started) {
    g_printerr("Camera startup failed: %s\n",
               camera_started.error().message.c_str());

    return 1;
  }

  g_print("Camera producer running\n");

  lensforge::services::rtsp::RtspServer server{controller, port};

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
  unsigned int port = 8554;

  if (argc != 1) {
    if (argc != 3 || std::string_view{argv[1]} != "--port") {
      g_printerr("Usage: lensforge [--port PORT]\n");
      return 1;
    }

    const std::string_view value{argv[2]};

    const auto [end, error] =
        std::from_chars(value.data(), value.data() + value.size(), port);

    if (error != std::errc{} || end != value.data() + value.size() ||
        port > 65535U) {
      g_printerr("Invalid RTSP port\n");
      return 1;
    }
  }

  try {
    return run_application(static_cast<std::uint16_t>(port));
  } catch (const std::exception &exception) {
    g_printerr("LensForge fatal error: %s\n", exception.what());
    return 1;
  } catch (...) {
    g_printerr("Unexpected LensForge fatal error\n");
    return 1;
  }
}
