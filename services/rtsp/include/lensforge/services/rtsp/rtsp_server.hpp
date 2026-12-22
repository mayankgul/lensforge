#pragma once

#include "lensforge/camera/camera_controller.hpp"
#include "lensforge/core/result.hpp"

#include <cstdint>
#include <memory>

namespace lensforge::services::rtsp {

class RtspServer final {
public:
  explicit RtspServer(
      const std::shared_ptr<lensforge::camera::CameraController> &controller,
      std::uint16_t port = 8554);

  ~RtspServer();

  // delete copy constructor and copy assignment operator
  RtspServer(const RtspServer &) = delete;
  RtspServer &operator=(const RtspServer &) = delete;

  // delete move constructor and move assignment operator
  RtspServer(const RtspServer &&) = delete;
  RtspServer &operator=(const RtspServer &&) = delete;

  [[nodiscard]] std::uint16_t bound_port() const noexcept;
  [[nodiscard]] core::Result<void> start();
  void stop();
  [[nodiscard]] bool is_running() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace lensforge::services::rtsp
