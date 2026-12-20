#pragma once

#include "lensforge/core/result.hpp"
#include "lensforge/media/encoded_video.hpp"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace lensforge::media {

struct VideoQueueLimits {
  std::size_t max_units{60};
  std::size_t max_bytes{static_cast<std::size_t>(4U * 1024U * 1024U)};
};

struct VideoDelivery {
  std::shared_ptr<const EncodedVideoAccessUnit> unit;
  bool discontinuity{false};
};

class MediaDistributor;

class VideoSubscription final {
public:
  [[nodiscard]] core::Result<std::optional<VideoDelivery>>
  read(std::chrono::milliseconds timeout);

  void close();

private:
  friend class MediaDistributor;

  explicit VideoSubscription(VideoQueueLimits limits);

  void offer(const std::shared_ptr<const EncodedVideoAccessUnit> &unit);
  void reset_queue();

  const VideoQueueLimits limits_;

  std::mutex mutex_;
  std::condition_variable ready_;

  std::deque<VideoDelivery> queue_;

  std::size_t queued_bytes_{};

  bool waiting_for_keyframe_{true};
  bool closed_{false};
};

class MediaDistributor final {
public:
  MediaDistributor() = default;
  ~MediaDistributor();

  // delete copy constructor and copy assignment operator
  MediaDistributor(const MediaDistributor &) = delete;
  MediaDistributor &operator=(const MediaDistributor &) = delete;

  // delete move constructor and move assignment operator
  MediaDistributor(MediaDistributor &&) = delete;
  MediaDistributor &operator=(MediaDistributor &&) = delete;

  [[nodiscard]] core::Result<std::shared_ptr<VideoSubscription>>
  subscribe(VideoQueueLimits limits = {});

  [[nodiscard]] core::Result<void> publish(EncodedVideoAccessUnit unit);

  void close();

private:
  std::mutex mutex_;

  std::vector<std::weak_ptr<VideoSubscription>> subscribers_;

  bool closed_{false};
};

} // namespace lensforge::media
