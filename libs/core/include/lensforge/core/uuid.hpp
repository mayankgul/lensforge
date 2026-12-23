#pragma once

#include "lensforge/core/result.hpp"

#include <string>
#include <string_view>

namespace lensforge::core {

[[nodiscard]] Result<std::string> generate_uuid_v4();
[[nodiscard]] bool is_uuid_v4(std::string_view value) noexcept;

} // namespace lensforge::core
