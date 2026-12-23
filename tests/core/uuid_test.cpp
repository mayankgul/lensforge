#include "lensforge/core/uuid.hpp"

#include <string>
#include <string_view>
#include <unordered_set>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Generated UUID has canonical version 4 format", "[core][uuid]") {
  const auto result = lensforge::core::generate_uuid_v4();

  INFO((result ? "Success" : result.error().message));

  REQUIRE(result.has_value());
  CHECK(result->size() == 36);
  CHECK((*result)[14] == '4');
  CHECK(lensforge::core::is_uuid_v4(*result));
}

TEST_CASE("Generated UUIDs are distinct", "[core][uuid]") {
  std::unordered_set<std::string> generated;

  for (int idx = 0; idx < 1024; ++idx) {
    const auto result = lensforge::core::generate_uuid_v4();

    REQUIRE(result.has_value());
    REQUIRE(lensforge::core::is_uuid_v4(*result));
    CHECK(generated.insert(*result).second);
  }

  CHECK(generated.size() == 1024);
}

TEST_CASE("UUID validation accepts supported variants", "[core][uuid]") {
  constexpr std::string_view values[]{"550e8400-e29b-41d4-8716-446655440000",
                                      "550e8400-e29b-41d4-9716-446655440000",
                                      "550e8400-e29b-41d4-a716-446655440000",
                                      "550e8400-e29b-41d4-b716-446655440000"};

  for (const auto value : values) {
    INFO(value);

    CHECK(lensforge::core::is_uuid_v4(value));
  }
}

TEST_CASE("UUID validation rejects malformed identifiers", "[core][uuid]") {
  constexpr std::string_view values[]{"",
                                      "not-a-uuid",
                                      "00000000-0000-0000-0000-000000000000",
                                      "550e8400-e29b-11d4-a716-446655440000",
                                      "550e8400-e29b-41d4-c716-446655440000",
                                      "550e8400-e29b-41d4-7716-446655440000",
                                      "550e8400-e29b-41d4-a716-44665544000",
                                      "550e8400-e29b-41d4-a716-4466554400000",
                                      "550e8400_e29b-41d4-a716-446655440000",
                                      "550e8400-e29b-41d4-a716-44665544000z",
                                      "550E8400-E29B-41D4-A716-446655440000",
                                      "550e8400-e29b-41d4-a716-446655440000\n"};

  for (const auto value : values) {
    INFO(value);

    CHECK_FALSE(lensforge::core::is_uuid_v4(value));
  }
}
