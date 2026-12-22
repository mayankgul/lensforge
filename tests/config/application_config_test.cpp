#include "catch2/internal/catch_section.hpp"
#include "lensforge/config/application_config.hpp"
#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"

#include <catch2/catch_test_macros.hpp>

namespace {

lensforge::core::CameraCapabilities make_capabilities() {
  return lensforge::core::CameraCapabilities{
      .video_modes = {lensforge::core::VideoMode{
          .codec = lensforge::core::VideoCodec::H264,
          .resolution = {1280, 720},
          .frame_rate = {30, 1},
          .min_bitrate = {500'000},
          .max_bitrate = {4'000'000}}},
      .max_video_streams = 1};
}

} // namespace

TEST_CASE("Default application configuration is valid", "[config]") {
  const lensforge::config::ApplicationConfig settings{};

  CHECK(settings.encoder.codec == lensforge::core::VideoCodec::H264);
  CHECK(settings.encoder.resolution.width == 1280);
  CHECK(settings.encoder.resolution.height == 720);
  CHECK(settings.encoder.frame_rate.numerator == 30);
  CHECK(settings.encoder.frame_rate.denominator == 1);
  CHECK(settings.encoder.target_bitrate.bits_per_second == 2'000'000);
  CHECK(settings.rtsp.port == 8554);
  CHECK(lensforge::config::validate_application_config(settings).has_value());
}

TEST_CASE("Application configuration rejects invalid encoder settings",
          "[config]") {
  lensforge::config::ApplicationConfig settings{};

  SECTION("Invalid resolution") { settings.encoder.resolution.width = 0; }
  SECTION("Invalid frame rate") { settings.encoder.frame_rate.denominator = 0; }
  SECTION("Invalid bitrate") {
    settings.encoder.target_bitrate.bits_per_second = 0;
  }
  SECTION("Unknown codec") {
    settings.encoder.codec = static_cast<lensforge::core::VideoCodec>(5);
  }

  const auto result = lensforge::config::validate_application_config(settings);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
}

TEST_CASE("Application configuration rejects unsupported service codecs",
          "[config]") {
  lensforge::config::ApplicationConfig settings{};
  settings.encoder.codec = lensforge::core::VideoCodec::H265;

  // H265 is valid in the underlying domain model
  REQUIRE(
      lensforge::core::validate_encoder_config(settings.encoder).has_value());

  // current RTSP service cannot consume H265
  const auto result = lensforge::config::validate_application_config(settings);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::Unsupported);
}

TEST_CASE("Application configuration supports automatic RTSP port allocation",
          "[config]") {
  lensforge::config::ApplicationConfig settings{};

  SECTION("Automatic allocation") { settings.rtsp.port = 0; }
  SECTION("Explicit port") { settings.rtsp.port = 9554; }
  SECTION("Maximum representable port") { settings.rtsp.port = 65535; }

  CHECK(lensforge::config::validate_application_config(settings).has_value());
}

TEST_CASE("Application configuration accepts supported camera capabilities",
          "[config]") {
  lensforge::config::ApplicationConfig settings{};

  const auto capabilities = make_capabilities();

  SECTION("Default encoder settings") {
    // use default configuration
  }

  SECTION("Equivalent rational frame rate") {
    settings.encoder.frame_rate = {60, 2};
  }

  SECTION("Minimum supported bitrate") {
    settings.encoder.target_bitrate = {500'000};
  }

  SECTION("Maximum supported bitrate") {
    settings.encoder.target_bitrate = {4'000'000};
  }

  const auto result =
      lensforge::config::validate_application_config_for_capabilities(
          settings, capabilities);

  INFO((result ? "Success" : result.error().message));
  REQUIRE(result.has_value());
}

TEST_CASE("Application configuration rejects unsupported camera capabilities",
          "[config]") {
  lensforge::config::ApplicationConfig settings{};

  const auto capabilities = make_capabilities();

  SECTION("Unsupported resolution") {
    settings.encoder.resolution = {1920, 1080};
  }

  SECTION("Unsupported frame rate") { settings.encoder.frame_rate = {60, 1}; }
  SECTION("Bitrate below supported range") {
    settings.encoder.target_bitrate = {100'000};
  }
  SECTION("Bitrate above supported range") {
    settings.encoder.target_bitrate = {5'000'000};
  }

  // these settings are valid at application level
  REQUIRE(lensforge::config::validate_application_config(settings).has_value());

  // but unsupported by this camera
  const auto result =
      lensforge::config::validate_application_config_for_capabilities(
          settings, capabilities);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::Unsupported);
}

TEST_CASE("Application configuration propogates malformed capability errors",
          "[config]") {
  const lensforge::config::ApplicationConfig settings{};

  auto capabilities = make_capabilities();

  // advertises a video mode but supports zero streams
  capabilities.max_video_streams = 0;

  const auto result =
      lensforge::config::validate_application_config_for_capabilities(
          settings, capabilities);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InternalError);
}
