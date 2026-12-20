#include <catch2/catch_test_macros.hpp>

#include "lensforge/core/result.hpp"
#include "lensforge/media/encoded_video.hpp"
#include "lensforge/media/media_distributor.hpp"

#include <chrono>
#include <cstddef>
#include <future>
#include <memory>
#include <optional>

namespace {

lensforge::media::EncodedVideoAccessUnit
make_unit(bool keyframe, std::size_t size = 4, bool discontinuity = false) {
  lensforge::media::EncodedVideoAccessUnit unit{};

  unit.payload.resize(size, std::byte{0x01});
  unit.is_keyframe = keyframe;
  unit.discontinuity = discontinuity;

  return unit;
}

template <typename T>
void require_success(const lensforge::core::Result<T> &result) {
  INFO((result ? "Success" : result.error().message));
  REQUIRE(result.has_value());
}

std::shared_ptr<lensforge::media::VideoSubscription>
subscribe(lensforge::media::MediaDistributor &distributor,
          lensforge::media::VideoQueueLimits limits = {}) {
  auto result = distributor.subscribe(limits);

  require_success(result);
  return *result;
}

std::optional<lensforge::media::VideoDelivery>
read_now(lensforge::media::VideoSubscription &subscription) {
  auto result = subscription.read(std::chrono::milliseconds{0});
  require_success(result);
  return *result;
}

lensforge::media::VideoDelivery
read_delivery(lensforge::media::VideoSubscription &subscription) {
  const auto result = read_now(subscription);

  REQUIRE(result.has_value());
  return *result;
}

} // namespace

TEST_CASE("Media distributor rejects invalid arguments",
          "[media][distributor]") {
  lensforge::media::MediaDistributor distributor;

  const auto invalid_count = distributor.subscribe({0, 1024});

  REQUIRE_FALSE(invalid_count.has_value());
  CHECK(invalid_count.error().code ==
        lensforge::core::ErrorCode::InvalidArgument);

  const auto invalid_bytes = distributor.subscribe({10, 0});

  REQUIRE_FALSE(invalid_bytes.has_value());
  CHECK(invalid_bytes.error().code ==
        lensforge::core::ErrorCode::InvalidArgument);

  const auto empty_unit = distributor.publish(make_unit(true, 0));

  REQUIRE_FALSE(empty_unit.has_value());
  CHECK(empty_unit.error().code == lensforge::core::ErrorCode::InvalidArgument);

  const auto subscriber = subscribe(distributor);
  const auto invalid_timeout = subscriber->read(std::chrono::milliseconds{-1});

  REQUIRE_FALSE(invalid_timeout.has_value());
  CHECK(invalid_timeout.error().code ==
        lensforge::core::ErrorCode::InvalidArgument);

  const auto excessive_timeout = subscriber->read(std::chrono::seconds{6});

  REQUIRE_FALSE(excessive_timeout.has_value());
  CHECK(excessive_timeout.error().code ==
        lensforge::core::ErrorCode::InvalidArgument);
}

TEST_CASE("New video subscriber waits for a keyframe", "[media][distributor]") {
  lensforge::media::MediaDistributor distributor;

  const auto subscriber = subscribe(distributor);

  require_success(distributor.publish(make_unit(false)));
  require_success(distributor.publish(make_unit(false)));

  CHECK_FALSE(read_now(*subscriber).has_value());

  require_success(distributor.publish(make_unit(true)));

  const auto first = read_delivery(*subscriber);

  CHECK(first.unit->is_keyframe);
  CHECK(first.discontinuity);

  require_success(distributor.publish(make_unit(false)));

  const auto second = read_delivery(*subscriber);

  CHECK_FALSE(second.unit->is_keyframe);
  CHECK_FALSE(second.discontinuity);
}

TEST_CASE("Subscribers share immutable encoded payloads",
          "[media][distributor]") {
  lensforge::media::MediaDistributor distributor;

  const auto first_subscriber = subscribe(distributor);
  const auto second_subscriber = subscribe(distributor);

  require_success(distributor.publish(make_unit(true)));

  const auto first = read_delivery(*first_subscriber);
  const auto second = read_delivery(*second_subscriber);

  CHECK(first.unit == second.unit);
  CHECK(first.unit->payload.data() == second.unit->payload.data());
  CHECK(first.discontinuity);
  CHECK(second.discontinuity);
  CHECK_FALSE(first.unit->discontinuity);
}

TEST_CASE("Slow subscriber overflow does not affect other subscribers",
          "[media][distributor]") {
  lensforge::media::MediaDistributor distributor;

  const auto slow = subscribe(distributor, {2, 1024});
  const auto fast = subscribe(distributor, {10, 1024});

  require_success(distributor.publish(make_unit(true)));
  static_cast<void>(read_delivery(*fast));

  require_success(distributor.publish(make_unit(false)));
  static_cast<void>(read_delivery(*fast));

  // slow queue is now full
  require_success(distributor.publish(make_unit(false)));

  const auto fast_delivery = read_delivery(*fast);
  CHECK_FALSE(fast_delivery.discontinuity);

  CHECK_FALSE(read_now(*slow).has_value());

  // slow subscriber must wait for next keyframe
  require_success(distributor.publish(make_unit(false)));

  CHECK_FALSE(read_now(*slow).has_value());

  static_cast<void>(read_delivery(*fast));

  require_success(distributor.publish(make_unit(true)));

  const auto recovered = read_delivery(*slow);
  const auto uninterrupted = read_delivery(*fast);

  CHECK(recovered.unit->is_keyframe);
  CHECK(recovered.discontinuity);

  CHECK_FALSE(uninterrupted.discontinuity);

  CHECK(recovered.unit == uninterrupted.unit);
}

TEST_CASE("Video subscription enforces its payload byte limit",
          "[media][distributor]") {
  lensforge::media::MediaDistributor distributor;

  const auto subscriber = subscribe(distributor, {10, 8});

  require_success(distributor.publish(make_unit(true, 4)));
  require_success(distributor.publish(make_unit(false, 4)));

  SECTION("Combined payloads exceed byte capacity") {
    require_success(distributor.publish(make_unit(false, 4)));
  }

  SECTION("Single access unit exceeds byte capacity") {
    require_success(distributor.publish(make_unit(true, 9)));
  }

  CHECK_FALSE(read_now(*subscriber).has_value());

  require_success(distributor.publish(make_unit(true, 8)));

  const auto recovered = read_delivery(*subscriber);

  CHECK(recovered.unit->payload.size() == 8);
  CHECK(recovered.discontinuity);
}

TEST_CASE("Source discontinuity requires subscriber resynchronization",
          "[media][distributor]") {
  lensforge::media::MediaDistributor distributor;

  const auto subscriber = subscribe(distributor);

  require_success(distributor.publish(make_unit(true)));

  static_cast<void>(read_delivery(*subscriber));

  require_success(distributor.publish(make_unit(false)));
  require_success(distributor.publish(make_unit(false, 4, true)));

  CHECK_FALSE(read_now(*subscriber).has_value());

  require_success(distributor.publish(make_unit(false)));

  CHECK_FALSE(read_now(*subscriber).has_value());

  require_success(distributor.publish(make_unit(true)));

  const auto recovered = read_delivery(*subscriber);

  CHECK(recovered.unit->is_keyframe);
  CHECK(recovered.discontinuity);
}

TEST_CASE("Closing one video subscription does not affect another",
          "[media][distributor]") {
  lensforge::media::MediaDistributor distributor;

  const auto first = subscribe(distributor);
  const auto second = subscribe(distributor);

  first->close();
  first->close();

  require_success(distributor.publish(make_unit(true)));

  const auto closed_result = first->read(std::chrono::milliseconds{0});

  REQUIRE_FALSE(closed_result.has_value());
  CHECK(closed_result.error().code == lensforge::core::ErrorCode::NotReady);

  const auto delivery = read_delivery(*second);

  CHECK(delivery.unit->is_keyframe);
}

TEST_CASE("Closing media distributor terminates subscriptions",
          "[media][distributor]") {
  lensforge::media::MediaDistributor distributor;

  const auto subscriber = subscribe(distributor);

  auto pending_read = std::async(std::launch::async, [subscriber] {
    return subscriber->read(std::chrono::seconds{5});
  });

  distributor.close();
  distributor.close();

  const auto result = pending_read.get();

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::NotReady);

  const auto new_subscriber = distributor.subscribe();

  REQUIRE_FALSE(new_subscriber.has_value());
  CHECK(new_subscriber.error().code == lensforge::core::ErrorCode::NotReady);

  const auto publication = distributor.publish(make_unit(true));

  REQUIRE_FALSE(publication.has_value());
  CHECK(publication.error().code == lensforge::core::ErrorCode::NotReady);
}
