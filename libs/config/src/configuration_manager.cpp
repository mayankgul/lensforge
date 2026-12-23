#include "lensforge/config/configuration_manager.hpp"
#include "lensforge/config/application_config.hpp"
#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"

#include <expected>
#include <limits>
#include <mutex>
#include <utility>

namespace lensforge::config {

namespace {

std::unexpected<core::Error> not_ready(const char *message) {
  return std::unexpected(core::Error{core::ErrorCode::NotReady, message});
}

} // namespace

bool ConfigurationManager::matches(ConfigRevision revision,
                                   ConfigPhase phase) const noexcept {
  return status_.phase == phase && status_.desired &&
         status_.desired->revision == revision;
}

core::Result<ConfigRevision>
ConfigurationManager::request(const ApplicationConfig &settings) {
  const std::scoped_lock lock{mutex_};

  if (status_.phase == ConfigPhase::Applying) {
    return not_ready("Configuration application is in progress");
  }

  const ConfigRevision previous =
      status_.desired ? status_.desired->revision : 0;

  if (previous == std::numeric_limits<ConfigRevision>::max()) {
    return std::unexpected(
        core::Error{core::ErrorCode::InternalError,
                    "Configuration revision space exhausted"});
  }

  const auto revision = previous + 1;

  status_.desired = ConfigSnapshot{revision, settings};
  status_.phase = ConfigPhase::Requested;
  status_.error.reset();

  return revision;
}

core::Result<void>
ConfigurationManager::accept(ConfigRevision revision,
                             const core::CameraCapabilities &capabilities) {
  const std::scoped_lock lock{mutex_};

  if (!matches(revision, ConfigPhase::Requested)) {
    return not_ready("Configuration request is not awaiting acceptance");
  }

  auto valid = validate_application_config_for_capabilities(
      status_.desired->settings, capabilities);

  if (!valid) {
    status_.error = valid.error();
    status_.phase = ConfigPhase::Rejected;

    return valid;
  }

  status_.accepted = status_.desired;
  status_.phase = ConfigPhase::Pending;
  status_.error.reset();

  return {};
}

core::Result<ConfigSnapshot>
ConfigurationManager::begin_apply(ConfigRevision revision) {
  const std::scoped_lock lock{mutex_};

  if (!matches(revision, ConfigPhase::Pending) || !status_.accepted ||
      status_.accepted->revision != revision) {
    return not_ready("Configuration revision is not pending application");
  }

  status_.phase = ConfigPhase::Applying;

  return *status_.accepted;
}

core::Result<void>
ConfigurationManager::confirm_applied(ConfigRevision revision) {
  const std::scoped_lock lock{mutex_};

  if (!matches(revision, ConfigPhase::Applying) || !status_.accepted ||
      status_.accepted->revision != revision) {
    return not_ready("Configuration revision is not being applied");
  }

  status_.applied = status_.accepted;
  status_.phase = ConfigPhase::Applied;
  status_.error.reset();

  return {};
}

core::Result<void>
ConfigurationManager::fail_apply(ConfigRevision revision, core::Error error,
                                 PreviousAppliedState previous) {
  const std::scoped_lock lock{mutex_};

  if (!matches(revision, ConfigPhase::Applying)) {
    return not_ready("Configuration revision is not being applied");
  }

  status_.error = std::move(error);

  if (previous != PreviousAppliedState::StillActive) {
    status_.applied.reset();
  }

  status_.phase = ConfigPhase::ApplyFailed;

  return {};
}

core::Result<void>
ConfigurationManager::invalidate_applied(ConfigRevision revision) {
  const std::scoped_lock lock{mutex_};

  if (!status_.applied || status_.applied->revision != revision) {
    return not_ready("Configuration revision is not currently applied");
  }

  status_.applied.reset();

  if (status_.phase == ConfigPhase::Applied) {
    status_.phase = ConfigPhase::Inactive;
  }

  return {};
}

ConfigStatus ConfigurationManager::status() const {
  const std::scoped_lock lock{mutex_};

  return status_;
}

} // namespace lensforge::config
