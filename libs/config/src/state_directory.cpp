#include "lensforge/config/state_directory.hpp"
#include "lensforge/core/result.hpp"

#include <cstdlib>
#include <expected>
#include <filesystem>

namespace lensforge::config {

core::Result<std::filesystem::path> resolve_state_directory() {
  const char *override_path = std::getenv("LENSFORGE_STATE_DIR");
  if (override_path != nullptr) {
    const std::filesystem::path path{override_path};

    if (!path.is_absolute()) {
      return std::unexpected(
          core::Error{core::ErrorCode::InvalidArgument,
                      "LENSFORGE_STATE_DIR must be an absolute path"});
    }

    return path;
  }

#if defined(__linux__)
  const char *xdg_state = std::getenv("XDG_STATE_HOME");

  if (xdg_state != nullptr) {
    const std::filesystem::path path{xdg_state};

    if (path.is_absolute()) {
      return path / "lensforge";
    }
  }
#endif

  const char *home = std::getenv("HOME");

  if (home == nullptr || !std::filesystem::path{home}.is_absolute()) {
    return std::unexpected(
        core::Error{core::ErrorCode::NotReady,
                    "Unable to resolve the user's home directory"});
  }

#if defined(__APPLE__)
  return std::filesystem::path{home} / "Library" / "Application Support" /
         "LensForge";
#elif defined(__linux__)
  return std::filesystem::path{home} / ".local" / "state" / "lensforge";
#else
  return std::unexpected(core::Error{core::ErrorCode::Unsupported,
                                     "Unsupported state directory platform"});
#endif
}

} // namespace lensforge::config
