#pragma once

#include "lensforge/core/result.hpp"
#include "lensforge/media/encoded_video.hpp"

#include <chrono>
#include <optional>

namespace lensforge::media {

class IEncodedVideoSource {
public:
  virtual ~IEncodedVideoSource() = default;

  // delete copy constructor and copy assignment operator
  IEncodedVideoSource(const IEncodedVideoSource &) = delete;
  IEncodedVideoSource &operator=(const IEncodedVideoSource &) = delete;

  // delete move constructor and move assignment operator
  IEncodedVideoSource(const IEncodedVideoSource &&) = delete;
  IEncodedVideoSource &operator=(const IEncodedVideoSource &&) = delete;

  /* Retrieve next encoded access unit
   *
   * success with a value    : video is available
   * success without a value : no video before the timeout
   * failure                 : invalid operation or backend error
   *
   * supported timout range  : 0-5 seconds
   *
   * only permitted while the pipeline is running
   */
  [[nodiscard]] virtual core::Result<std::optional<EncodedVideoAccessUnit>>
  read_video(std::chrono::milliseconds timeout) = 0;

protected:
  IEncodedVideoSource() = default;
};

} // namespace lensforge::media
