#pragma once

#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"

#include <cstdint>
#include <vector>

namespace lensforge::core {

struct VideoMode {
  VideoCodec codec{VideoCodec::H264};
  Resolution resolution{};
  FrameRate frame_rate{};
  Bitrate min_bitrate{};
  Bitrate max_bitrate{};
};

struct CameraCapabilities {
  std::vector<VideoMode> video_modes;
  std::uint32_t max_video_streams{};
};

[[nodiscard]]
Result<void>
validate_camera_capabilities(const CameraCapabilities &capabilities);

Result<void> validate_encoder_config_for_capabilities(
    const EncoderConfig &config, const CameraCapabilities &capabilities);

} // namespace lensforge::core
