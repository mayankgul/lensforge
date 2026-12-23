#pragma once

#include "lensforge/core/device_identity.hpp"
#include "lensforge/core/result.hpp"

#include <filesystem>
#include <string_view>
#include <system_error>

namespace lensforge::config {

struct IdentityLoadReport {
  core::DeviceIdentity identity;
  bool created{false};

  std::error_code directory_sync_error{};
  std::error_code temporary_cleanup_error{};
};

[[nodiscard]] core::Result<IdentityLoadReport>
load_or_create_identity(const std::filesystem::path &state_directory,
                        std::string_view firmware_version);

} // namespace lensforge::config
