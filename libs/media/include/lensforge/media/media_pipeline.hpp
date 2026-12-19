#pragma once

#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include "pipeline_status.hpp"

namespace lensforge::media {

class IMediaPipeline {
public:
  // delete copy constructor and copy assignment operator
  IMediaPipeline(const IMediaPipeline &) = delete;
  IMediaPipeline &operator=(const IMediaPipeline &) = delete;

  virtual ~IMediaPipeline() = default;

  // delete move constructor and move assignment operator
  IMediaPipeline(IMediaPipeline &&) = delete;
  IMediaPipeline &operator=(IMediaPipeline &&) = delete;

  // return capabilities advertised by backend
  [[nodiscard]]
  virtual core::Result<core::CameraCapabilities> capabilities() const = 0;

  // return snapshot of current pipeline state
  [[nodiscard]] virtual PipelineStatus status() const noexcept = 0;

  // validate and accept encoder config
  // only allowed while Unconfigured or Ready
  [[nodiscard]]
  virtual core::Result<void> configure(const core::EncoderConfig &config) = 0;

  // start a configured media pipeline
  // calling start on Running pipeline is a no-op
  [[nodiscard]] virtual core::Result<void> start() = 0;

  // stop media processing
  // may also attempt recovery from a Faulted state
  [[nodiscard]] virtual core::Result<void> stop() = 0;

protected:
  IMediaPipeline() = default;
};

} // namespace lensforge::media
