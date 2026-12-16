#include "lensforge/backends/mock/mock_media_pipeline.hpp"
#include "lensforge/media/pipeline_status.hpp"
#include <expected>

namespace lensforge::backends::mock {

MockMediaPipeline::MockMediaPipeline()
    : capabilities_{.video_modes = {{core::VideoCodec::H264,
                                     {640, 480},
                                     {30, 1},
                                     {250'000},
                                     {2'000'000}},
                                    {core::VideoCodec::H264,
                                     {1280, 720},
                                     {30, 1},
                                     {500'000},
                                     {4'000'000}},
                                    {core::VideoCodec::H264,
                                     {1280, 720},
                                     {60, 1},
                                     {1'000'000},
                                     {6'000'000}},
                                    {core::VideoCodec::H264,
                                     {1920, 1080},
                                     {30, 1},
                                     {1'000'000},
                                     {8'000'000}},
                                    {core::VideoCodec::H265,
                                     {1920, 1080},
                                     {30, 1},
                                     {500'000},
                                     {6'000'000}}},
                    .max_video_streams = 1} {}

core::Result<core::CameraCapabilities> MockMediaPipeline::capabilities() const {
  return capabilities_;
}

media::PipelineStatus MockMediaPipeline::status() const noexcept {
  return status_;
}

core::Result<void>
MockMediaPipeline::configure(const core::EncoderConfig &config) {
  if ((status_.state != media::PipelineState::Unconfigured) &&
      (status_.state != media::PipelineState::Ready)) {
    return std::unexpected(
        core::Error{core::ErrorCode::NotReady,
                    "Pipeline cannot be configured in its current state"});
  }

  const auto result =
      core::validate_encoder_config_for_capabilities(config, capabilities_);

  if (!result) {
    return result;
  }

  status_.configured_encoder = config;
  status_.state = media::PipelineState::Ready;

  return {};
}

core::Result<void> MockMediaPipeline::start() {
  if (status_.state == media::PipelineState::Running) {
    return {};
  }

  if (status_.state != media::PipelineState::Ready) {
    return std::unexpected(core::Error{core::ErrorCode::NotReady,
                                       "Pipeline is not ready to start"});
  }

  if (pending_start_failure_) {
    const auto failure = *pending_start_failure_;
    pending_start_failure_.reset();

    if (failure == MockStartFailure::Unrecoverable) {
      inject_fault();
    }

    return std::unexpected(
        core::Error{core::ErrorCode::HardwareFailure,
                    "Simulated media pipeline start failure"});
  }

  status_.state = media::PipelineState::Running;
  return {};
}

core::Result<void> MockMediaPipeline::stop() {
  switch (status_.state) {
  case media::PipelineState::Unconfigured:
  case media::PipelineState::Ready:
    return {};

  case media::PipelineState::Running:
    status_.state = media::PipelineState::Ready;
    return {};

  case media::PipelineState::Faulted:
    status_ = {};
    pending_start_failure_.reset();
    return {};
  }

  return std::unexpected(
      core::Error{core::ErrorCode::InternalError, "Unknown pipeline state"});
}

void MockMediaPipeline::fail_next_start(MockStartFailure failure) noexcept {
  pending_start_failure_ = failure;
}

void MockMediaPipeline::inject_fault() noexcept {
  status_.state = media::PipelineState::Faulted,
  status_.configured_encoder.reset();
  pending_start_failure_.reset();
}

} // namespace lensforge::backends::mock
