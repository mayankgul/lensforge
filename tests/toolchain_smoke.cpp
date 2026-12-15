#include <expected>
#include <string>

#if !defined(__cpp_lib_expected) || __cpp_lib_expected < 202202L
#error "LensForge requires std::expected support"
#endif

int main() {
  std::expected<int, std::string> success{42};

  std::expected<int, std::string> failure{
      std::unexpected(std::string{"Test error"})};

  if (!success.has_value() || success.value() != 42) {
    return 1;
  }

  if (failure.has_value() || failure.error() != "Test error") {
    return 1;
  }

  return 0;
}
