#include "lensforge/config/atomic_file.hpp"
#include "lensforge/core/result.hpp"

#include <_stdlib.h>
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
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

std::error_code last_error() noexcept {
  return {errno, std::generic_category()};
}

std::unexpected<core::Error> io_failure(const std::filesystem::path &path,
                                        std::string_view operation,
                                        std::error_code error) {
  return std::unexpected(core::Error{core::ErrorCode::InternalError,
                                     "File '" + path.string() +
                                         "': " + std::string{operation} + ": " +
                                         error.message()});
}

class FileDescriptor final {
public:
  explicit FileDescriptor(int descriptor) noexcept : descriptor_{descriptor} {}

  ~FileDescriptor() {
    if (valid()) {
      static_cast<void>(::close(descriptor_));
    }
  }

  // delete copy constructor and copy assignment operator
  FileDescriptor(const FileDescriptor &) = delete;
  FileDescriptor &operator=(const FileDescriptor &) = delete;

  // delete move constructor and move assignment operator
  FileDescriptor(const FileDescriptor &&) = delete;
  FileDescriptor &operator=(const FileDescriptor &&) = delete;

  [[nodiscard]] bool valid() const noexcept { return descriptor_ >= 0; }
  [[nodiscard]] int get() const noexcept { return descriptor_; }

  std::error_code close_checked() noexcept {
    const int descriptor = std::exchange(descriptor_, -1);

    if (descriptor >= 0 && (::close(descriptor) != 0)) {
      return last_error();
    }

    return {};
  }

private:
  int descriptor_;
};

class TemporaryPath final {
public:
  explicit TemporaryPath(std::string name) : name_{std::move(name)} {}

  ~TemporaryPath() {
    if (armed_) {
      static_cast<void>(::unlink(name_.c_str()));
    }
  }

  // delete copy constructor and copy assignment operator
  TemporaryPath(const TemporaryPath &) = delete;
  TemporaryPath &operator=(const TemporaryPath &) = delete;

  // delete move constructor and move assignment operator
  TemporaryPath(const TemporaryPath &&) = delete;
  TemporaryPath &operator=(const TemporaryPath &&) = delete;

  [[nodiscard]] char *data() noexcept { return name_.data(); }
  [[nodiscard]] const char *c_str() const noexcept { return name_.c_str(); }

  void arm() noexcept { armed_ = true; }
  void disarm() noexcept { armed_ = false; }

  [[nodiscard]] std::error_code remove_checked() noexcept {
    if (!armed_) {
      return {};
    }

    if (::unlink(name_.c_str()) != 0) {
      const auto error = last_error();

      if (error.value() != ENOENT) {
        return error;
      }
    }

    armed_ = false;
    return {};
  }

private:
  std::string name_;
  bool armed_{false};
};

enum class PublicationMode : std::uint8_t { Replace, CreateIfAbsent };

struct PublicationReport {
  bool published{false};

  std::error_code directory_sync_error{};
  std::error_code temporary_cleanup_error{};
};

std::error_code synchronize(int descriptor) noexcept {
  while (::fsync(descriptor) != 0) {
    const auto error = last_error();

    if (error.value() != EINTR) {
      return error;
    }
  }

  return {};
}

std::error_code write_all(int descriptor, std::string_view contents) noexcept {
  constexpr std::size_t kMaxWriteChunk = 64U * 1024U;

  while (!contents.empty()) {
    const auto count = std::min(contents.size(), kMaxWriteChunk);

    const auto written = ::write(descriptor, contents.data(), count);

    if (written < 0) {
      const auto error = last_error();
      if (error.value() == EINTR) {
        continue;
      }

      return error;
    }

    if (written == 0) {
      return std::make_error_code(std::errc::io_error);
    }

    contents.remove_prefix(static_cast<std::size_t>(written));
  }

  return {};
}

} // namespace

static core::Result<PublicationReport>
publish_file(const std::filesystem::path &destination,
             std::string_view contents, PublicationMode mode) {
  const auto name = destination.filename();

  if (name.empty() || name == "." || name == ".." ||
      name.native().starts_with(".lensforge-") ||
      destination.native().find('\0') != std::string::npos) {
    return std::unexpected(core::Error{core::ErrorCode::InvalidArgument,
                                       "Invalid destination file path"});
  }

  auto parent = destination.parent_path();
  if (parent.empty()) {
    parent = ".";
  }

  FileDescriptor directory{
      ::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)};

  if (!directory.valid()) {
    return io_failure(destination, "Unable to open parent directory",
                      last_error());
  }

  TemporaryPath temporary{(parent / ".lensforge-XXXXXX").string()};
  FileDescriptor file{::mkstemp(temporary.data())};

  if (!file.valid()) {
    return io_failure(destination, "Unable to create temporary file",
                      last_error());
  }

  temporary.arm();

  if (::fcntl(file.get(), F_SETFD, FD_CLOEXEC) == -1) {
    return io_failure(destination, "Unable to set close-on-exec", last_error());
  }

  // config files are private to their owner
  if (::fchmod(file.get(), S_IRUSR | S_IWUSR) != 0) {
    return io_failure(destination, "Unable to set file permissions",
                      last_error());
  }

  auto error = write_all(file.get(), contents);
  if (error) {
    return io_failure(destination, "Unable to write temporary file", error);
  }

  error = synchronize(file.get());
  if (error) {
    return io_failure(destination, "Unable to synchronize temporary file",
                      error);
  }

  error = file.close_checked();
  if (error) {
    return io_failure(destination, "Unable to close temporary file", error);
  }

  if (mode == PublicationMode::Replace) {
    if (::rename(temporary.c_str(), destination.c_str()) != 0) {
      return io_failure(destination, "Unable to replace destination",
                        last_error());
    }

    temporary.disarm();

    return PublicationReport{.published = true,
                             .directory_sync_error =
                                 synchronize(directory.get())};
  }

  // publish only if destination does not exist
  if (::link(temporary.c_str(), destination.c_str()) != 0) {
    const auto error = last_error();

    if (error.value() == EEXIST) {
      return PublicationReport{.published = false,
                               .temporary_cleanup_error =
                                   temporary.remove_checked()};
    }

    return io_failure(destination, "Unable to create destination", error);
  }

  // 'destination' now refers to the complete file
  // remove temporary name before synchronizing
  const auto cleanup_error = temporary.remove_checked();

  return PublicationReport{.published = true,
                           .directory_sync_error = synchronize(directory.get()),
                           .temporary_cleanup_error = cleanup_error};
}

core::Result<AtomicWriteReport>
atomic_replace_file(const std::filesystem::path &destination,
                    std::string_view contents) {
  auto result = publish_file(destination, contents, PublicationMode::Replace);
  if (!result) {
    return std::unexpected(std::move(result.error()));
  }

  return AtomicWriteReport{.directory_sync_error =
                               result->directory_sync_error};
}

core::Result<AtomicCreateReport>
atomic_create_file(const std::filesystem::path &destination,
                   std::string_view contents) {
  auto result =
      publish_file(destination, contents, PublicationMode::CreateIfAbsent);

  if (!result) {
    return std::unexpected(std::move(result.error()));
  }

  return AtomicCreateReport{
      .outcome = result->published ? AtomicCreateOutcome::Created
                                   : AtomicCreateOutcome::AlreadyExists,
      .directory_sync_error = result->directory_sync_error,
      .temporary_cleanup_error = result->temporary_cleanup_error};
}

} // namespace lensforge::config
