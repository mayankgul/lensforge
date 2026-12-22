#pragma once

#include "lensforge/config/application_config.hpp"
#include "lensforge/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace lensforge::config {

inline constexpr std::uint32_t kConfigSchemaVersion{1};
inline constexpr std::size_t kMaxConfigDocumentBytes{64U * 1024U};

[[nodiscard]] core::Result<ApplicationConfig>
parse_config_toml(std::string_view document);

[[nodiscard]] core::Result<std::string>
serialize_config_toml(const ApplicationConfig &settings);

} // namespace lensforge::config
