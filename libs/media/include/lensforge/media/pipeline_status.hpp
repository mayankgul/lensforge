#pragma once

#include "lensforge/core/video_types.hpp"

#include <cstdint>
#include <optional>

namespace lensforge::media {

enum class PipelineState : std::uint8_t {
  Unconfigured,
  Ready,
  Running,
  Faulted
};

struct PipelineStatus {
  PipelineState state{PipelineState::Unconfigured};
  std::optional<core::EncoderConfig> configured_encoder{};
};

} // namespace lensforge::media
