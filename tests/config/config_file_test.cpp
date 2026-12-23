#include "lensforge/config/config_file.hpp"
#include "lensforge/config/config_toml.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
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
