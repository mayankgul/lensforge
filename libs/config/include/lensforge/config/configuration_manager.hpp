#pragma once

#include "lensforge/config/application_config.hpp"
#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"

#include <cstdint>
#include <mutex>
#include <optional>

namespace lensforge::config {

using ConfigRevision = std::uint64_t;

struct ConfigSnapshot {
  ConfigRevision revision{};
  ApplicationConfig settings{};
};

enum class ConfigPhase : std::uint8_t {
  Empty,
  Requested,
  Rejected,
  Pending,
  Applying,
  Applied,
  ApplyFailed,
  Inactive
};

enum class PreviousAppliedState : std::uint8_t { Unconfirmed, StillActive };

struct ConfigStatus {
  ConfigPhase phase{ConfigPhase::Empty};

  std::optional<ConfigSnapshot> desired{};
  std::optional<ConfigSnapshot> accepted{};
  std::optional<ConfigSnapshot> applied{};

  std::optional<core::Error> error{};
};

class ConfigurationManager final {
public:
  ConfigurationManager() = default;
  ~ConfigurationManager() = default;

  // delete copy constructor and copy assignment operator
  ConfigurationManager(const ConfigurationManager &) = delete;
  ConfigurationManager &operator=(const ConfigurationManager &) = delete;

  // delete move constructor and move assignment operator
  ConfigurationManager(const ConfigurationManager &&) = delete;
  ConfigurationManager &operator=(const ConfigurationManager &&) = delete;

  [[nodiscard]] core::Result<ConfigRevision>
  request(const ApplicationConfig &settings);

  [[nodiscard]] core::Result<void>
  accept(ConfigRevision revision, const core::CameraCapabilities &capabilities);

  [[nodiscard]] core::Result<ConfigSnapshot>
  begin_apply(ConfigRevision revision);

  [[nodiscard]] core::Result<void> confirm_applied(ConfigRevision revision);

  [[nodiscard]] core::Result<void>
  fail_apply(ConfigRevision revision, core::Error error,
             PreviousAppliedState previous = PreviousAppliedState::Unconfirmed);

  [[nodiscard]] core::Result<void> invalidate_applied(ConfigRevision revision);

  [[nodiscard]] ConfigStatus status() const;

private:
  [[nodiscard]] bool matches(ConfigRevision revision,
                             ConfigPhase phase) const noexcept;

  mutable std::mutex mutex_;
  ConfigStatus status_{};
};

} // namespace lensforge::config
