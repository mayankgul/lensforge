#include <gst/app/gstappsink.h>
#include <gst/gst.h>

#include <charconv>
#include <chrono>
#include <gst/gstbin.h>
#include <gst/gstelement.h>
#include <gst/gstobject.h>
#include <iostream>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>

namespace {

using ElementPtr = std::unique_ptr<GstElement, decltype(&gst_object_unref)>;
using BusPtr = std::unique_ptr<GstBus, decltype(&gst_object_unref)>;
using SamplePtr = std::unique_ptr<GstSample, decltype(&gst_sample_unref)>;
using MessagePtr = std::unique_ptr<GstMessage, decltype(&gst_message_unref)>;

constexpr unsigned int kExpectedWidth = 1280;
constexpr unsigned int kExpectedHeight = 720;

constexpr auto kStartupTimeout = std::chrono::seconds{12};
constexpr auto kFrameTimeout = std::chrono::seconds{5};
constexpr auto kTotalTimeout = std::chrono::seconds{30};

bool parse_number(std::string_view text, unsigned int &value) {
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), value);

  return error == std::errc{} && end == text.data() + text.size();
}

bool check_sample(GstSample *sample, unsigned int expected_width,
                  unsigned int expected_height) {
  const auto *caps = gst_sample_get_caps(sample);

  if (!caps || gst_caps_get_size(caps) != 1) {
    std::cerr << "Invalid decoded video caps\n";
    return false;
  }

  const auto *structure = gst_caps_get_structure(caps, 0);

  int width{};
  int height{};

  if (!gst_structure_has_name(structure, "video/x-raw") ||
      !gst_structure_get_int(structure, "width", &width) ||
      !gst_structure_get_int(structure, "height", &height)) {
    std::cerr << "Missing raw video properties\n";
    return false;
  }

  if (width <= 0 || height <= 0 ||
      static_cast<unsigned int>(width) != expected_width ||
      static_cast<unsigned int>(height) != expected_height) {
    std::cerr << "Unexpected resolution: " << width << "x" << height
              << ", expected " << expected_width << "x" << expected_height
              << '\n';

    return false;
  }

  auto *buffer = gst_sample_get_buffer(sample);

  if (!buffer || gst_buffer_get_size(buffer) == 0) {
    std::cerr << "Empty decoded video frame\n";
    return false;
  }

  return true;
}

bool check_bus(GstBus *bus) {
  MessagePtr message{
      gst_bus_pop_filtered(bus, static_cast<GstMessageType>(GST_MESSAGE_ERROR |
                                                            GST_MESSAGE_EOS)),
      &gst_message_unref};

  if (!message) {
    return true;
  }

  if (GST_MESSAGE_TYPE(message.get()) == GST_MESSAGE_EOS) {
    std::cerr << "Stream ended before frame target was reached\n";
    return false;
  }

  GError *error = nullptr;

  gst_message_parse_error(message.get(), &error, nullptr);

  std::cerr << "RTSP client error: "
            << (error ? error->message : "Unknown error") << '\n';

  g_clear_error(&error);
  return false;
}

int receive_video(unsigned int port, unsigned int target_frames,
                  unsigned int expected_width, unsigned int expected_height) {
  GError *error = nullptr;

  if (!gst_init_check(nullptr, nullptr, &error)) {
    std::cerr << "GStreamer initialization failed: "
              << (error ? error->message : "Unknown error") << '\n';

    g_clear_error(&error);
    return 1;
  }

  g_clear_error(&error);

  const std::string description =
      "rtspsrc location=rtsp://127.0.0.1:" + std::to_string(port) +
      "/live protocols=tcp latency=100 "
      "tcp-timeout=5000000 "
      "! application/x-rtp,media=video,encoding-name=H264 "
      "! rtph264depay "
      "! h264parse "
      "! avdec_h264 "
      "! appsink name=decoded "
      "sync=false max-buffers=4 wait-on-eos=false";

  const auto pipeline_deleter = [](GstElement *element) {
    gst_element_set_state(element, GST_STATE_NULL);
    gst_object_unref(element);
  };

  std::unique_ptr<GstElement, decltype(pipeline_deleter)> pipeline{
      gst_parse_launch(description.c_str(), &error), pipeline_deleter};

  if (!pipeline || error || !GST_IS_PIPELINE(pipeline.get())) {
    std::cerr << "Client pipeline creation failed: "
              << (error ? error->message : "Unknown error") << '\n';

    g_clear_error(&error);
    return 1;
  }

  ElementPtr sink{gst_bin_get_by_name(GST_BIN(pipeline.get()), "decoded"),
                  &gst_object_unref};

  BusPtr bus{gst_element_get_bus(pipeline.get()), &gst_object_unref};

  if (!sink || !GST_APP_SINK(sink.get()) || !bus) {
    std::cerr << "Failed to retrieve client sink or bus\n";
    return 1;
  }

  if (gst_element_set_state(pipeline.get(), GST_STATE_PLAYING) ==
      GST_STATE_CHANGE_FAILURE) {
    static_cast<void>(check_bus(bus.get()));

    std::cerr << "Failed to start RTSP client\n";
    return 1;
  }

  const auto started = std::chrono::steady_clock::now();

  auto last_frame = started;
  unsigned int decoded_frames = {};

  while (decoded_frames < target_frames) {
    if (!check_bus(bus.get())) {
      return 1;
    }

    const auto now = std::chrono::steady_clock::now();
    const auto allowed_wait =
        decoded_frames == 0 ? kStartupTimeout : kFrameTimeout;

    if (now - started >= kTotalTimeout || now - last_frame >= allowed_wait) {
      std::cerr << "Timed out after decoding " << decoded_frames << " frames\n";
      return 1;
    }

    SamplePtr sample{gst_app_sink_try_pull_sample(GST_APP_SINK(sink.get()),
                                                  250 * GST_MSECOND),
                     &gst_sample_unref};

    if (!sample) {
      if (decoded_frames > 0 && gst_app_sink_is_eos(GST_APP_SINK(sink.get()))) {
        std::cerr << "Unexpected end of video\n";
        return 1;
      }

      continue;
    }

    if (!check_sample(sample.get(), expected_width, expected_height)) {
      return 1;
    }

    ++decoded_frames;

    last_frame = std::chrono::steady_clock::now();

    // emit progress markers for test harness
    if (decoded_frames == 1 || decoded_frames % 30U == 0 ||
        decoded_frames == target_frames) {
      std::cout << "DECODED_FRAMES=" << decoded_frames << '\n' << std::flush;
    }
  }

  std::cout << "Video verification successful: " << expected_width << "x"
            << expected_height << ", " << decoded_frames << " frames\n";

  return 0;
}

} // namespace

int main(int argc, char *argv[]) {
  unsigned int port{};
  unsigned int frames{};

  unsigned int width = kExpectedWidth;
  unsigned int height = kExpectedHeight;

  if ((argc != 3 && argc != 5) || !parse_number(argv[1], port) ||
      !parse_number(argv[2], frames) || port == 0 || port > 65535U ||
      frames == 0) {
    std::cerr
        << "Usage: lensforge_rtsp_test_client PORT FRAMES [WIDTH HEIGHT]\n";
    return 1;
  }

  if (argc == 5) {
    if (!parse_number(argv[3], width) || !parse_number(argv[4], height) ||
        width == 0 || height == 0 || !std::in_range<int>(width) ||
        !std::in_range<int>(height)) {
      std::cerr << "Invalid expected resolution\n";
      return 1;
    }
  }

  return receive_video(port, frames, width, height);
}
