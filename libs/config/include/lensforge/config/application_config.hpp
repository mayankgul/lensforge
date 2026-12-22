#pragma once

#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include <cstdint>

namespace lensforge::config {

struct RtspConfig {
  std::uint16_t port{8554};
};

struct ApplicationConfig {
  core::EncoderConfig encoder{.codec = core::VideoCodec::H264,
                              .resolution = {1280, 720},
                              .frame_rate = {30, 1},
                              .target_bitrate = {2'000'000}};

  RtspConfig rtsp{};
};

[[nodiscard]] core::Result<void>
validate_application_config(const ApplicationConfig &config);

[[nodiscard]] core::Result<void> validate_application_config_for_capabilities(
    const ApplicationConfig &config,
    const core::CameraCapabilities &capabilities);

} // namespace lensforge::config
