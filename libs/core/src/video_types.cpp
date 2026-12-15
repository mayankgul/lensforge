#include "lensforge/core/video_types.hpp"
#include "lensforge/core/result.hpp"

#include <cstdint>
#include <expected>

namespace lensforge::core {

Result<void> validate_encoder_config(const EncoderConfig &config) {
  if (config.resolution.width == 0 || config.resolution.height == 0) {
    return std::unexpected(Error{ErrorCode::InvalidArgument,
                                 "Resolution dimensions must be positive"});
  }

  if (config.frame_rate.numerator == 0 || config.frame_rate.denominator == 0) {
    return std::unexpected(
        Error{ErrorCode::InvalidArgument,
              "Frame rate numerator and denominator must be positive"});
  }

  if (config.target_bitrate.bits_per_second == 0) {
    return std::unexpected(
        Error{ErrorCode::InvalidArgument, "Target bitrate must be positive"});
  }

  switch (config.codec) {
  case lensforge::core::VideoCodec::H264:
  case lensforge::core::VideoCodec::H265:
    return {};
  }

  return std::unexpected(
      Error{ErrorCode::InvalidArgument, "Unknown video codec"});
}

} // namespace lensforge::core
