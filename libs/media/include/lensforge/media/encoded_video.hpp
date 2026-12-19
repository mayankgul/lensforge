#pragma once

#include "lensforge/core/video_types.hpp"

#include <chrono>
#include <cstddef>
#include <optional>
#include <vector>

namespace lensforge::media {

struct EncodedVideoAccessUnit {
  core::VideoCodec codec{core::VideoCodec::H264};

  std::vector<std::byte> payload;

  std::optional<std::chrono::nanoseconds> pts{};
  std::optional<std::chrono::nanoseconds> dts{};
  std::optional<std::chrono::nanoseconds> duration{};

  bool is_keyframe{false};
  bool discontinuity{false};
};

} // namespace lensforge::media
