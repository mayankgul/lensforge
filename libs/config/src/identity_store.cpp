#include "lensforge/config/identity_store.hpp"
#include "lensforge/config/atomic_file.hpp"
#include "lensforge/core/device_identity.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/uuid.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <sys/_types/_s_ifmt.h>
#include <sys/fcntl.h>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>
#include <utility>

namespace lensforge::config {

namespace {

constexpr auto kIdentityFilename = "identity.uuid";
constexpr std::size_t kUuidLength = 36;
constexpr std::size_t kDocumentLength = kUuidLength + 1;

std::unexpected<core::Error> identity_error(core::ErrorCode code,
                                            const std::filesystem::path &path,
                                            std::string message) {
  return std::unexpected(core::Error{code, "Identity '" + path.string() +
                                               "': " + std::move(message)});
}

std::string system_error_message(int error) {
  return std::error_code{error, std::generic_category()}.message();
}

class ReadDescriptor final {
public:
  explicit ReadDescriptor(int descriptor) noexcept : descriptor_{descriptor} {}

  ~ReadDescriptor() {
    if (descriptor_ >= 0) {
      static_cast<void>(::close(descriptor_));
    }
  }

  // delete copy constructor and copy assignment operator
  ReadDescriptor(const ReadDescriptor &) = delete;
  ReadDescriptor &operator=(const ReadDescriptor &) = delete;

  // delete move constructor and move assignment operator
  ReadDescriptor(const ReadDescriptor &&) = delete;
  ReadDescriptor &operator=(const ReadDescriptor &&) = delete;

  [[nodiscard]] int get() const noexcept { return descriptor_; }

private:
  int descriptor_;
};

core::Result<void> ensure_state_directory(const std::filesystem::path &path) {
  if (path.empty() || !path.is_absolute() ||
      path.native().find('\0') != std::string::npos) {
    return identity_error(core::ErrorCode::InvalidArgument, path,
                          "Expected an absolute state directory path");
  }

  // application's parent state directory must exist
  if (::mkdir(path.c_str(), S_IRWXU) != 0) {
    const int error = errno;

    if (error != EEXIST) {
      return identity_error(core::ErrorCode::InternalError, path,
                            system_error_message(error));
    }
  }

  struct stat information{};

  if (::lstat(path.c_str(), &information) != 0) {
    const int error = errno;

    return identity_error(core::ErrorCode::InternalError, path,
                          system_error_message(error));
  }

  if (!S_ISDIR(information.st_mode) || information.st_uid != ::geteuid() ||
      (information.st_mode & (S_IRWXG | S_IRWXO)) != 0 ||
      (information.st_mode & S_IRWXU) != S_IRWXU) {
    return identity_error(core::ErrorCode::InvalidArgument, path,
                          "State directory must be owner controlled "
                          "with private permissions (0700)");
  }

  return {};
}

core::Result<std::optional<std::string>>
read_identity(const std::filesystem::path &path) {
  ReadDescriptor file{
      ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};

  if (file.get() < 0) {
    const int error = errno;

    if (error == ENOENT) {
      return std::optional<std::string>{};
    }

    return identity_error(core::ErrorCode::InternalError, path,
                          system_error_message(error));
  }

  struct stat information{};

  if (::fstat(file.get(), &information) != 0) {
    const int error = errno;

    return identity_error(core::ErrorCode::InternalError, path,
                          system_error_message(error));
  }

  if (!S_ISREG(information.st_mode) || information.st_uid != ::geteuid() ||
      (information.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
    return identity_error(core::ErrorCode::InvalidArgument, path,
                          "Expected a private, owner-controller regular file");
  }

  // one extra bytes detects oversized documents
  std::array<char, kDocumentLength + 1> buffer{};

  std::size_t used{};

  while (used < buffer.size()) {
    const auto count =
        ::read(file.get(), buffer.data() + used, buffer.size() - used);

    if (count < 0) {
      const int error = errno;

      if (error == EINTR) {
        continue;
      }

      return identity_error(core::ErrorCode::InternalError, path,
                            system_error_message(error));
    }

    if (count == 0) {
      break;
    }

    used += static_cast<std::size_t>(count);
  }

  if (used != kDocumentLength || buffer[kUuidLength] != '\n') {
    return identity_error(core::ErrorCode::InvalidArgument, path,
                          "Malformed identity document");
  }

  std::string uuid{buffer.data(), kUuidLength};

  if (!core::is_uuid_v4(uuid)) {
    return identity_error(core::ErrorCode::InvalidArgument, path,
                          "Invalid UUID version 4");
  }

  return std::optional<std::string>{std::move(uuid)};
}

core::DeviceIdentity make_identity(const std::string &uuid,
                                   std::string_view firmware_version) {
  return core::DeviceIdentity{.device_id = uuid,
                              .manufacturer = "LensForge",
                              .model = "Virtual Camera",
                              .firmware_version = std::string{firmware_version},
                              .serial_number = uuid,
                              .hardware_id = "virtual-camera"};
};

} // namespace

core::Result<IdentityLoadReport>
load_or_create_identity(const std::filesystem::path &state_directory,
                        std::string_view firmware_version) {
  auto directory = ensure_state_directory(state_directory);

  if (!directory) {
    return std::unexpected(std::move(directory.error()));
  }

  const auto path = state_directory / kIdentityFilename;

  auto existing = read_identity(path);
  if (!existing) {
    return std::unexpected(std::move(existing.error()));
  }

  if (existing->has_value()) {
    return IdentityLoadReport{
        .identity = make_identity(existing->value(), firmware_version)};
  }

  auto generated = core::generate_uuid_v4();
  if (!generated) {
    return std::unexpected(std::move(generated.error()));
  }

  const auto created = atomic_create_file(path, *generated + '\n');
  if (!created) {
    return std::unexpected(created.error());
  }

  if (created->outcome == AtomicCreateOutcome::Created) {
    return IdentityLoadReport{
        .identity = make_identity(*generated, firmware_version),
        .created = true,
        .directory_sync_error = created->directory_sync_error,
        .temporary_cleanup_error = created->temporary_cleanup_error};
  }

  // another initializer published its identity first
  // use that one rather than our generated UUID
  existing = read_identity(path);
  if (!existing) {
    return std::unexpected(std::move(existing.error()));
  }

  if (!existing->has_value()) {
    return identity_error(core::ErrorCode::InternalError, path,
                          "Identity disappeared during initialization");
  }

  return IdentityLoadReport{
      .identity = make_identity(existing->value(), firmware_version),
      .temporary_cleanup_error = created->temporary_cleanup_error};
}

} // namespace lensforge::config
