#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <iostream>
#include <memory>

int main() {
  GError *error = nullptr;

  if (!gst_init_check(nullptr, nullptr, &error)) {
    std::cerr << "GStreamer initialization failed: "
              << (error ? error->message : "Unknown error") << '\n';

    g_clear_error(&error);
    return 1;
  }

  const auto pipeline_deleter = [](GstElement *element) {
    gst_element_set_state(element, GST_STATE_NULL);
    gst_object_unref(element);
  };

  std::unique_ptr<GstElement, decltype(pipeline_deleter)> pipeline{
      gst_parse_launch("videotestsrc num-buffers=1 "
                       "! video/x-raw,width=320,height=240,framerate=30/1 "
                       "! videoconvert "
                       "! video/x-raw,format=I420 "
                       "! x264enc tune=zerolatency speed-preset=ultrafast "
                       "! h264parse "
                       "! video/x-h264,stream-format=byte-stream,alignment=au "
                       "! appsink name=output sync=false",
                       &error),
      pipeline_deleter};

  if (!pipeline || error) {
    std::cerr << "Pipeline connection failed: "
              << (error ? error->message : "Unknown error") << '\n';

    g_clear_error(&error);
    return 1;
  }

  std::unique_ptr<GstElement, decltype(&gst_object_unref)> sink{
      gst_bin_get_by_name(GST_BIN(pipeline.get()), "output"),
      &gst_object_unref};

  if (!sink || !GST_IS_APP_SINK(sink.get())) {
    std::cerr << "Failed to retrieve application sink\n";
    return 1;
  }

  const auto state_result =
      gst_element_set_state(pipeline.get(), GST_STATE_PLAYING);

  if (state_result == GST_STATE_CHANGE_FAILURE) {
    std::cerr << "Failed to start GStreamer pipeline\n";
    return 1;
  }

  std::unique_ptr<GstSample, decltype(&gst_sample_unref)> sample{
      gst_app_sink_try_pull_sample(GST_APP_SINK(sink.get()), 5 * GST_SECOND),
      &gst_sample_unref};

  if (!sample) {
    std::cerr << "Failed to retrieve encoded video sample\n";
    return 1;
  }

  auto *buffer = gst_sample_get_buffer(sample.get());

  if (!buffer || (gst_buffer_get_size(buffer) == 0)) {
    std::cerr << "Received an empty encoded buffer\n";
    return 1;
  }

  std::cout << "GStreamer integration successful\n";

  std::cout << "Encoded buffer size: " << gst_buffer_get_size(buffer)
            << " bytes\n";

  return 0;
}
