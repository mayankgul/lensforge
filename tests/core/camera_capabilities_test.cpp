#include <catch2/catch_test_macros.hpp>

#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"

namespace {

lensforge::core::EncoderConfig make_valid_config() {
  return lensforge::core::EncoderConfig{.codec =
                                            lensforge::core::VideoCodec::H264,
                                        .resolution = {1920, 1080},
                                        .frame_rate = {30, 1},
                                        .target_bitrate = {4'000'000}};
}

lensforge::core::CameraCapabilities make_capabilities() {
  return lensforge::core::CameraCapabilities{
      .video_modes = {{.codec = lensforge::core::VideoCodec::H264,
                       .resolution = {1920, 1080},
                       .frame_rate = {30, 1},
                       .min_bitrate = {500'000},
                       .max_bitrate = {8'000'000}},
                      {.codec = lensforge::core::VideoCodec::H264,
                       .resolution = {1280, 720},
                       .frame_rate = {60, 1},
                       .min_bitrate = {500'000},
                       .max_bitrate = {4'000'000}}},
      .max_video_streams = 2};
}

} // namespace

TEST_CASE("Supported encoder configuration is accepted",
          "[core][capabilities]") {
  const auto capabilities = make_capabilities();
  const auto config = make_valid_config();

  const auto result = lensforge::core::validate_encoder_config_for_capabilities(
      config, capabilities);

  REQUIRE(result.has_value());
}

TEST_CASE("Unsupported video modes are rejected", "[core][capabilities]") {
  const auto capabilities = make_capabilities();
  auto config = make_valid_config();

  SECTION("Unsupported codec") {
    config.codec = lensforge::core::VideoCodec::H265;
  }

  SECTION("Unsupported resolution") { config.resolution = {3840, 2160}; }
  SECTION("Unsupported frame rate") { config.frame_rate = {120, 1}; }

  SECTION("Unsupported combination of supported settings") {
    config.resolution = {1920, 1080};
    config.frame_rate = {60, 1};
  }

  const auto result = lensforge::core::validate_encoder_config_for_capabilities(
      config, capabilities);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::Unsupported);
}

TEST_CASE("Bitrate boundaries are accepted", "[core][capabilities]") {
  const auto capabilities = make_capabilities();
  auto config = make_valid_config();

  SECTION("Minimum bitrate") { config.target_bitrate = {500'000}; }
  SECTION("Maximum bitrate") { config.target_bitrate = {8'000'000}; }

  const auto result = lensforge::core::validate_encoder_config_for_capabilities(
      config, capabilities);

  REQUIRE(result.has_value());
}

TEST_CASE("Bitrates outside supported range are rejected",
          "[core][capabilities]") {
  const auto capabilities = make_capabilities();
  auto config = make_valid_config();

  SECTION("Below minimum") { config.target_bitrate = {499'999}; }
  SECTION("Above maximum") { config.target_bitrate = {8'000'001}; }

  const auto result = lensforge::core::validate_encoder_config_for_capabilities(
      config, capabilities);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::Unsupported);
}

TEST_CASE("Equivalent rational frame rates are accepted",
          "[core][capabilities]") {
  auto capabilities = make_capabilities();
  auto config = make_valid_config();

  capabilities.video_modes.front().frame_rate = {30'000, 1'001};
  config.frame_rate = {60'000, 2'002};

  const auto result = lensforge::core::validate_encoder_config_for_capabilities(
      config, capabilities);

  REQUIRE(result.has_value());
}

TEST_CASE("Invalid domain configuration is rejected before capability matching",
          "[core][capabilities]") {
  const auto capabilities = make_capabilities();
  auto config = make_valid_config();

  config.frame_rate.denominator = 0;

  const auto result = lensforge::core::validate_encoder_config_for_capabilities(
      config, capabilities);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
}

TEST_CASE("Malformed camera capabilities are rejected",
          "[core][capabilities]") {
  auto capabilities = make_capabilities();

  SECTION("Invalid frame rate") {
    capabilities.video_modes.front().frame_rate.denominator = 0;
  }

  SECTION("Inverted bitrate range") {
    capabilities.video_modes.front().min_bitrate = {10'000'000};
  }

  SECTION("Video modes without available streams") {
    capabilities.max_video_streams = 0;
  }

  SECTION("Available streams without video modes") {
    capabilities.video_modes.clear();
  }

  const auto result =
      lensforge::core::validate_camera_capabilities(capabilities);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InternalError);
}

TEST_CASE("Camera without video capabilities rejects encoder configuration",
          "[core][capabilities]") {
  const lensforge::core::CameraCapabilities capabilities{};
  const auto config = make_valid_config();

  REQUIRE(
      lensforge::core::validate_camera_capabilities(capabilities).has_value());

  const auto result = lensforge::core::validate_encoder_config_for_capabilities(
      config, capabilities);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::Unsupported);
}

TEST_CASE("H265 is accepted when advertised by the backend",
          "[core][capabilities]") {
  auto capabilities = make_capabilities();
  auto config = make_valid_config();

  capabilities.video_modes.front().codec = lensforge::core::VideoCodec::H265;
  config.codec = lensforge::core::VideoCodec::H265;

  const auto result = lensforge::core::validate_encoder_config_for_capabilities(
      config, capabilities);

  REQUIRE(result.has_value());
}
