#pragma once

#include <cstdint>
#include <expected>
#include <string>

namespace lensforge::core {

enum class ErrorCode : std::uint8_t {
  InvalidArgument,
  Unsupported,
  NotReady,
  Timeout,
  HardwareFailure,
  InternalError
};

struct Error {
  ErrorCode code;
  std::string message;
};

template <typename T> using Result = std::expected<T, Error>;

} // namespace lensforge::core
