#include "lensforge/core/video_types.hpp"

#include <catch2/catch_test_macros.hpp>

namespace {

lensforge::core::EncoderConfig make_valid_config() {
  return lensforge::core::EncoderConfig{.codec =
                                            lensforge::core::VideoCodec::H264,
                                        .resolution = {1920, 1080},
                                        .frame_rate = {30, 1},
                                        .target_bitrate = {4'000'000}};
}

} // namespace

TEST_CASE("Valid encoder configuration is accepted", "[core][video]") {
  const auto config = make_valid_config();
  const auto result = lensforge::core::validate_encoder_config(config);

  REQUIRE(result.has_value());
}

TEST_CASE("Invalid resolution is rejected", "[core][video]") {
  auto config = make_valid_config();

  SECTION("Zero width") { config.resolution.width = 0; }
  SECTION("Zero height") { config.resolution.height = 0; }

  const auto result = lensforge::core::validate_encoder_config(config);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
}

TEST_CASE("Invalid frame rate is rejected", "[core][video]") {
  auto config = make_valid_config();

  SECTION("Zero numerator") { config.frame_rate.numerator = 0; }
  SECTION("Zero denominator") { config.frame_rate.denominator = 0; }

  const auto result = lensforge::core::validate_encoder_config(config);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
}

TEST_CASE("Zero target bitrate is rejected", "[core][video]") {
  auto config = make_valid_config();
  config.target_bitrate.bits_per_second = 0;

  const auto result = lensforge::core::validate_encoder_config(config);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
}

TEST_CASE("Fractional frame rates are accepted", "[core][video]") {
  auto config = make_valid_config();

  config.frame_rate = {30000, 1001};

  const auto result = lensforge::core::validate_encoder_config(config);

  REQUIRE(result.has_value());
}

TEST_CASE("Unknown video codec is rejected", "[core][video]") {
  auto config = make_valid_config();

  config.codec = static_cast<lensforge::core::VideoCodec>(5);

  const auto result = lensforge::core::validate_encoder_config(config);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::InvalidArgument);
}
