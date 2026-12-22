#include "lensforge/config/config_toml.hpp"

#include <string>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

namespace {

template <typename T>
void require_success(const lensforge::core::Result<T> &result) {
  INFO((result ? "Success" : result.error().message));
  REQUIRE(result.has_value());
}

void check_same_config(const lensforge::config::ApplicationConfig &first,
                       const lensforge::config::ApplicationConfig &second) {
  CHECK(first.encoder.codec == second.encoder.codec);
  CHECK(first.encoder.resolution.width == second.encoder.resolution.width);
  CHECK(first.encoder.resolution.height == second.encoder.resolution.height);
  CHECK(first.encoder.frame_rate.numerator ==
        second.encoder.frame_rate.numerator);
  CHECK(first.encoder.frame_rate.denominator ==
        second.encoder.frame_rate.denominator);
  CHECK(first.encoder.target_bitrate.bits_per_second ==
        second.encoder.target_bitrate.bits_per_second);
  CHECK(first.rtsp.port == second.rtsp.port);
}

} // namespace

TEST_CASE("TOML configuration supports compiled defaults", "[config][toml]") {
  const auto result =
      lensforge::config::parse_config_toml("schema_version = 1\n");

  require_success(result);
  check_same_config(*result, lensforge::config::ApplicationConfig{});
}

TEST_CASE("TOML configuration supports partial overrides", "[config][toml]") {
  constexpr auto document = R"(
        schema_version = 1

        [encoder]
        target_bitrate = 3000000

        [rtsp]
        port = 9554
    )";

  const auto result = lensforge::config::parse_config_toml(document);

  require_success(result);

  lensforge::config::ApplicationConfig expected{};

  expected.encoder.target_bitrate = {3'000'000};
  expected.rtsp.port = 9554;

  check_same_config(*result, expected);
}

TEST_CASE("TOML configuration parses complete documents", "[config][toml]") {
  constexpr auto document = R"(
        # LensForge configuration
        schema_version = 1

        [encoder]
        codec = "h264"
        width = 1920
        height = 1080
        fps_numerator = 60
        fps_denominator = 2
        target_bitrate = 4_000_000

        [rtsp]
        port = 0
    )";

  const auto result = lensforge::config::parse_config_toml(document);

  require_success(result);

  CHECK(result->encoder.codec == lensforge::core::VideoCodec::H264);
  CHECK(result->encoder.resolution.width == 1920);
  CHECK(result->encoder.resolution.height == 1080);
  CHECK(result->encoder.frame_rate.numerator == 60);
  CHECK(result->encoder.frame_rate.denominator == 2);
  CHECK(result->encoder.target_bitrate.bits_per_second == 4'000'000);
  CHECK(result->rtsp.port == 0);
}

TEST_CASE("TOML configuration rejects malformed documents", "[config][toml]") {
  constexpr std::string_view documents[]{"schema_version = [\n",

                                         "schema_version = 1\n"
                                         "schema_version = 1\n",

                                         "schema_version = 1\n"
                                         "[rtsp]\n"
                                         "port = 8554\n"
                                         "port = 9554\n"};

  for (const auto document : documents) {
    INFO(document);

    const auto result = lensforge::config::parse_config_toml(document);

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
  }
}

TEST_CASE("TOML configuration validates schema versions", "[config][toml]") {
  SECTION("Missing or malformed version") {
    constexpr std::string_view documents[]{"",
                                           "[rtsp]\nport = 8554\n",
                                           "schema_version = \"1\"\n",
                                           "schema_version = 1.0\n",
                                           "schema_version = true\n",
                                           "schema_version = 0\n",
                                           "schema_version = -1\n"};

    for (const auto document : documents) {
      INFO(document);

      const auto result = lensforge::config::parse_config_toml(document);

      REQUIRE_FALSE(result.has_value());
      CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
    }
  }

  SECTION("Unsupported future version") {
    const auto result =
        lensforge::config::parse_config_toml("schema_version = 2\n");

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == lensforge::core::ErrorCode::Unsupported);
  }
}

TEST_CASE("TOML configuration rejects unknown settings", "[config][toml]") {
  constexpr std::string_view documents[]{"schema_version = 1\n"
                                         "unknown = true\n",

                                         "schema_version = 1\n"
                                         "[encoder]\n"
                                         "widht = 1920\n",

                                         "schema_version = 1\n"
                                         "[rtsp]\n"
                                         "prot = 8554\n",

                                         "schema_version = 1\n"
                                         "[unknown]\n"
                                         "enabled = true\n"};

  for (const auto document : documents) {
    INFO(document);

    const auto result = lensforge::config::parse_config_toml(document);

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
  }
}

TEST_CASE("TOML configuration rejects incorrect value types",
          "[config][toml]") {
  constexpr std::string_view documents[]{"schema_version = 1\n"
                                         "encoder = 123\n",

                                         "schema_version = 1\n"
                                         "rtsp = []\n",

                                         "schema_version = 1\n"
                                         "[encoder]\n"
                                         "codec = 264\n",

                                         "schema_version = 1\n"
                                         "[encoder]\n"
                                         "width = \"1280\"\n",

                                         "schema_version = 1\n"
                                         "[encoder]\n"
                                         "height = true\n",

                                         "schema_version = 1\n"
                                         "[rtsp]\n"
                                         "port = 8554.0\n",

                                         "schema_version = 1\n"
                                         "[rtsp]\n"
                                         "port = \"8554\"\n"};

  for (const auto document : documents) {
    INFO(document);

    const auto result = lensforge::config::parse_config_toml(document);

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
  }
}

TEST_CASE("TOML configuration checks integer ranges", "[config][toml]") {
  SECTION("Out-of-range integers") {
    constexpr std::string_view documents[]{"schema_version = 1\n"
                                           "[rtsp]\n"
                                           "port = -1\n",

                                           "schema_version = 1\n"
                                           "[rtsp]\n"
                                           "port = 65536\n",

                                           "schema_version = 1\n"
                                           "[encoder]\n"
                                           "width = -1\n",

                                           "schema_version = 1\n"
                                           "[encoder]\n"
                                           "target_bitrate = 4294967296\n"};

    for (const auto document : documents) {
      INFO(document);

      const auto result = lensforge::config::parse_config_toml(document);

      REQUIRE_FALSE(result.has_value());
      CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
    }
  }

  SECTION("Maximum port") {
    const auto result =
        lensforge::config::parse_config_toml("schema_version = 1\n"
                                             "[rtsp]\n"
                                             "port = 65535\n");

    require_success(result);
    CHECK(result->rtsp.port == 65535);
  }
}

TEST_CASE("TOML configuration enforces application validation",
          "[config][toml]") {
  SECTION("Invalid encoder settings") {
    constexpr std::string_view documents[]{"schema_version = 1\n"
                                           "[encoder]\n"
                                           "width = 0\n",

                                           "schema_version = 1\n"
                                           "[encoder]\n"
                                           "fps_denominator = 0\n",

                                           "schema_version = 1\n"
                                           "[encoder]\n"
                                           "target_bitrate = 0\n",

                                           "schema_version = 1\n"
                                           "[encoder]\n"
                                           "codec = \"unknown\"\n"};

    for (const auto document : documents) {
      INFO(document);

      const auto result = lensforge::config::parse_config_toml(document);

      REQUIRE_FALSE(result.has_value());
      CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
    }
  }

  SECTION("Unsupported service codec") {
    const auto result =
        lensforge::config::parse_config_toml("schema_version = 1\n"
                                             "[encoder]\n"
                                             "codec = \"h265\"\n");

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == lensforge::core::ErrorCode::Unsupported);
  }
}

TEST_CASE("TOML configuration supports round-trip serialization",
          "[config][toml]") {
  lensforge::config::ApplicationConfig original{};

  SECTION("Default configuration") {
    // Retain compiled defaults.
  }

  SECTION("Non-default configuration") {
    original.encoder.resolution = {1920, 1080};
    original.encoder.frame_rate = {60, 2};
    original.encoder.target_bitrate = {4'000'000};
    original.rtsp.port = 0;
  }

  const auto serialized = lensforge::config::serialize_config_toml(original);

  require_success(serialized);
  CHECK_FALSE(serialized->empty());

  const auto parsed = lensforge::config::parse_config_toml(*serialized);

  require_success(parsed);
  check_same_config(original, *parsed);
}

TEST_CASE("TOML serializer rejects invalid configurations", "[config][toml]") {
  lensforge::config::ApplicationConfig settings{};

  SECTION("Invalid domain settings") {
    settings.encoder.resolution.width = 0;

    const auto result = lensforge::config::serialize_config_toml(settings);

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
  }

  SECTION("Unsupported codec") {
    settings.encoder.codec = lensforge::core::VideoCodec::H265;

    const auto result = lensforge::config::serialize_config_toml(settings);

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == lensforge::core::ErrorCode::Unsupported);
  }
}

TEST_CASE("TOML configuration rejects oversized documents", "[config][toml]") {
  const std::string document(lensforge::config::kMaxConfigDocumentBytes + 1,
                             ' ');

  const auto result = lensforge::config::parse_config_toml(document);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
}
