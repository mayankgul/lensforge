#pragma once

#include "lensforge/core/result.hpp"

#include <filesystem>

namespace lensforge::config {

[[nodiscard]] core::Result<std::filesystem::path> resolve_state_directory();

} // namespace lensforge::config
