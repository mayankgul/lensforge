#include "lensforge/config/atomic_file.hpp"
#include "lensforge/config/config_file.hpp"
#include "lensforge/config/config_toml.hpp"
#include "lensforge/core/result.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {

class TemporaryDirectory final {
public:
  TemporaryDirectory() {
    std::random_device random;

    for (int attempt = 0; attempt < 32; ++attempt) {
      auto candidate = std::filesystem::temp_directory_path() /
                       ("lensforge-config-" + std::to_string(random()) + "-" +
                        std::to_string(random()));

      if (std::filesystem::create_directory(candidate)) {
        path_ = candidate;
        return;
      }
    }

    throw std::runtime_error("Unable to create temporary directory");
  }

  ~TemporaryDirectory() {
    std::error_code error;

    std::filesystem::remove_all(path_, error);
  }

  TemporaryDirectory(const TemporaryDirectory &) = delete;
  TemporaryDirectory &operator=(const TemporaryDirectory &) = delete;

  [[nodiscard]]
  const std::filesystem::path &path() const noexcept {
    return path_;
  }

private:
  std::filesystem::path path_;
};

void write_document(const std::filesystem::path &path,
                    std::string_view document) {
  std::ofstream output{path, std::ios::binary};

  REQUIRE(output.is_open());

  output.write(document.data(), static_cast<std::streamsize>(document.size()));

  output.close();

  REQUIRE(output.good());
}

std::string read_document(const std::filesystem::path &path) {
  std::ifstream input{path, std::ios::binary};

  REQUIRE(input.is_open());

  return std::string{std::istreambuf_iterator<char>{input},
                     std::istreambuf_iterator<char>{}};
}

void require_saved(
    const lensforge::core::Result<lensforge::config::AtomicWriteReport>
        &result) {
  INFO((result ? "Success" : result.error().message));
  REQUIRE(result.has_value());

  if (result->directory_sync_error) {
    WARN("Directory synchronization failed: "
         << result->directory_sync_error.message());
  }
}

} // namespace

TEST_CASE("Configuration loader reads valid TOML files", "[config][file]") {
  const TemporaryDirectory directory;

  const auto path = directory.path() / "camera settings.toml";

  write_document(path, "schema_version = 1\n"
                       "[encoder]\n"
                       "target_bitrate = 3000000\n"
                       "[rtsp]\n"
                       "port = 9554\n");

  const auto result = lensforge::config::load_config_file(path);

  INFO((result ? "Success" : result.error().message));

  REQUIRE(result.has_value());
  CHECK(result->encoder.target_bitrate.bits_per_second == 3'000'000);
  CHECK(result->encoder.resolution.width == 1280);
  CHECK(result->encoder.resolution.height == 720);
  CHECK(result->rtsp.port == 9554);
}

TEST_CASE("Configuration loader rejects invalid file paths", "[config][file]") {
  const TemporaryDirectory directory;

  auto path = directory.path();

  SECTION("File does not exist") { path /= "missing.toml"; }

  SECTION("Path refers to a directory") {
    // Retain the temporary directory path.
  }

  const auto result = lensforge::config::load_config_file(path);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().message.find(path.string()) != std::string::npos);
}

TEST_CASE("Configuration loader preserves validation errors",
          "[config][file]") {
  const TemporaryDirectory directory;

  const auto path = directory.path() / "invalid.toml";

  auto expected = lensforge::core::ErrorCode::InvalidArgument;

  SECTION("Malformed document") {
    write_document(path, "schema_version = [\n");
  }

  SECTION("Unsupported schema version") {
    write_document(path, "schema_version = 2\n");

    expected = lensforge::core::ErrorCode::Unsupported;
  }

  const auto result = lensforge::config::load_config_file(path);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == expected);
  CHECK(result.error().message.find(path.string()) != std::string::npos);
}

TEST_CASE("Configuration loader enforces document size limits",
          "[config][file]") {
  const TemporaryDirectory directory;

  const auto path = directory.path() / "large.toml";

  std::string document{"schema_version = 1\n"};

  document.resize(lensforge::config::kMaxConfigDocumentBytes, ' ');

  SECTION("Exactly the maximum permitted size") {
    write_document(path, document);

    const auto result = lensforge::config::load_config_file(path);

    INFO((result ? "Success" : result.error().message));

    REQUIRE(result.has_value());
  }

  SECTION("One byte beyond the permitted size") {
    document.push_back(' ');

    write_document(path, document);

    const auto result = lensforge::config::load_config_file(path);

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
  }
}

TEST_CASE("Configuration storage creates private files",
          "[config][file][storage]") {
  const TemporaryDirectory directory;

  const auto path = directory.path() / "camera.toml";

  lensforge::config::ApplicationConfig settings{};

  settings.encoder.resolution = {640, 480};
  settings.encoder.target_bitrate = {1'000'000};
  settings.rtsp.port = 9554;

  REQUIRE_FALSE(std::filesystem::exists(path));

  const auto saved = lensforge::config::save_config_file(path, settings);

  require_saved(saved);
  REQUIRE(std::filesystem::is_regular_file(path));

  const auto permissions = std::filesystem::status(path).permissions() &
                           std::filesystem::perms::mask;

  const auto expected_permissions =
      std::filesystem::perms::owner_read | std::filesystem::perms::owner_write;

  CHECK(permissions == expected_permissions);

  const auto loaded = lensforge::config::load_config_file(path);

  INFO((loaded ? "Success" : loaded.error().message));
  REQUIRE(loaded.has_value());

  CHECK(loaded->encoder.resolution.width == 640);
  CHECK(loaded->encoder.resolution.height == 480);
  CHECK(loaded->encoder.target_bitrate.bits_per_second == 1'000'000);
  CHECK(loaded->rtsp.port == 9554);
}

TEST_CASE("Configuration storage atomically replaces snapshots",
          "[config][file][storage]") {
  const TemporaryDirectory directory;

  const auto path = directory.path() / "camera.toml";

  lensforge::config::ApplicationConfig original{};

  require_saved(lensforge::config::save_config_file(path, original));

  const auto original_document = read_document(path);

  // Keep the previous file open across replacement.
  std::ifstream previous{path, std::ios::binary};

  REQUIRE(previous.is_open());

  auto updated = original;

  updated.encoder.resolution = {1920, 1080};
  updated.encoder.target_bitrate = {4'000'000};
  updated.rtsp.port = 9554;

  require_saved(lensforge::config::save_config_file(path, updated));

  const std::string previous_contents{std::istreambuf_iterator<char>{previous},
                                      std::istreambuf_iterator<char>{}};

  // An already-open reader retains the old snapshot.
  CHECK(previous_contents == original_document);

  // Newly opened readers see the replacement.
  CHECK(read_document(path) != original_document);

  const auto loaded = lensforge::config::load_config_file(path);

  REQUIRE(loaded.has_value());
  CHECK(loaded->encoder.resolution.width == 1920);
  CHECK(loaded->encoder.resolution.height == 1080);
  CHECK(loaded->encoder.target_bitrate.bits_per_second == 4'000'000);
  CHECK(loaded->rtsp.port == 9554);
}

TEST_CASE(
    "Configuration storage preserves existing files on validation failure",
    "[config][file][storage]") {
  const TemporaryDirectory directory;

  const auto path = directory.path() / "camera.toml";

  lensforge::config::ApplicationConfig settings{};

  require_saved(lensforge::config::save_config_file(path, settings));

  const auto original_document = read_document(path);

  auto expected = lensforge::core::ErrorCode::InvalidArgument;

  SECTION("Invalid resolution") { settings.encoder.resolution.width = 0; }

  SECTION("Unsupported codec") {
    settings.encoder.codec = lensforge::core::VideoCodec::H265;

    expected = lensforge::core::ErrorCode::Unsupported;
  }

  const auto saved = lensforge::config::save_config_file(path, settings);

  REQUIRE_FALSE(saved.has_value());
  CHECK(saved.error().code == expected);

  // Existing contents must remain untouched.
  CHECK(read_document(path) == original_document);
  CHECK(lensforge::config::load_config_file(path).has_value());
}

TEST_CASE(
    "Configuration storage cleans temporary files after failed replacement",
    "[config][file][storage]") {
  const TemporaryDirectory directory;

  const auto blocked = directory.path() / "blocked.toml";

  // A regular file cannot atomically replace a directory.
  REQUIRE(std::filesystem::create_directory(blocked));

  const lensforge::config::ApplicationConfig settings{};

  const auto saved = lensforge::config::save_config_file(blocked, settings);

  REQUIRE_FALSE(saved.has_value());
  CHECK(saved.error().code == lensforge::core::ErrorCode::InternalError);
  CHECK(std::filesystem::is_directory(blocked));

  // The original directory must be the only entry.
  CHECK(std::distance(std::filesystem::directory_iterator{directory.path()},
                      std::filesystem::directory_iterator{}) == 1);
}

TEST_CASE("Configuration storage requires an existing parent directory",
          "[config][file][storage]") {
  const TemporaryDirectory directory;

  const auto missing = directory.path() / "missing";

  const auto path = missing / "camera.toml";

  const lensforge::config::ApplicationConfig settings{};

  const auto saved = lensforge::config::save_config_file(path, settings);

  REQUIRE_FALSE(saved.has_value());
  CHECK_FALSE(std::filesystem::exists(missing));
  CHECK_FALSE(std::filesystem::exists(path));
}

TEST_CASE("Configuration storage does not overwrite symbolic link targets",
          "[config][file][storage]") {
  const TemporaryDirectory directory;

  const auto target = directory.path() / "original.toml";

  const auto link = directory.path() / "camera.toml";

  const lensforge::config::ApplicationConfig original{};

  require_saved(lensforge::config::save_config_file(target, original));

  const auto original_document = read_document(target);

  std::filesystem::create_symlink(target, link);

  REQUIRE(std::filesystem::is_symlink(link));

  auto updated = original;

  updated.rtsp.port = 9554;

  require_saved(lensforge::config::save_config_file(link, updated));

  // The directory entry is replaced, not followed.
  CHECK_FALSE(std::filesystem::is_symlink(link));
  CHECK(std::filesystem::is_regular_file(link));
  CHECK(read_document(target) == original_document);

  const auto loaded = lensforge::config::load_config_file(link);

  REQUIRE(loaded.has_value());
  CHECK(loaded->rtsp.port == 9554);
}

TEST_CASE("Atomic file storage supports multiple write chunks",
          "[config][file][storage]") {
  const TemporaryDirectory directory;

  const auto path = directory.path() / "document";

  std::string contents(150'000, 'x');

  contents.back() = 'z';

  require_saved(lensforge::config::atomic_replace_file(path, contents));

  CHECK(read_document(path) == contents);

  // generic storage primitive also supports
  // replacing document with empty contents
  require_saved(lensforge::config::atomic_replace_file(path, ""));
  CHECK(read_document(path).empty());
}

TEST_CASE("Atomic file storage rejects invalid destination names",
          "[config][file][storage]") {
  const TemporaryDirectory directory;

  std::filesystem::path path;

  SECTION("Empty path") { path.clear(); }
  SECTION("Current directory") { path = "."; }
  SECTION("Parent directory") { path = ".."; }
  SECTION("Reserved temporary filename") {
    path = directory.path() / ".lensforge-reserved";
  }

  const auto saved = lensforge::config::atomic_replace_file(path, "contents");

  REQUIRE_FALSE(saved.has_value());
  CHECK(saved.error().code == lensforge::core::ErrorCode::InvalidArgument);
}
