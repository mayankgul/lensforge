#include "lensforge/camera/camera_controller.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/media/encoded_video_source.hpp"
#include "lensforge/media/media_distributor.hpp"
#include "lensforge/media/media_pipeline.hpp"

#include <chrono>
#include <exception>
#include <expected>
#include <future>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>

namespace lensforge::camera {

namespace {

constexpr auto kReadTimeout = std::chrono::milliseconds{100};

}

CameraController::CameraController(
    std::unique_ptr<media::IMediaPipeline> pipeline)
    : pipeline_{std::move(pipeline)},
      video_source_{
          dynamic_cast<media::IEncodedVideoSource *>(pipeline_.get())} {}

ControllerStatus CameraController::status() const {
  const std::lock_guard lock{status_mutex_};

  return status_;
}

void CameraController::set_status(ControllerState state,
                                  std::optional<core::Error> error) {
  const std::lock_guard lock{status_mutex_};

  status_ = {.state = state, .error = std::move(error)};
}

void CameraController::run(std::stop_token token, core::EncoderConfig config,
                           std::promise<core::Result<void>> startup) {
  std::optional<core::Error> failure;

  bool startup_reported = false;

  try {
    auto configured = pipeline_->configure(config);

    if (!configured) {
      failure = std::move(configured.error());
    } else {
      auto started = pipeline_->start();

      if (!started) {
        failure = std::move(started.error());
      } else {
        set_status(ControllerState::Running);

        startup.set_value(core::Result<void>{});

        startup_reported = true;

        while (!token.stop_requested()) {
          auto result = video_source_->read_video(kReadTimeout);

          // cancellation takes priority over in-flight media read result
          if (token.stop_requested()) {
            break;
          }

          if (!result) {
            failure = std::move(result.error());
            break;
          }

          // normal read timeout is not an error
          if (!result->has_value()) {
            continue;
          }

          auto published = distributor_.publish(std::move(result->value()));

          if (!published) {
            failure = std::move(published.error());
            break;
          }
        }
      }
    }
  } catch (const std::exception &exception) {
    failure = core::Error{core::ErrorCode::InternalError, exception.what()};
  } catch (...) {
    failure = core::Error{core::ErrorCode::InternalError,
                          "Unexpected camera producer exception"};
  }

  // wake consumers before stopping the underlying backend
  distributor_.close();

  // attempt backend cleanup even after startup
  // or media retrieval failures
  try {
    auto stopped = pipeline_->stop();

    if (!stopped && !failure) {
      failure = std::move(stopped.error());
    }
  } catch (const std::exception &exception) {
    if (!failure) {
      failure = core::Error{core::ErrorCode::InternalError, exception.what()};
    }
  } catch (...) {
    if (!failure) {
      failure = core::Error{core::ErrorCode::InternalError,
                            "Unexpected camera shutdown exception"};
    }
  }

  if (!startup_reported && !failure) {
    failure = core::Error{core::ErrorCode::InternalError,
                          "Camera startup did not complete"};
  }

  if (failure) {
    set_status(ControllerState::Faulted, *failure);
  } else {
    set_status(ControllerState::Stopped);
  }

  // on startup failure, report result only
  // after cleanup has been attempted
  if (!startup_reported) {
    startup.set_value(std::unexpected(*failure));
  }
}

core::Result<std::shared_ptr<media::VideoSubscription>>
CameraController::subscribe(media::VideoQueueLimits limits) {
  return distributor_.subscribe(limits);
}

core::Result<void> CameraController::start(const core::EncoderConfig &config) {
  const std::lock_guard lock{lifecycle_mutex_};

  if (status().state != ControllerState::Idle) {
    return std::unexpected(core::Error{core::ErrorCode::NotReady,
                                       "Controller can only be started once"});
  }

  if (!video_source_) {
    core::Error error{core::ErrorCode::Unsupported,
                      "Backend does not provide encoded video"};

    distributor_.close();

    set_status(ControllerState::Faulted, error);

    return std::unexpected(std::move(error));
  }

  std::promise<core::Result<void>> startup;

  auto ready = startup.get_future();

  set_status(ControllerState::Starting);

  try {
    worker_ = std::jthread{[this, config, startup = std::move(startup)](
                               std::stop_token token) mutable {
      run(token, config, std::move(startup));
    }};
  } catch (const std::exception &exception) {
    core::Error error{core::ErrorCode::InternalError, exception.what()};

    distributor_.close();
    set_status(ControllerState::Faulted, error);

    return std::unexpected(std::move(error));
  }

  // do not report successful startup until worker
  // has configured and started backend
  return ready.get();
}

core::Result<void> CameraController::stop() {
  const std::lock_guard lock{lifecycle_mutex_};

  if (worker_.joinable()) {
    worker_.request_stop();
    worker_.join();
  }

  // stopping an unused controller also makes it terminal
  if (status_.state == ControllerState::Idle) {
    distributor_.close();
    set_status(ControllerState::Stopped);
  }

  const auto final_status = status();

  if (final_status.error) {
    return std::unexpected(*final_status.error);
  }

  return {};
}

} // namespace lensforge::camera
