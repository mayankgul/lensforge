#pragma once

#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include "lensforge/media/encoded_video.hpp"
#include "lensforge/media/encoded_video_source.hpp"
#include "lensforge/media/media_pipeline.hpp"
#include "lensforge/media/pipeline_status.hpp"

#include <chrono>
#include <memory>
#include <optional>

namespace lensforge::backends::gstreamer {

class GStreamerMediaPipeline final : public media::IMediaPipeline,
                                     public media::IEncodedVideoSource {
public:
  GStreamerMediaPipeline();
  ~GStreamerMediaPipeline() override;

  [[nodiscard]] core::Result<core::CameraCapabilities>
  capabilities() const override;

  [[nodiscard]] media::PipelineStatus status() const noexcept override;

  [[nodiscard]] core::Result<void>
  configure(const core::EncoderConfig &config) override;

  [[nodiscard]] core::Result<void> start() override;
  [[nodiscard]] core::Result<void> stop() override;

  [[nodiscard]] core::Result<std::optional<media::EncodedVideoAccessUnit>>
  read_video(std::chrono::milliseconds timeout) override;

private:
  struct Impl;

  std::unique_ptr<Impl> impl_;
};

} // namespace lensforge::backends::gstreamer
