#include "lensforge/core/uuid.hpp"
#include "lensforge/core/result.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <sys/random.h>
#include <system_error>

namespace lensforge::core {

namespace {

constexpr std::string_view kHexDigits{"0123456789abcdef"};
constexpr bool is_hex_digit(char value) noexcept {
  return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f');
}

} // namespace

Result<std::string> generate_uuid_v4() {
  std::array<std::uint8_t, 16> bytes{};

  while (::getentropy(bytes.data(), bytes.size()) != 0) {
    const int error = errno;
    if (error == EINTR) {
      continue;
    }

    return std::unexpected(
        Error{ErrorCode::InternalError,
              "Unable to obtain UUID randomness: " +
                  std::error_code{error, std::generic_category()}.message()});
  }

  // clear the upper four bits and set UUID version to 4
  bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0FU) | 0x40U);

  // clear upper two bits and set RFC variant
  bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3FU) | 0x80U);

  std::string result;
  result.reserve(36);

  for (std::size_t idx = 0; idx < bytes.size(); ++idx) {
    if (idx == 4 || idx == 6 || idx == 8 || idx == 10) {
      result.push_back('-');
    }

    const auto value = bytes[idx];

    result.push_back(kHexDigits[value >> 4U]);
    result.push_back(kHexDigits[value & 0x0FU]);
  }

  return result;
}

bool is_uuid_v4(std::string_view value) noexcept {
  if (value.size() != 36) {
    return false;
  }

  for (std::size_t idx = 0; idx < value.size(); ++idx) {
    if (idx == 8 || idx == 13 || idx == 18 || idx == 23) {
      if (value[idx] != '-') {
        return false;
      }
    } else if (!is_hex_digit(value[idx])) {
      return false;
    }
  }

  if (value[14] != '4') {
    return false;
  }

  const auto variant = value[19];

  return variant == '8' || variant == '9' || variant == 'a' || variant == 'b';
}

} // namespace lensforge::core
