#include <catch2/catch_test_macros.hpp>

#include <expected>
#include <string>

TEST_CASE("Expected represents a successful operation", "[toolchain]") {
  const std::expected<int, std::string> result{42};

  REQUIRE(result.has_value());
  CHECK(result.value() == 42);
}

TEST_CASE("Expected represents a failed operation", "[toolchain]") {
  const std::expected<int, std::string> result{
      std::unexpected(std::string{"Test error"})};

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error() == "Test error");
}

TEST_CASE("Expected supports operations without return values", "[toolchain]") {
  const std::expected<void, std::string> result{};

  REQUIRE(result.has_value());
}
