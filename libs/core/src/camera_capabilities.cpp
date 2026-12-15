#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include <expected>

namespace lensforge::core {

namespace {

bool resolutions_match(const Resolution &lhs, const Resolution &rhs) {
  return (lhs.width == rhs.width) && (lhs.height == rhs.height);
}

bool frame_rates_match(const FrameRate &lhs, const FrameRate &rhs) {
  return (static_cast<std::uint64_t>(lhs.numerator) * rhs.denominator) ==
         (static_cast<std::uint64_t>(rhs.numerator) * lhs.denominator);
}

bool video_mode_matches(const EncoderConfig &config, const VideoMode &mode) {
  return (config.codec == mode.codec) &&
         resolutions_match(config.resolution, mode.resolution) &&
         frame_rates_match(config.frame_rate, mode.frame_rate) &&
         (config.target_bitrate.bits_per_second >=
          mode.min_bitrate.bits_per_second) &&
         (config.target_bitrate.bits_per_second <=
          mode.max_bitrate.bits_per_second);
}

} // namespace

Result<void>
validate_camera_capabilities(const CameraCapabilities &capabilities) {
  const bool has_video_modes = !capabilities.video_modes.empty();
  const bool can_stream = capabilities.max_video_streams > 0;

  if (has_video_modes != can_stream) {
    return std::unexpected(
        Error{ErrorCode::InternalError,
              "Video modes and maximum stream count are inconsistent"});
  }

  for (const auto &mode : capabilities.video_modes) {
    const EncoderConfig config{.codec = mode.codec,
                               .resolution = mode.resolution,
                               .frame_rate = mode.frame_rate,
                               .target_bitrate = mode.min_bitrate};

    const auto result = validate_encoder_config(config);

    if (!result.has_value()) {
      return std::unexpected(
          Error{ErrorCode::InternalError,
                "Invalid advertised video mode: " + result.error().message});
    }

    if (mode.max_bitrate.bits_per_second < mode.min_bitrate.bits_per_second) {
      return std::unexpected(
          Error{ErrorCode::InternalError,
                "Maximum bitrate is lower than minimum bitrate"});
    }
  }

  return {};
}

Result<void> validate_encoder_config_for_capabilities(
    const EncoderConfig &config, const CameraCapabilities &capabilities) {
  auto result = validate_encoder_config(config);

  if (!result.has_value()) {
    return result;
  }

  result = validate_camera_capabilities(capabilities);

  if (!result.has_value()) {
    return result;
  }

  for (const auto &mode : capabilities.video_modes) {
    if (video_mode_matches(config, mode)) {
      return {};
    }
  }

  return std::unexpected(
      Error{ErrorCode::Unsupported,
            "Encoder configuration is not supported by the camera"});
}

} // namespace lensforge::core
