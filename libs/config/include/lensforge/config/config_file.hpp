#pragma once

#include "lensforge/config/application_config.hpp"
#include "lensforge/core/result.hpp"

#include <filesystem>

namespace lensforge::config {

[[nodiscard]] core::Result<ApplicationConfig>
load_config_file(const std::filesystem::path &path);

}
