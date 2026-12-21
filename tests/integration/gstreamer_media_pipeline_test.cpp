#include "lensforge/backends/gstreamer/gstreamer_media_pipeline.hpp"
#include "lensforge/camera/camera_controller.hpp"
#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include "lensforge/media/encoded_video.hpp"
#include "lensforge/media/pipeline_status.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>

namespace {

lensforge::core::EncoderConfig make_valid_config() {
  return lensforge::core::EncoderConfig{.codec =
                                            lensforge::core::VideoCodec::H264,
                                        .resolution = {640, 480},
                                        .frame_rate = {30, 1},
                                        .target_bitrate = {1'000'000}};
}

template <typename T>
void require_success(const lensforge::core::Result<T> &result) {
  INFO((result ? "Success" : result.error().message));

  REQUIRE(result.has_value());
}

bool has_annex_b_start_code(
    const lensforge::media::EncodedVideoAccessUnit &unit) {
  const auto &data = unit.payload;

  if (data.size() < 4) {
    return false;
  }

  const bool three_byte_start_code = data[0] == std::byte{0x00} &&
                                     data[1] == std::byte{0x00} &&
                                     data[2] == std::byte{0x01};

  const bool four_byte_start_code =
      data[0] == std::byte{0x00} && data[1] == std::byte{0x00} &&
      data[2] == std::byte{0x00} && data[3] == std::byte{0x01};

  return three_byte_start_code || four_byte_start_code;
}

} // namespace

TEST_CASE("GStreamer pipeline implements the media lifecycle",
          "[integration][gstreamer]") {
  lensforge::backends::gstreamer::GStreamerMediaPipeline pipeline;

  CHECK(pipeline.status().state ==
        lensforge::media::PipelineState::Unconfigured);

  const auto capabilities = pipeline.capabilities();

  require_success(capabilities);

  CHECK(
      lensforge::core::validate_camera_capabilities(*capabilities).has_value());

  const auto premature_start = pipeline.start();

  REQUIRE_FALSE(premature_start.has_value());

  CHECK(premature_start.error().code == lensforge::core::ErrorCode::NotReady);

  require_success(pipeline.configure(make_valid_config()));
  CHECK(pipeline.status().state == lensforge::media::PipelineState::Ready);

  require_success(pipeline.start());
  CHECK(pipeline.status().state == lensforge::media::PipelineState::Running);

  require_success(pipeline.start());

  const auto reconfigure = pipeline.configure(make_valid_config());
  REQUIRE_FALSE(reconfigure.has_value());
  CHECK(reconfigure.error().code == lensforge::core::ErrorCode::NotReady);

  require_success(pipeline.stop());
  CHECK(pipeline.status().state == lensforge::media::PipelineState::Ready);

  CHECK(pipeline.status().configured_encoder.has_value());

  require_success(pipeline.stop());
}

TEST_CASE("GStreamer pipeline rejects unsupported operations",
          "[integration][gstreamer]") {
  lensforge::backends::gstreamer::GStreamerMediaPipeline pipeline;

  auto config = make_valid_config();
  config.codec = lensforge::core::VideoCodec::H265;

  const auto configuration = pipeline.configure(config);
  REQUIRE_FALSE(configuration.has_value());

  CHECK(configuration.error().code == lensforge::core::ErrorCode::Unsupported);
  CHECK(pipeline.status().state ==
        lensforge::media::PipelineState::Unconfigured);

  const auto read_result = pipeline.read_video(std::chrono::milliseconds(100));
  REQUIRE_FALSE(read_result.has_value());

  CHECK(read_result.error().code == lensforge::core::ErrorCode::NotReady);

  const auto invalid_timeout =
      pipeline.read_video(std::chrono::milliseconds(-1));
  REQUIRE_FALSE(invalid_timeout.has_value());
  CHECK(invalid_timeout.error().code ==
        lensforge::core::ErrorCode::InvalidArgument);
}

TEST_CASE("GStreamer pipeline delivers encoded H264 video",
          "[integration][gstreamer]") {
  lensforge::backends::gstreamer::GStreamerMediaPipeline pipeline;

  require_success(pipeline.configure(make_valid_config()));
  require_success(pipeline.start());

  const auto first = pipeline.read_video(std::chrono::seconds(3));
  require_success(first);
  REQUIRE(first->has_value());

  const auto &first_unit = first->value();

  CHECK(first_unit.codec == lensforge::core::VideoCodec::H264);
  CHECK_FALSE(first_unit.payload.empty());
  CHECK(has_annex_b_start_code(first_unit));
  CHECK(first_unit.is_keyframe);

  REQUIRE(first_unit.pts.has_value());

  INFO("First access unit size : " << first_unit.payload.size());
  INFO("First PTS              : " << first_unit.pts->count());

  const auto second = pipeline.read_video(std::chrono::seconds(3));
  require_success(second);
  REQUIRE(second->has_value());

  const auto &second_unit = second->value();
  CHECK_FALSE(second_unit.payload.empty());
  CHECK(has_annex_b_start_code(second_unit));

  REQUIRE(second_unit.pts.has_value());
  CHECK(second_unit.pts->count() > first_unit.pts->count());

  require_success(pipeline.stop());
}

TEST_CASE("GStreamer pipeline can restart after stopping",
          "[integration][gstreamer]") {
  lensforge::backends::gstreamer::GStreamerMediaPipeline pipeline;

  require_success(pipeline.configure(make_valid_config()));

  for (int cycle = 0; cycle < 2; ++cycle) {
    require_success(pipeline.start());

    const auto result = pipeline.read_video(std::chrono::seconds(3));
    require_success(result);
    REQUIRE(result->has_value());
    CHECK_FALSE(result->value().payload.empty());

    require_success(pipeline.stop());
    CHECK(pipeline.status().state == lensforge::media::PipelineState::Ready);
  }
}

TEST_CASE("Camera controller distributes real GStreamer video",
          "[integraion][gstreamer][controller]") {
  lensforge::camera::CameraController controller{std::make_unique<
      lensforge::backends::gstreamer::GStreamerMediaPipeline>()};

  // start before creating any subscriptions
  require_success(controller.start(make_valid_config()));
  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Running);

  const auto first = controller.subscribe();
  const auto second = controller.subscribe();

  require_success(first);
  require_success(second);

  const auto first_delivery = (*first)->read(std::chrono::seconds{3});

  require_success(first_delivery);
  REQUIRE(first_delivery.has_value());

  const auto &first_unit = first_delivery->value().unit;

  CHECK(first_unit->codec == lensforge::core::VideoCodec::H264);
  CHECK(first_unit->is_keyframe);
  CHECK_FALSE(first_unit->payload.empty());

  CHECK(has_annex_b_start_code(*first_unit));

  REQUIRE(first_unit->pts.has_value());

  const auto second_delivery = (*second)->read(std::chrono::seconds{3});

  require_success(second_delivery);

  REQUIRE(second_delivery->has_value());

  const auto &second_unit = second_delivery->value().unit;

  CHECK(second_unit->is_keyframe);
  CHECK(has_annex_b_start_code(*second_unit));

  // disconnect one consumer
  (*first)->close();

  // remaining consumer must continue receiving video
  const auto next = (*second)->read(std::chrono::seconds{3});

  require_success(next);

  REQUIRE(next->has_value());

  CHECK_FALSE(next->value().unit->payload.empty());

  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Running);

  require_success(controller.stop());

  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Stopped);

  CHECK_FALSE((*second)->read(std::chrono::milliseconds{0}).has_value());
}
