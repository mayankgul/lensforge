#include "lensforge/config/config_file.hpp"
#include "lensforge/config/application_config.hpp"
#include "lensforge/config/atomic_file.hpp"
#include "lensforge/config/config_toml.hpp"
#include "lensforge/core/result.hpp"

#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <ios>
#include <string_view>
#include <system_error>
#include <utility>

namespace lensforge::config {

namespace {

std::unexpected<core::Error> file_error(core::ErrorCode code,
                                        const std::filesystem::path &path,
                                        std::string message) {
  return std::unexpected(core::Error{
      code, "Configuration file '" + path.string() + "': " + message});
}

} // namespace

core::Result<ApplicationConfig>
load_config_file(const std::filesystem::path &path) {
  std::error_code error;

  const auto status = std::filesystem::status(path, error);

  if (error) {
    return file_error(core::ErrorCode::InternalError, path, error.message());
  }

  if (!std::filesystem::is_regular_file(status)) {
    return file_error(core::ErrorCode::InvalidArgument, path,
                      "Expected a regular file");
  }

  std::ifstream input{path, std::ios::binary};

  if (!input) {
    return file_error(core::ErrorCode::InternalError, path,
                      "Unable to open file");
  }

  // read one extra byte to detect oversized documents
  std::array<char, kMaxConfigDocumentBytes + 1> buffer{};

  input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));

  const auto count = static_cast<std::size_t>(input.gcount());

  if (input.bad() || (input.fail() && !input.eof())) {
    return file_error(core::ErrorCode::InternalError, path,
                      "Unable to read file");
  }

  if (count > kMaxConfigDocumentBytes) {
    return file_error(core::ErrorCode::InvalidArgument, path,
                      "Document exceeds size limit");
  }

  auto parsed = parse_config_toml(std::string_view{buffer.data(), count});

  if (!parsed) {
    return file_error(parsed.error().code, path,
                      std::move(parsed.error().message));
  }

  return parsed;
}

core::Result<AtomicWriteReport>
save_config_file(const std::filesystem::path &path,
                 const ApplicationConfig &settings) {
  auto serialized = serialize_config_toml(settings);

  if (!serialized) {
    return file_error(serialized.error().code, path,
                      std::move(serialized.error().message));
  }

  if (serialized->size() > kMaxConfigDocumentBytes) {
    return file_error(core::ErrorCode::InvalidArgument, path,
                      "Serialized document exceeds size limit");
  }

  return atomic_replace_file(path, *serialized);
}

} // namespace lensforge::config
