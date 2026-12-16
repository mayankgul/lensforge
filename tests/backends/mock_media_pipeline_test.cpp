#include "lensforge/backends/mock/mock_media_pipeline.hpp"
#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include "lensforge/media/pipeline_status.hpp"

#include <catch2/catch_test_macros.hpp>
#include <numbers>

namespace {

lensforge::core::EncoderConfig make_valid_config() {
  return lensforge::core::EncoderConfig{.codec =
                                            lensforge::core::VideoCodec::H264,
                                        .resolution = {1920, 1080},
                                        .frame_rate = {30, 1},
                                        .target_bitrate = {4'000'000}};
}

void check_configuration(const lensforge::media::PipelineStatus &status,
                         const lensforge::core::EncoderConfig &expected) {
  REQUIRE(status.configured_encoder.has_value());

  const auto &actual = *status.configured_encoder;

  CHECK(actual.codec == expected.codec);
  CHECK(actual.resolution.width == expected.resolution.width);
  CHECK(actual.resolution.height == expected.resolution.height);
  CHECK(actual.frame_rate.numerator == expected.frame_rate.numerator);
  CHECK(actual.frame_rate.denominator == expected.frame_rate.denominator);

  CHECK(actual.target_bitrate.bits_per_second ==
        expected.target_bitrate.bits_per_second);
}

} // namespace

TEST_CASE("Mock pipeline reports valid capabilities", "[backend][mock]") {
  const lensforge::backends::mock::MockMediaPipeline pipeline;

  const auto result = pipeline.capabilities();

  REQUIRE(result.has_value());

  CHECK(result->video_modes.size() == 5);
  CHECK(result->max_video_streams == 1);

  CHECK(lensforge::core::validate_camera_capabilities(*result).has_value());

  CHECK(pipeline.status().state ==
        lensforge::media::PipelineState::Unconfigured);

  CHECK_FALSE(pipeline.status().configured_encoder.has_value());
}

TEST_CASE("Mock pipeline cannot start without configuration",
          "[backend][mock]") {
  lensforge::backends::mock::MockMediaPipeline pipeline;

  const auto result = pipeline.start();

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::NotReady);

  CHECK(pipeline.stop().has_value());

  CHECK(pipeline.status().state ==
        lensforge::media::PipelineState::Unconfigured);
}

TEST_CASE("Mock pipeline supports a complete lifecycle", "[backend][mock]") {
  lensforge::backends::mock::MockMediaPipeline pipeline;

  const auto config = make_valid_config();

  REQUIRE(pipeline.configure(config).has_value());

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Ready);
  check_configuration(pipeline.status(), config);

  REQUIRE(pipeline.start().has_value());

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Running);
  check_configuration(pipeline.status(), config);

  // starting an already running pipeline is a no-op
  REQUIRE(pipeline.start().has_value());
  CHECK(pipeline.status().state == lensforge::media::PipelineState::Running);

  REQUIRE(pipeline.stop().has_value());

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Ready);
  check_configuration(pipeline.status(), config);

  // stopping an already stopped pipeline is a no-op
  REQUIRE(pipeline.stop().has_value());
  CHECK(pipeline.status().state == lensforge::media::PipelineState::Ready);
}

TEST_CASE("Rejected configuration preservers existing pipeline state",
          "[backend][mock]") {
  lensforge::backends::mock::MockMediaPipeline pipeline;

  const auto original_config = make_valid_config();
  auto rejected_config = original_config;

  auto expected_error = lensforge::core::ErrorCode::InvalidArgument;

  SECTION("Invalid resolution") { rejected_config.resolution.width = 0; }

  SECTION("Unsupported resolution") {
    rejected_config.resolution = {3840, 2160};
    expected_error = lensforge::core::ErrorCode::Unsupported;
  }

  SECTION("Unsupported frame rate combination") {
    rejected_config.frame_rate = {60, 1};
    expected_error = lensforge::core::ErrorCode::Unsupported;
  }

  const auto initial_result = pipeline.configure(rejected_config);

  REQUIRE_FALSE(initial_result.has_value());
  CHECK(initial_result.error().code == expected_error);

  CHECK(pipeline.status().state ==
        lensforge::media::PipelineState::Unconfigured);

  CHECK_FALSE(pipeline.status().configured_encoder.has_value());

  REQUIRE(pipeline.configure(original_config).has_value());

  const auto result = pipeline.configure(rejected_config);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == expected_error);

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Ready);
  check_configuration(pipeline.status(), original_config);
}

TEST_CASE("Mock pipeline supports reconfiguration while stopped",
          "[backend][mock]") {
  lensforge::backends::mock::MockMediaPipeline pipeline;

  const auto original_config = make_valid_config();

  REQUIRE(pipeline.configure(original_config).has_value());

  auto new_config = original_config;

  new_config.codec = lensforge::core::VideoCodec::H265;
  new_config.target_bitrate = {3'000'000};

  REQUIRE(pipeline.configure(new_config).has_value());

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Ready);
  check_configuration(pipeline.status(), new_config);
}

TEST_CASE("Mock pipeline rejects configuration while running",
          "[backend][mock]") {
  lensforge::backends::mock::MockMediaPipeline pipeline;

  const auto config = make_valid_config();

  REQUIRE(pipeline.configure(config).has_value());
  REQUIRE(pipeline.start().has_value());

  auto new_config = config;
  new_config.target_bitrate = {2'000'000};

  const auto result = pipeline.configure(new_config);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::NotReady);

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Running);
  check_configuration(pipeline.status(), config);

  REQUIRE(pipeline.stop().has_value());
}

TEST_CASE("Mock pipeline retains configuration after recoverable start failure",
          "[backend][mock]") {
  lensforge::backends::mock::MockMediaPipeline pipeline;

  const auto config = make_valid_config();

  REQUIRE(pipeline.configure(config).has_value());

  pipeline.fail_next_start(
      lensforge::backends::mock::MockStartFailure::Recoverable);

  const auto result = pipeline.start();

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::HardwareFailure);

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Ready);
  check_configuration(pipeline.status(), config);

  // injected failure is consumed by the previous attempt
  REQUIRE(pipeline.start().has_value());

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Running);

  REQUIRE(pipeline.stop().has_value());
}

TEST_CASE("Mock pipeline recovers from unrecoverable start failure",
          "[backend][mock]") {
  lensforge::backends::mock::MockMediaPipeline pipeline;

  const auto config = make_valid_config();

  REQUIRE(pipeline.configure(config).has_value());

  pipeline.fail_next_start(
      lensforge::backends::mock::MockStartFailure::Unrecoverable);

  const auto result = pipeline.start();

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::HardwareFailure);

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Faulted);
  CHECK_FALSE(pipeline.status().configured_encoder.has_value());

  const auto start_result = pipeline.start();

  REQUIRE_FALSE(start_result.has_value());
  CHECK(start_result.error().code == lensforge::core::ErrorCode::NotReady);

  const auto configure_result = pipeline.configure(config);

  REQUIRE_FALSE(configure_result.has_value());
  CHECK(configure_result.error().code == lensforge::core::ErrorCode::NotReady);

  REQUIRE(pipeline.stop().has_value());

  CHECK(pipeline.status().state ==
        lensforge::media::PipelineState::Unconfigured);

  CHECK_FALSE(pipeline.status().configured_encoder.has_value());

  REQUIRE(pipeline.configure(config).has_value());
  REQUIRE(pipeline.start().has_value());

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Running);

  REQUIRE(pipeline.stop().has_value());
}

TEST_CASE("Mock pipeline recovers from a runtime fault", "[backend][mock]") {
  lensforge::backends::mock::MockMediaPipeline pipeline;

  const auto config = make_valid_config();

  REQUIRE(pipeline.configure(config).has_value());
  REQUIRE(pipeline.start().has_value());

  pipeline.inject_fault();

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Faulted);
  CHECK_FALSE(pipeline.status().configured_encoder.has_value());

  REQUIRE(pipeline.stop().has_value());

  CHECK(pipeline.status().state ==
        lensforge::media::PipelineState::Unconfigured);

  REQUIRE(pipeline.configure(config).has_value());
  REQUIRE(pipeline.start().has_value());

  CHECK(pipeline.status().state == lensforge::media::PipelineState::Running);

  REQUIRE(pipeline.stop().has_value());
}
