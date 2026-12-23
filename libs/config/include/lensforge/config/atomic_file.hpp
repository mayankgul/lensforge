#pragma once

#include "lensforge/core/result.hpp"

#include <cstdint>
#include <filesystem>
#include <string_view>
#include <system_error>

namespace lensforge::config {

enum class AtomicCreateOutcome : std::uint8_t { Created, AlreadyExists };

struct AtomicCreateReport {
  AtomicCreateOutcome outcome{AtomicCreateOutcome::AlreadyExists};

  std::error_code directory_sync_error{};
  std::error_code temporary_cleanup_error{};
};

struct AtomicWriteReport {
  // non-zero error means replacement succeede
  // but directory synchronization failed
  std::error_code directory_sync_error{};
};

[[nodiscard]] core::Result<AtomicCreateReport>
atomic_create_file(const std::filesystem::path &destination,
                   std::string_view contents);

[[nodiscard]] core::Result<AtomicWriteReport>
atomic_replace_file(const std::filesystem::path &destination,
                    std::string_view contents);

} // namespace lensforge::config
