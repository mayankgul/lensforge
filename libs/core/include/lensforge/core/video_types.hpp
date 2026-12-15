#pragma once

#include "result.hpp"
#include <cstdint>

namespace lensforge::core {

struct Resolution {
  std::uint32_t width{};
  std::uint32_t height{};
};

struct FrameRate {
  std::uint32_t numerator{};
  std::uint32_t denominator{1};
};

struct Bitrate {
  std::uint32_t bits_per_second{};
};

enum class VideoCodec : std::uint8_t { H264, H265 };

struct EncoderConfig {
  VideoCodec codec{VideoCodec::H264};
  Resolution resolution{};
  FrameRate frame_rate{};
  Bitrate target_bitrate{};
};

[[nodiscard]]
Result<void> validate_encoder_config(const EncoderConfig &config);

} // namespace lensforge::core
