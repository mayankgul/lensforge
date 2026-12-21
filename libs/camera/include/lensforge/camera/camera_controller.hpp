#pragma once

#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include "lensforge/media/encoded_video_source.hpp"
#include "lensforge/media/media_distributor.hpp"
#include "lensforge/media/media_pipeline.hpp"

#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

namespace lensforge::camera {

enum class ControllerState : std::uint8_t {
  Idle,
  Starting,
  Running,
  Stopped,
  Faulted
};

struct ControllerStatus {
  ControllerState state{ControllerState::Idle};
  std::optional<core::Error> error{};
};

class CameraController final {
public:
  explicit CameraController(std::unique_ptr<media::IMediaPipeline> pipeline);
  ~CameraController() = default;

  // delete copy constructor and copy assignment operator
  CameraController(const CameraController &) = delete;
  CameraController &operator=(const CameraController &) = delete;

  // delete move constructor and move assignment operator
  CameraController(const CameraController &&) = delete;
  CameraController &operator=(const CameraController &&) = delete;

  [[nodiscard]] core::Result<void> start(const core::EncoderConfig &config);
  [[nodiscard]] core::Result<void> stop();
  [[nodiscard]] ControllerStatus status() const;
  [[nodiscard]] core::Result<std::shared_ptr<media::VideoSubscription>>
  subscribe(media::VideoQueueLimits limits = {});

private:
  void set_status(ControllerState state, std::optional<core::Error> error = {});
  void run(std::stop_token token, core::EncoderConfig config,
           std::promise<core::Result<void>> startup);

  std::unique_ptr<media::IMediaPipeline> pipeline_;
  media::IEncodedVideoSource *const video_source_;
  media::MediaDistributor distributor_;

  std::mutex lifecycle_mutex_;
  mutable std::mutex status_mutex_;

  ControllerStatus status_{};

  // must be last member so that destructor requests cancellation
  // and joins before other members are destroyed
  std::jthread worker_;
};

} // namespace lensforge::camera
