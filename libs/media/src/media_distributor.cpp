#include "lensforge/media/media_distributor.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/media/encoded_video.hpp"

#include <chrono>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace lensforge::media {

// ==================================================
// VideoSubscription
// ==================================================

VideoSubscription::VideoSubscription(VideoQueueLimits limits)
    : limits_{limits} {}

void VideoSubscription::reset_queue() {
  queue_.clear();

  queued_bytes_ = 0;
  waiting_for_keyframe_ = true;
}

void VideoSubscription::offer(
    const std::shared_ptr<const EncodedVideoAccessUnit> &unit) {
  const std::lock_guard lock{mutex_};

  if (closed_) {
    return;
  }

  const auto size = unit->payload.size();

  // single access unit exceeds entire queue capacity
  if (size > limits_.max_bytes) {
    reset_queue();
    return;
  }

  // discard queued video if continuity cannot be maintained
  if (unit->discontinuity || queue_.size() >= limits_.max_units ||
      queued_bytes_ > limits_.max_bytes - size) {
    reset_queue();
  }

  if (waiting_for_keyframe_ && !unit->is_keyframe) {
    return;
  }

  queue_.push_back(VideoDelivery{.unit = unit,
                                 .discontinuity = waiting_for_keyframe_ ||
                                                  unit->discontinuity});

  queued_bytes_ += size;
  waiting_for_keyframe_ = false;

  ready_.notify_one();
}

core::Result<std::optional<VideoDelivery>>
VideoSubscription::read(std::chrono::milliseconds timeout) {
  if (timeout.count() < 0 || timeout > std::chrono::seconds{5}) {
    return std::unexpected(
        core::Error{core::ErrorCode::InvalidArgument,
                    "Read timeout must be between 0-5 seconds"});
  }

  std::unique_lock lock(mutex_);

  ready_.wait_for(lock, timeout, [this] { return closed_ || !queue_.empty(); });

  if (closed_) {
    return std::unexpected(
        core::Error{core::ErrorCode::NotReady, "Video subscription is closed"});
  }

  if (queue_.empty()) {
    return std::nullopt;
  }

  auto delivery = std::move(queue_.front());
  queue_.pop_front();
  queued_bytes_ -= delivery.unit->payload.size();

  return std::optional<VideoDelivery>{std::move(delivery)};
}

void VideoSubscription::close() {
  const std::lock_guard lock{mutex_};

  closed_ = true;
  reset_queue();
  ready_.notify_all();
}

// ==================================================
// MediaDistributor
// ==================================================

MediaDistributor::~MediaDistributor() { close(); }

core::Result<std::shared_ptr<VideoSubscription>>
MediaDistributor::subscribe(VideoQueueLimits limits) {
  if (limits.max_units == 0 || limits.max_bytes == 0) {
    return std::unexpected(core::Error{core::ErrorCode::InvalidArgument,
                                       "Queue limits must be positive"});
  }

  const std::lock_guard lock{mutex_};

  if (closed_) {
    return std::unexpected(
        core::Error{core::ErrorCode::NotReady, "Media distributor is closed"});
  }

  auto subscriber =
      std::shared_ptr<VideoSubscription>{new VideoSubscription{limits}};

  std::erase_if(subscribers_,
                [](const auto &entry) { return entry.expired(); });

  subscribers_.push_back(subscriber);
  return subscriber;
}

core::Result<void> MediaDistributor::publish(EncodedVideoAccessUnit unit) {
  if (unit.payload.empty()) {
    return std::unexpected(
        core::Error{core::ErrorCode::InvalidArgument,
                    "Cannot publish empty video access unit"});
  }

  const std::lock_guard lock{mutex_};

  if (closed_) {
    return std::unexpected(
        core::Error{core::ErrorCode::NotReady, "Media distributor is closed"});
  }

  const auto shared_unit =
      std::make_shared<const EncodedVideoAccessUnit>(std::move(unit));

  std::erase_if(subscribers_,
                [](const auto &entry) { return entry.expired(); });

  for (const auto &entry : subscribers_) {
    if (const auto subscriber = entry.lock()) {
      subscriber->offer(shared_unit);
    }
  }

  return {};
}

void MediaDistributor::close() {
  const std::lock_guard lock{mutex_};

  closed_ = true;

  for (const auto &entry : subscribers_) {
    if (const auto subscriber = entry.lock()) {
      subscriber->close();
    }
  }

  subscribers_.clear();
}

} // namespace lensforge::media
