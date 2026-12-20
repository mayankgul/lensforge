#include "lensforge/core/video_types.hpp"
#include "lensforge/media/encoded_video.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>

TEST_CASE("Encoded video timestamps distinguish zero from unknown",
          "[media][encoded]") {
  lensforge::media::EncodedVideoAccessUnit unit{};

  CHECK_FALSE(unit.pts.has_value());
  CHECK_FALSE(unit.dts.has_value());
  CHECK_FALSE(unit.duration.has_value());

  unit.pts = std::chrono::nanoseconds{0};
  unit.dts = std::chrono::nanoseconds{-100};
  unit.duration = std::chrono::nanoseconds{33'333'333};

  REQUIRE(unit.pts.has_value());
  REQUIRE(unit.dts.has_value());
  REQUIRE(unit.duration.has_value());

  CHECK(unit.pts->count() == 0);
  CHECK(unit.dts->count() == -100);
  CHECK(unit.duration->count() == 33'333'333);
}

TEST_CASE("Encoded video access unit owns its payload", "[media][encoded]") {
  lensforge::media::EncodedVideoAccessUnit unit{
      .codec = lensforge::core::VideoCodec::H264,
      .payload = {std::byte{0x00}, std::byte{0x00}, std::byte{0x00},
                  std::byte{0x01}, std::byte{0x65}},
      .is_keyframe = true};

  REQUIRE(unit.payload.size() == 5);

  // verify the original payload before copying
  REQUIRE(unit.payload.back() == std::byte{0x65});

  auto unit_copy = unit;

  // verify that both objects own separate storage
  CHECK(unit.payload.data() != unit_copy.payload.data());

  // modify the original payload
  unit.payload.back() = std::byte{0x41};

  // the copied payload must remain unchanged
  CHECK(unit_copy.payload.back() == std::byte{0x65});

  CHECK(unit.payload.back() == std::byte{0x41});

  CHECK(unit_copy.codec == lensforge::core::VideoCodec::H264);
  CHECK(unit_copy.is_keyframe);
  CHECK_FALSE(unit_copy.discontinuity);
}
