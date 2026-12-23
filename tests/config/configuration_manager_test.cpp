#include "lensforge/config/configuration_manager.hpp"

#include <future>
#include <set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

namespace {

template <typename T>
void require_success(const lensforge::core::Result<T> &result) {
  INFO((result ? "Success" : result.error().message));
  REQUIRE(result.has_value());
}

lensforge::core::CameraCapabilities test_capabilities() {
  return lensforge::core::CameraCapabilities{
      .video_modes = {{.codec = lensforge::core::VideoCodec::H264,
                       .resolution = {1280, 720},
                       .frame_rate = {30, 1},
                       .min_bitrate = {500'000},
                       .max_bitrate = {4'000'000}},
                      {.codec = lensforge::core::VideoCodec::H264,
                       .resolution = {1920, 1080},
                       .frame_rate = {30, 1},
                       .min_bitrate = {1'000'000},
                       .max_bitrate = {8'000'000}}},
      .max_video_streams = 1};
}

lensforge::config::ApplicationConfig updated_config() {
  lensforge::config::ApplicationConfig settings{};

  settings.encoder.resolution = {1920, 1080};
  settings.encoder.target_bitrate = {4'000'000};
  settings.rtsp.port = 9554;

  return settings;
}

lensforge::config::ConfigRevision
request_and_accept(lensforge::config::ConfigurationManager &manager,
                   const lensforge::config::ApplicationConfig &settings) {
  const auto requested = manager.request(settings);

  require_success(requested);
  require_success(manager.accept(*requested, test_capabilities()));

  return *requested;
}

lensforge::config::ConfigRevision
request_and_apply(lensforge::config::ConfigurationManager &manager,
                  const lensforge::config::ApplicationConfig &settings) {
  const auto revision = request_and_accept(manager, settings);

  require_success(manager.begin_apply(revision));
  require_success(manager.confirm_applied(revision));

  return revision;
}

lensforge::core::Error simulated_failure() {
  return lensforge::core::Error{lensforge::core::ErrorCode::HardwareFailure,
                                "Simulated configuration application failure"};
}

} // namespace

TEST_CASE("Configuration manager starts empty", "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Empty);

  CHECK_FALSE(status.desired.has_value());
  CHECK_FALSE(status.accepted.has_value());
  CHECK_FALSE(status.applied.has_value());
  CHECK_FALSE(status.error.has_value());

  CHECK_FALSE(manager.accept(1, test_capabilities()).has_value());
  CHECK_FALSE(manager.begin_apply(1).has_value());
  CHECK_FALSE(manager.confirm_applied(1).has_value());
  CHECK_FALSE(manager.invalidate_applied(1).has_value());

  CHECK(manager.status().phase == lensforge::config::ConfigPhase::Empty);
}

TEST_CASE("Configuration manager tracks initial application",
          "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto requested =
      manager.request(lensforge::config::ApplicationConfig{});

  require_success(requested);

  CHECK(*requested == 1);

  auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Requested);
  REQUIRE(status.desired.has_value());
  CHECK(status.desired->revision == 1);

  CHECK_FALSE(status.accepted.has_value());
  CHECK_FALSE(status.applied.has_value());

  require_success(manager.accept(*requested, test_capabilities()));

  status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Pending);
  REQUIRE(status.accepted.has_value());
  CHECK(status.accepted->revision == 1);
  CHECK_FALSE(status.applied.has_value());

  const auto snapshot = manager.begin_apply(*requested);

  require_success(snapshot);

  CHECK(snapshot->revision == 1);
  CHECK(snapshot->settings.encoder.resolution.width == 1280);
  CHECK(manager.status().phase == lensforge::config::ConfigPhase::Applying);
  CHECK_FALSE(manager.status().applied.has_value());

  require_success(manager.confirm_applied(*requested));

  status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Applied);
  REQUIRE(status.applied.has_value());
  CHECK(status.applied->revision == 1);
  CHECK(status.applied->settings.rtsp.port == 8554);
  CHECK_FALSE(status.error.has_value());
}

TEST_CASE("Configuration manager separates pending and applied snapshots",
          "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto first =
      request_and_apply(manager, lensforge::config::ApplicationConfig{});

  auto settings = updated_config();

  const auto second = request_and_accept(manager, settings);

  CHECK(second == first + 1);

  // Modifying the caller's original configuration
  // must not change the manager's stored snapshots.
  settings.encoder.resolution.width = 640;

  auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Pending);

  REQUIRE(status.desired.has_value());
  REQUIRE(status.accepted.has_value());
  REQUIRE(status.applied.has_value());
  CHECK(status.desired->revision == second);
  CHECK(status.accepted->revision == second);
  CHECK(status.applied->revision == first);
  CHECK(status.desired->settings.encoder.resolution.width == 1920);
  CHECK(status.accepted->settings.encoder.resolution.width == 1920);
  CHECK(status.applied->settings.encoder.resolution.width == 1280);

  // Modifying a returned status snapshot is also safe.
  status.accepted->settings.rtsp.port = 9999;

  const auto current = manager.status();

  REQUIRE(current.accepted.has_value());
  CHECK(current.accepted->settings.rtsp.port == 9554);
}

TEST_CASE(
    "Configuration manager preserves applied configuration after rejection",
    "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto first =
      request_and_apply(manager, lensforge::config::ApplicationConfig{});

  auto settings = updated_config();

  auto expected = lensforge::core::ErrorCode::InvalidArgument;

  SECTION("Invalid domain configuration") {
    settings.encoder.resolution.width = 0;
  }

  SECTION("Unsupported camera capabilities") {
    settings.encoder.resolution = {3840, 2160};

    expected = lensforge::core::ErrorCode::Unsupported;
  }

  const auto requested = manager.request(settings);

  require_success(requested);

  const auto accepted = manager.accept(*requested, test_capabilities());

  REQUIRE_FALSE(accepted.has_value());

  CHECK(accepted.error().code == expected);

  const auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Rejected);
  REQUIRE(status.error.has_value());
  REQUIRE(status.desired.has_value());
  REQUIRE(status.accepted.has_value());
  REQUIRE(status.applied.has_value());
  CHECK(status.error->code == expected);
  CHECK(status.desired->revision == *requested);
  CHECK(status.accepted->revision == first);
  CHECK(status.applied->revision == first);
  CHECK_FALSE(manager.begin_apply(*requested).has_value());
}

TEST_CASE("Configuration manager rejects superseded revisions",
          "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto first = manager.request(lensforge::config::ApplicationConfig{});

  require_success(first);

  SECTION("Supersede an unvalidated request") {
    // First request remains unvalidated.
  }

  SECTION("Supersede an accepted request") {
    require_success(manager.accept(*first, test_capabilities()));
  }

  const auto second = manager.request(updated_config());

  require_success(second);

  CHECK(*second == *first + 1);

  CHECK_FALSE(manager.accept(*first, test_capabilities()).has_value());
  CHECK_FALSE(manager.begin_apply(*first).has_value());
  CHECK_FALSE(manager.confirm_applied(*first).has_value());

  const auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Requested);

  REQUIRE(status.desired.has_value());

  CHECK(status.desired->revision == *second);

  require_success(manager.accept(*second, test_capabilities()));
}

TEST_CASE("Configuration manager serializes application operations",
          "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto revision =
      request_and_accept(manager, lensforge::config::ApplicationConfig{});

  require_success(manager.begin_apply(revision));

  const auto busy = manager.request(updated_config());

  REQUIRE_FALSE(busy.has_value());

  CHECK(busy.error().code == lensforge::core::ErrorCode::NotReady);

  CHECK_FALSE(manager.begin_apply(revision).has_value());
  CHECK_FALSE(manager.confirm_applied(revision + 1).has_value());

  CHECK_FALSE(
      manager.fail_apply(revision + 1, simulated_failure()).has_value());

  const auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Applying);

  REQUIRE(status.desired.has_value());

  CHECK(status.desired->revision == revision);

  CHECK_FALSE(status.error.has_value());

  require_success(manager.confirm_applied(revision));
}

TEST_CASE("Configuration manager reports application failures",
          "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto first =
      request_and_apply(manager, lensforge::config::ApplicationConfig{});

  const auto second = request_and_accept(manager, updated_config());

  require_success(manager.begin_apply(second));

  bool retain_previous{false};

  SECTION("Previous configuration remains active") {
    retain_previous = true;

    require_success(manager.fail_apply(
        second, simulated_failure(),
        lensforge::config::PreviousAppliedState::StillActive));
  }

  SECTION("Previous configuration is unconfirmed") {
    require_success(manager.fail_apply(second, simulated_failure()));
  }

  const auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::ApplyFailed);

  REQUIRE(status.desired.has_value());
  REQUIRE(status.accepted.has_value());
  REQUIRE(status.error.has_value());

  CHECK(status.desired->revision == second);
  CHECK(status.accepted->revision == second);
  CHECK(status.error->code == lensforge::core::ErrorCode::HardwareFailure);
  CHECK(status.applied.has_value() == retain_previous);

  if (retain_previous) {
    REQUIRE(status.applied.has_value());
    CHECK(status.applied->revision == first);
  }

  CHECK_FALSE(manager.confirm_applied(second).has_value());
}

TEST_CASE("Configuration manager invalidates old runtime during application",
          "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto first =
      request_and_apply(manager, lensforge::config::ApplicationConfig{});

  const auto second = request_and_accept(manager, updated_config());

  require_success(manager.begin_apply(second));

  require_success(manager.invalidate_applied(first));

  auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Applying);

  CHECK_FALSE(status.applied.has_value());

  require_success(manager.confirm_applied(second));

  // A delayed shutdown event for the previous
  // runtime must not invalidate the new runtime.
  CHECK_FALSE(manager.invalidate_applied(first).has_value());

  status = manager.status();

  REQUIRE(status.applied.has_value());
  CHECK(status.phase == lensforge::config::ConfigPhase::Applied);
  CHECK(status.applied->revision == second);
}

TEST_CASE("Configuration manager clears inactive runtime snapshots",
          "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto first =
      request_and_apply(manager, lensforge::config::ApplicationConfig{});

  auto expected = lensforge::config::ConfigPhase::Inactive;

  SECTION("No pending configuration") {
    // Current configuration is applied.
  }

  SECTION("New configuration is pending") {
    request_and_accept(manager, updated_config());

    expected = lensforge::config::ConfigPhase::Pending;
  }

  require_success(manager.invalidate_applied(first));

  const auto status = manager.status();

  CHECK(status.phase == expected);
  CHECK_FALSE(status.applied.has_value());
  REQUIRE(status.desired.has_value());
  REQUIRE(status.accepted.has_value());

  CHECK_FALSE(manager.invalidate_applied(first).has_value());
}

TEST_CASE("Configuration manager retries using a new revision",
          "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  const auto settings = updated_config();

  const auto first = request_and_accept(manager, settings);

  require_success(manager.begin_apply(first));

  require_success(manager.fail_apply(first, simulated_failure()));

  CHECK_FALSE(manager.begin_apply(first).has_value());

  const auto second = request_and_accept(manager, settings);

  CHECK(second == first + 1);

  CHECK_FALSE(manager.status().error.has_value());

  require_success(manager.begin_apply(second));

  // Completion from the failed attempt is stale.
  CHECK_FALSE(manager.confirm_applied(first).has_value());

  require_success(manager.confirm_applied(second));

  const auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Applied);
  REQUIRE(status.applied.has_value());
  CHECK(status.applied->revision == second);
  CHECK_FALSE(status.error.has_value());
}

TEST_CASE("Concurrent configuration requests receive unique revisions",
          "[config][manager]") {
  lensforge::config::ConfigurationManager manager;

  constexpr lensforge::config::ConfigRevision kRequests = 8;

  using Result = lensforge::core::Result<lensforge::config::ConfigRevision>;

  std::vector<std::future<Result>> workers;

  for (lensforge::config::ConfigRevision index = 0; index < kRequests;
       ++index) {
    workers.push_back(std::async(std::launch::async, [&manager]() {
      return manager.request(lensforge::config::ApplicationConfig{});
    }));
  }

  std::set<lensforge::config::ConfigRevision> revisions;

  for (auto &worker : workers) {
    const auto result = worker.get();

    require_success(result);

    CHECK(revisions.insert(*result).second);
  }

  CHECK(revisions.size() == kRequests);
  REQUIRE_FALSE(revisions.empty());
  CHECK(*revisions.begin() == 1);
  CHECK(*revisions.rbegin() == kRequests);

  const auto status = manager.status();

  CHECK(status.phase == lensforge::config::ConfigPhase::Requested);
  REQUIRE(status.desired.has_value());
  CHECK(status.desired->revision == kRequests);
  CHECK_FALSE(status.accepted.has_value());
  CHECK_FALSE(status.applied.has_value());
}
