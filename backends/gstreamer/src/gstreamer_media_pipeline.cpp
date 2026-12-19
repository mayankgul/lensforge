#include "lensforge/backends/gstreamer/gstreamer_media_pipeline.hpp"

#include <chrono>
#include <expected>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include <gst/app/gstappsink.h>
#include <gst/gst.h>

namespace lensforge::backends::gstreamer {

namespace {

using ElementPtr = std::unique_ptr<GstElement, decltype(&gst_object_unref)>;
using BusPtr = std::unique_ptr<GstBus, decltype(&gst_object_unref)>;
using SamplePtr = std::unique_ptr<GstSample, decltype(&gst_sample_unref)>;
using MessagePtr = std::unique_ptr<GstMessage, decltype(&gst_message_unref)>;
using GErrorPtr = std::unique_ptr<GError, decltype(&g_error_free)>;

core::CameraCapabilities make_capabilities() {
  return core::CameraCapabilities{
      .video_modes = {{.codec = core::VideoCodec::H264,
                       .resolution = {640, 480},
                       .frame_rate = {30, 1},
                       .min_bitrate = {250'000},
                       .max_bitrate = {2'000'000}},
                      {.codec = core::VideoCodec::H264,
                       .resolution = {1280, 720},
                       .frame_rate = {30, 1},
                       .min_bitrate = {500'000},
                       .max_bitrate = {4'000'000}},
                      {.codec = core::VideoCodec::H264,
                       .resolution = {1920, 1080},
                       .frame_rate = {30, 1},
                       .min_bitrate = {1'000'000},
                       .max_bitrate = {8'000'000}}},
      .max_video_streams = 1};
}

std::string make_pipeline_description(const core::EncoderConfig &config) {
  const auto bitrate_kbps = config.target_bitrate.bits_per_second / 1000U;

  std::ostringstream description;

  description << "videotestsrc is-live=true pattern=smpte"
              << " ! video/x-raw"
              << ",width=" << config.resolution.width
              << ",height=" << config.resolution.height
              << ",framerate=" << config.frame_rate.numerator << "/"
              << config.frame_rate.denominator << " ! videoconvert"
              << " ! video/x-raw,format=(string)I420"
              << " ! x264enc"
              << " tune=zerolatency"
              << " speed-preset=ultrafast"
              << " bframes=0"
              << " key-int-max=30"
              << " bitrate=" << bitrate_kbps
              << " ! h264parse config-interval=-1"
              << " ! video/x-h264"
              << ",stream-format=byte-stream"
              << ",alignment=au"
              << " ! appsink"
              << " name=output"
              << " sync=false"
              << " max-buffers=4"
              << " wait-on-eos=false";

  return description.str();
}

std::optional<std::chrono::nanoseconds> to_media_duration(GstClockTime value) {
  if (!GST_CLOCK_TIME_IS_VALID(value) ||
      !std::in_range<std::chrono::nanoseconds::rep>(value)) {
    return std::nullopt;
  }

  return std::chrono::nanoseconds{
      static_cast<std::chrono::nanoseconds::rep>(value)};
}

std::optional<std::chrono::nanoseconds>
to_running_time(const GstSegment *segment, GstClockTime value) {
  if (!segment || segment->format != GST_FORMAT_TIME ||
      !GST_CLOCK_TIME_IS_VALID(value)) {
    return std::nullopt;
  }

  guint64 magnitude{};

  const auto sign = gst_segment_to_running_time_full(segment, GST_FORMAT_TIME,
                                                     value, &magnitude);

  if (sign == 0 || !std::in_range<std::chrono::nanoseconds::rep>(magnitude)) {
    return std::nullopt;
  }

  const auto time = static_cast<std::chrono::nanoseconds::rep>(magnitude);

  return std::chrono::nanoseconds{sign < 0 ? -time : time};
}

} // namespace

struct GStreamerMediaPipeline::Impl {
  core::CameraCapabilities capabilities{make_capabilities()};

  media::PipelineStatus status{};

  ElementPtr pipeline{nullptr, &gst_object_unref};
  ElementPtr sink{nullptr, &gst_object_unref};
  BusPtr bus{nullptr, &gst_object_unref};

  ~Impl() {
    // best-effort cleanup when the backend is destroyed
    static_cast<void>(shutdown());
  }

  bool shutdown() noexcept {
    if (pipeline && gst_element_set_state(pipeline.get(), GST_STATE_NULL) ==
                        GST_STATE_CHANGE_FAILURE) {
      return false;
    }

    sink.reset();
    bus.reset();
    pipeline.reset();

    return true;
  }

  core::Error fault(std::string message) {
    status.state = media::PipelineState::Faulted;
    status.configured_encoder.reset();

    return core::Error{core::ErrorCode::HardwareFailure, std::move(message)};
  }

  core::Result<void> fail_start(core::ErrorCode code, std::string message) {
    if (!shutdown()) {
      return std::unexpected(
          fault(std::move(message) + "; pipeline cleanup also failed"));
    }

    // accepted config remains valid
    status.state = media::PipelineState::Ready;

    return std::unexpected(core::Error{code, std::move(message)});
  }

  std::optional<std::string> poll_error() {
    if (!bus) {
      return std::nullopt;
    }

    MessagePtr message{gst_bus_pop_filtered(
                           bus.get(), static_cast<GstMessageType>(
                                          GST_MESSAGE_ERROR | GST_MESSAGE_EOS)),
                       &gst_message_unref};

    if (!message) {
      return std::nullopt;
    }

    if (GST_MESSAGE_TYPE(message.get()) == GST_MESSAGE_EOS) {
      return "unexpected end of synthetic video stream";
    }

    GError *raw_error = nullptr;

    gst_message_parse_error(message.get(), &raw_error, nullptr);

    GErrorPtr error{raw_error, &g_error_free};

    return error ? std::string(error->message)
                 : std::string("Unknown GStreamer pipeline error");
  }
};

GStreamerMediaPipeline::GStreamerMediaPipeline()
    : impl_{std::make_unique<Impl>()} {}

GStreamerMediaPipeline::~GStreamerMediaPipeline() = default;

core::Result<core::CameraCapabilities>
GStreamerMediaPipeline::capabilities() const {
  return impl_->capabilities;
}

media::PipelineStatus GStreamerMediaPipeline::status() const noexcept {
  return impl_->status;
}

core::Result<void>
GStreamerMediaPipeline::configure(const core::EncoderConfig &config) {
  const bool can_configure =
      impl_->status.state == media::PipelineState::Unconfigured ||
      impl_->status.state == media::PipelineState::Ready;

  if (!can_configure) {
    return std::unexpected(
        core::Error{core::ErrorCode::NotReady,
                    "Pipeline cannot be configured in its current state"});
  }

  const auto result = core::validate_encoder_config_for_capabilities(
      config, impl_->capabilities);

  if (!result) {
    return result;
  }

  impl_->status.configured_encoder = config;
  impl_->status.state = media::PipelineState::Ready;

  return {};
}

core::Result<void> GStreamerMediaPipeline::start() {
  if (impl_->status.state == media::PipelineState::Running) {
    return {};
  }

  if (impl_->status.state != media::PipelineState::Ready ||
      !impl_->status.configured_encoder) {
    return std::unexpected(core::Error{core::ErrorCode::NotReady,
                                       "Pipeline is not ready to start"});
  }

  GError *raw_init_error = nullptr;

  const auto initialized = gst_init_check(nullptr, nullptr, &raw_init_error);

  GErrorPtr init_error{raw_init_error, &g_error_free};

  if (!initialized) {
    return std::unexpected(core::Error{
        core::ErrorCode::InternalError,
        init_error ? std::string{init_error->message}
                   : std::string{"GStreamer initialization failed"}});
  }

  const auto description =
      make_pipeline_description(*impl_->status.configured_encoder);

  std::cerr << "Generated GStreamer pipeline:\n" << description << '\n';

  GError *raw_parse_error = nullptr;

  impl_->pipeline.reset(
      gst_parse_launch(description.c_str(), &raw_parse_error));

  GErrorPtr parse_error{raw_parse_error, &g_error_free};

  if (!impl_->pipeline || parse_error ||
      !GST_IS_PIPELINE(impl_->pipeline.get())) {
    return impl_->fail_start(
        core::ErrorCode::HardwareFailure,
        parse_error ? std::string{parse_error->message}
                    : std::string{"GStreamer pipeline creation failed"});
  }

  impl_->sink.reset(
      gst_bin_get_by_name(GST_BIN(impl_->pipeline.get()), "output"));

  impl_->bus.reset(gst_element_get_bus(impl_->pipeline.get()));

  if (!impl_->sink || !GST_IS_APP_SINK(impl_->sink.get()) || !impl_->bus) {
    return impl_->fail_start(core::ErrorCode::InternalError,
                             "Failed to retrieve GStreamer sink or bus");
  }

  const auto start_result =
      gst_element_set_state(impl_->pipeline.get(), GST_STATE_PLAYING);

  if (start_result == GST_STATE_CHANGE_FAILURE) {
    return impl_->fail_start(
        core::ErrorCode::HardwareFailure,
        impl_->poll_error().value_or("Failed to start GStreamer pipeline"));
  }

  GstState current_state = GST_STATE_NULL;

  const auto state_result = gst_element_get_state(
      impl_->pipeline.get(), &current_state, nullptr, 5 * GST_SECOND);

  const auto error = impl_->poll_error();

  if (error) {
    return impl_->fail_start(core::ErrorCode::HardwareFailure, *error);
  }

  if (state_result == GST_STATE_CHANGE_FAILURE) {
    return impl_->fail_start(core::ErrorCode::HardwareFailure,
                             "GStreamer state transition failed");
  }

  if (state_result == GST_STATE_CHANGE_ASYNC ||
      current_state != GST_STATE_PLAYING) {
    return impl_->fail_start(
        core::ErrorCode::Timeout,
        "Timed out waiting for GStreamer pipeline startup");
  }

  impl_->status.state = media::PipelineState::Running;

  return {};
}

core::Result<void> GStreamerMediaPipeline::stop() {
  if (impl_->status.state == media::PipelineState::Unconfigured ||
      impl_->status.state == media::PipelineState::Ready) {
    return {};
  }

  const bool recovering = impl_->status.state == media::PipelineState::Faulted;

  if (!impl_->shutdown()) {
    return std::unexpected(impl_->fault("Failed to stop GStreamer pipeline"));
  }

  if (recovering) {
    impl_->status = {};
  } else {
    impl_->status.state = media::PipelineState::Ready;
  }

  return {};
}

core::Result<std::optional<media::EncodedVideoAccessUnit>>
GStreamerMediaPipeline::read_video(std::chrono::milliseconds timeout) {
  if (timeout.count() < 0 || timeout > std::chrono::seconds{5}) {
    return std::unexpected(
        core::Error{core::ErrorCode::InvalidArgument,
                    "Video read timeout must be between 0 to 5 seconds"});
  }

  if (impl_->status.state != media::PipelineState::Running) {
    return std::unexpected(
        core::Error{core::ErrorCode::NotReady, "Pipeline is not running"});
  }

  auto error = impl_->poll_error();

  if (error) {
    return std::unexpected(impl_->fault(*error));
  }

  const auto timeout_ns =
      std::chrono::duration_cast<std::chrono::nanoseconds>(timeout);

  SamplePtr sample{gst_app_sink_try_pull_sample(
                       GST_APP_SINK(impl_->sink.get()),
                       static_cast<GstClockTime>(timeout_ns.count())),
                   &gst_sample_unref};

  error = impl_->poll_error();

  if (error) {
    return std::unexpected(impl_->fault(*error));
  }

  if (!sample) {
    if (gst_app_sink_is_eos(GST_APP_SINK(impl_->sink.get()))) {
      return std::unexpected(impl_->fault("GStreamer stream has ended"));
    }

    return std::optional<media::EncodedVideoAccessUnit>{};
  }

  auto *buffer = gst_sample_get_buffer(sample.get());

  if (!buffer) {
    return std::unexpected(impl_->fault("GStreamer sample contains no buffer"));
  }

  const auto size = gst_buffer_get_size(buffer);

  if (size == 0) {
    return std::unexpected(impl_->fault("GStreamer returned an empty buffer"));
  }

  media::EncodedVideoAccessUnit unit{};

  unit.codec = core::VideoCodec::H264;
  unit.payload.resize(size);

  const auto extracted =
      gst_buffer_extract(buffer, 0, unit.payload.data(), size);

  if (extracted != size) {
    return std::unexpected(
        impl_->fault("Failed to extract encoded video buffer"));
  }

  const auto *segment = gst_sample_get_segment(sample.get());

  unit.pts = to_running_time(segment, GST_BUFFER_PTS(buffer));
  unit.dts = to_running_time(segment, GST_BUFFER_DTS(buffer));
  unit.duration = to_media_duration(GST_BUFFER_DURATION(buffer));
  unit.is_keyframe =
      !GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DELTA_UNIT);
  unit.discontinuity = GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DISCONT);

  return std::optional<media::EncodedVideoAccessUnit>{std::move(unit)};
}

} // namespace lensforge::backends::gstreamer
