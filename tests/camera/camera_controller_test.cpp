#include "lensforge/backends/mock/mock_media_pipeline.hpp"
#include "lensforge/camera/camera_controller.hpp"
#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include "lensforge/media/encoded_video.hpp"
#include "lensforge/media/encoded_video_source.hpp"
#include "lensforge/media/media_pipeline.hpp"
#include "lensforge/media/pipeline_status.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <future>
#include <memory>
#include <optional>
#include <sys/stat.h>
#include <thread>
#include <utility>

namespace {

enum class FailureMode : std::uint8_t { None, Configure, Start, Read, Stop };

struct BackendProbe {
  int configure_calls{};
  int start_calls{};
  int read_calls{};
  int stop_calls{};

  std::thread::id producer_thread{};

  bool same_thread{true};

  std::promise<void> first_read;
};

class TestCameraBackend final : public lensforge::media::IMediaPipeline,
                                public lensforge::media::IEncodedVideoSource {
public:
  explicit TestCameraBackend(std::shared_ptr<BackendProbe> probe,
                             FailureMode failure = FailureMode::None)
      : probe_{std::move(probe)}, failure_{failure} {}

  [[nodiscard]] lensforge::core::Result<lensforge::core::CameraCapabilities>
  capabilities() const override {
    return lensforge::core::CameraCapabilities{};
  }

  [[nodiscard]] lensforge::media::PipelineStatus
  status() const noexcept override {
    return status_;
  }

  lensforge::core::Result<void>
  configure(const lensforge::core::EncoderConfig &config) override {
    ++probe_->configure_calls;

    probe_->producer_thread = std::this_thread::get_id();

    if (failure_ == FailureMode::Configure) {
      return fail("configure");
    }

    status_.configured_encoder = config;
    status_.state = lensforge::media::PipelineState::Ready;

    return {};
  }

  lensforge::core::Result<void> start() override {
    ++probe_->start_calls;

    check_thread();

    if (failure_ == FailureMode::Start) {
      return fail("start");
    }

    status_.state = lensforge::media::PipelineState::Running;

    return {};
  }

  lensforge::core::Result<void> stop() override {
    ++probe_->stop_calls;

    check_thread();

    if (failure_ == FailureMode::Stop) {
      status_.state = lensforge::media::PipelineState::Faulted;
      status_.configured_encoder.reset();

      return fail("stop");
    }

    if (status_.state == lensforge::media::PipelineState::Running) {
      status_.state = lensforge::media::PipelineState::Ready;
    }

    return {};
  }

  lensforge::core::Result<
      std::optional<lensforge::media::EncodedVideoAccessUnit>>
  read_video(std::chrono::milliseconds timeout) override {
    check_thread();

    ++probe_->read_calls;

    if (probe_->read_calls == 1) {
      probe_->first_read.set_value();
    }

    if (failure_ == FailureMode::Read) {
      return fail("read");
    }

    // produce one simulated keyframe
    if (probe_->read_calls == 1) {
      lensforge::media::EncodedVideoAccessUnit unit{};

      unit.codec = lensforge::core::VideoCodec::H264;

      unit.payload = {
          std::byte{0x00}, std::byte{0x00}, std::byte{0x00},
          std::byte{0x01}, std::byte{0x65},
      };

      unit.is_keyframe = true;

      return std::optional<lensforge::media::EncodedVideoAccessUnit>{
          std::move(unit)};
    }

    // subsequent reads simulate normal media timeouts
    std::this_thread::sleep_for(timeout);

    return std::nullopt;
  }

private:
  static std::unexpected<lensforge::core::Error> fail(const char *stage) {
    return std::unexpected(lensforge::core::Error{
        lensforge::core::ErrorCode::HardwareFailure, stage});
  }

  void check_thread() {
    probe_->same_thread = probe_->same_thread &&
                          probe_->producer_thread == std::this_thread::get_id();
  }

  std::shared_ptr<BackendProbe> probe_;
  FailureMode failure_;
  lensforge::media::PipelineStatus status_{};
};

lensforge::core::EncoderConfig make_config() {
  return lensforge::core::EncoderConfig{.codec =
                                            lensforge::core::VideoCodec::H264,
                                        .resolution = {640, 480},
                                        .frame_rate = {30, 1},
                                        .target_bitrate = {1'000'000}};
}

template <typename T>
void require_success(const lensforge::core::Result<T> &result) {
  INFO((result ? "Success" : result.error().message));
  REQUIRE(result.has_value());
}

} // namespace

TEST_CASE("Camera controller starts and distributes video",
          "[camera][controller]") {
  const auto probe = std::make_shared<BackendProbe>();

  lensforge::camera::CameraController controller{
      std::make_unique<TestCameraBackend>(probe)};

  CHECK(controller.status().state == lensforge::camera::ControllerState::Idle);

  const auto subscriber = controller.subscribe();

  require_success(subscriber);
  require_success(controller.start(make_config()));

  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Running);

  const auto delivery = (*subscriber)->read(std::chrono::seconds{2});

  require_success(delivery);
  REQUIRE(delivery->has_value());
  CHECK(delivery->value().unit->is_keyframe);
  CHECK(delivery->value().discontinuity);
  CHECK_FALSE(delivery->value().unit->payload.empty());

  // normal media timeouts must not fault the controller
  const auto empty = (*subscriber)->read(std::chrono::milliseconds{200});

  require_success(empty);
  CHECK_FALSE(empty->has_value());
  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Running);

  require_success(controller.stop());
  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Stopped);
  CHECK_FALSE(controller.status().error.has_value());

  // probe is inspected only after joining worker
  CHECK(probe->configure_calls == 1);
  CHECK(probe->start_calls == 1);
  CHECK(probe->read_calls > 0);
  CHECK(probe->stop_calls == 1);
  CHECK(probe->same_thread);

  CHECK(probe->producer_thread != std::this_thread::get_id());

  const auto closed = (*subscriber)->read(std::chrono::milliseconds{0});

  REQUIRE_FALSE(closed.has_value());
  CHECK(closed.error().code == lensforge::core::ErrorCode::NotReady);

  // repeated stop must not stop the backend twice
  require_success(controller.stop());

  CHECK(probe->stop_calls == 1);

  const auto restart = controller.start(make_config());

  REQUIRE_FALSE(restart.has_value());
  CHECK(restart.error().code == lensforge::core::ErrorCode::NotReady);
}

TEST_CASE("Camera controller propagates startup failures",
          "[camera][controller]") {
  const auto probe = std::make_shared<BackendProbe>();

  auto mode = FailureMode::None;

  SECTION("Configuration fails") { mode = FailureMode::Configure; }
  SECTION("Backend startup fails") { mode = FailureMode::Start; }

  lensforge::camera::CameraController controller{
      std::make_unique<TestCameraBackend>(probe, mode)};

  const auto subscriber = controller.subscribe();
  require_success(subscriber);

  const auto result = controller.start(make_config());
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::HardwareFailure);
  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Faulted);

  const auto stopped = controller.stop();
  REQUIRE_FALSE(stopped.has_value());
  REQUIRE(controller.status().error.has_value());
  CHECK(controller.status().error->message == result.error().message);

  CHECK(probe->configure_calls == 1);
  CHECK(probe->read_calls == 0);
  CHECK(probe->stop_calls == 1);
  CHECK(probe->start_calls == (mode == FailureMode::Configure ? 0 : 1));

  CHECK_FALSE((*subscriber)->read(std::chrono::milliseconds{0}).has_value());
}

TEST_CASE("Camera controller handles runtime media failures",
          "[camera][controller]") {
  const auto probe = std::make_shared<BackendProbe>();

  lensforge::camera::CameraController controller{
      std::make_unique<TestCameraBackend>(probe, FailureMode::Read)};

  const auto subscriber = controller.subscribe();

  require_success(subscriber);
  require_success(controller.start(make_config()));

  // producer fails and closes subscription
  const auto delivery = (*subscriber)->read(std::chrono::seconds{2});

  REQUIRE_FALSE(delivery.has_value());
  CHECK(delivery.error().code == lensforge::core::ErrorCode::NotReady);

  // join before inspecting final controller status
  const auto stopped = controller.stop();

  REQUIRE_FALSE(stopped.has_value());

  const auto status = controller.status();

  CHECK(status.state == lensforge::camera::ControllerState::Faulted);
  REQUIRE(status.error.has_value());
  CHECK(status.error->code == lensforge::core::ErrorCode::HardwareFailure);
  CHECK(status.error->message == "read");

  CHECK(probe->stop_calls == 1);
}

TEST_CASE("Camera controller reports backend shutdown failures",
          "[camera][controller]") {
  const auto probe = std::make_shared<BackendProbe>();

  lensforge::camera::CameraController controller{
      std::make_unique<TestCameraBackend>(probe, FailureMode::Stop)};

  require_success(controller.start(make_config()));

  const auto stopped = controller.stop();

  REQUIRE_FALSE(stopped.has_value());
  CHECK(stopped.error().message == "stop");
  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Faulted);

  CHECK(probe->stop_calls == 1);
}

TEST_CASE("Camera controller rejects backends without video output",
          "[camera][controller]") {
  lensforge::camera::CameraController controller{
      std::make_unique<lensforge::backends::mock::MockMediaPipeline>()};

  const auto result = controller.start(make_config());

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == lensforge::core::ErrorCode::Unsupported);
  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Faulted);

  CHECK_FALSE(controller.subscribe().has_value());
}

TEST_CASE("Unused camera controller can be stopped", "[camera][controller]") {
  const auto probe = std::make_shared<BackendProbe>();

  lensforge::camera::CameraController controller{
      std::make_unique<TestCameraBackend>(probe)};

  const auto subscriber = controller.subscribe();

  require_success(subscriber);

  require_success(controller.stop());

  CHECK(controller.status().state ==
        lensforge::camera::ControllerState::Stopped);

  CHECK(probe->configure_calls == 0);
  CHECK(probe->start_calls == 0);
  CHECK(probe->stop_calls == 0);

  CHECK_FALSE((*subscriber)->read(std::chrono::milliseconds{0}).has_value());
  CHECK_FALSE(controller.subscribe().has_value());
  CHECK_FALSE(controller.start(make_config()).has_value());
}

TEST_CASE("Camera produces without subscriber and stops on destruction",
          "[camera][controller]") {
  const auto probe = std::make_shared<BackendProbe>();

  auto first_read = probe->first_read.get_future();

  {
    lensforge::camera::CameraController controller{
        std::make_unique<TestCameraBackend>(probe)};

    require_success(controller.start(make_config()));

    // verify that video retrieval occurs
    // even when no services have subscribed
    REQUIRE(first_read.wait_for(std::chrono::seconds{2}) ==
            std::future_status::ready);

    // deliberately ommit controller.stop()
  }

  CHECK(probe->read_calls > 0);
  CHECK(probe->stop_calls == 1);
  CHECK(probe->same_thread);
}
