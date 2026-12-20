#include "lensforge/backends/gstreamer/gstreamer_media_pipeline.hpp"
#include "lensforge/core/video_types.hpp"
#include "lensforge/media/encoded_video_source.hpp"
#include "lensforge/media/media_pipeline.hpp"

#include <chrono>
#include <exception>
#include <gst/rtsp-server/rtsp-onvif-media-factory.h>
#include <memory>
#include <optional>

#include <glib-unix.h>
#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <gst/rtsp-server/rtsp-server.h>

namespace {

using ElementPtr = std::unique_ptr<GstElement, decltype(&gst_object_unref)>;
using BufferPtr = std::unique_ptr<GstBuffer, decltype(&gst_buffer_unref)>;
using ServerPtr = std::unique_ptr<GstRTSPServer, decltype(&g_object_unref)>;
using FactoryPtr =
    std::unique_ptr<GstRTSPMediaFactory, decltype(&g_object_unref)>;
using MountPointsPtr =
    std::unique_ptr<GstRTSPMountPoints, decltype(&g_object_unref)>;
using MainLoopPtr = std::unique_ptr<GMainLoop, decltype(&g_main_loop_unref)>;

constexpr lensforge::core::EncoderConfig kEncoderConfig{
    .codec = lensforge::core::VideoCodec::H264,
    .resolution = {1280, 720},
    .frame_rate = {30, 1},
    .target_bitrate = {2'000'000}};

struct StreamSession {
  lensforge::backends::gstreamer::GStreamerMediaPipeline pipeline;

  std::optional<std::chrono::nanoseconds> timestamp_origin{};

  bool started{false};
  bool failed{false};
};

GstClockTime to_gst_time(const std::optional<std::chrono::nanoseconds> &value) {
  if (!value || value->count() < 0) {
    return GST_CLOCK_TIME_NONE;
  }

  return static_cast<GstClockTime>(value->count());
}

GstClockTime
rebase_timestamp(const std::optional<std::chrono::nanoseconds> &timestamp,
                 const std::chrono::nanoseconds &origin) {
  if (!timestamp || *timestamp < origin) {
    return GST_CLOCK_TIME_NONE;
  }

  return to_gst_time(*timestamp - origin);
}

void fail_stream(GstAppSrc *source, StreamSession &session,
                 const char *message) noexcept {
  session.failed = true;

  g_printerr("RTSP stream error: %s\n", message);
  gst_app_src_end_of_stream(source);
}

void on_need_data(GstAppSrc *source, guint /*length*/,
                  gpointer user_data) noexcept {
  auto &session = *static_cast<StreamSession *>(user_data);

  if (session.failed) {
    return;
  }

  try {
    if (!session.started) {
      lensforge::media::IMediaPipeline &pipeline = session.pipeline;

      const auto configuration = pipeline.configure(kEncoderConfig);

      if (!configuration) {
        fail_stream(source, session, configuration.error().message.c_str());
        return;
      }

      const auto start_result = pipeline.start();

      if (!start_result) {
        fail_stream(source, session, start_result.error().message.c_str());
        return;
      }

      session.started = true;

      g_print("Synthetic camera started\n");
    }

    lensforge::media::IEncodedVideoSource &video_source = session.pipeline;

    auto result = video_source.read_video(std::chrono::seconds(2));

    if (!result) {
      fail_stream(source, session, result.error().message.c_str());
      return;
    }

    if (!result->has_value()) {
      fail_stream(source, session, "Timed out waiting for encoded video");
      return;
    }

    const auto &unit = result->value();

    if (unit.codec != lensforge::core::VideoCodec::H264 ||
        unit.payload.empty() || !unit.pts || unit.pts->count() < 0) {
      fail_stream(source, session, "Invalid encoded video access unit");
      return;
    }

    if (!session.timestamp_origin) {
      if (!unit.is_keyframe) {
        fail_stream(source, session, "Stream did not begin with a keyframe");
        return;
      }

      session.timestamp_origin = unit.pts;
    }

    const auto pts = rebase_timestamp(unit.pts, *session.timestamp_origin);

    if (pts == GST_CLOCK_TIME_NONE) {
      fail_stream(source, session, "Invalid presentation timestamp");
      return;
    }

    BufferPtr buffer{
        gst_buffer_new_allocate(nullptr, unit.payload.size(), nullptr),
        &gst_buffer_unref};

    if (!buffer) {
      fail_stream(source, session, "Failed to allocate GStreamer buffer");
      return;
    }

    const auto written = gst_buffer_fill(buffer.get(), 0, unit.payload.data(),
                                         unit.payload.size());

    if (written != unit.payload.size()) {
      fail_stream(source, session, "Failed to copy encoded video");
      return;
    }

    GST_BUFFER_PTS(buffer.get()) = pts;
    GST_BUFFER_DTS(buffer.get()) =
        rebase_timestamp(unit.dts, *session.timestamp_origin);
    GST_BUFFER_DURATION(buffer.get()) = to_gst_time(unit.duration);

    if (!unit.is_keyframe) {
      GST_BUFFER_FLAG_SET(buffer.get(), GST_BUFFER_FLAG_DELTA_UNIT);
    }

    if (unit.discontinuity) {
      GST_BUFFER_FLAG_SET(buffer.get(), GST_BUFFER_FLAG_DISCONT);
    }

    const auto flow_result = gst_app_src_push_buffer(source, buffer.release());

    if (flow_result != GST_FLOW_OK && flow_result != GST_FLOW_FLUSHING &&
        flow_result != GST_FLOW_EOS) {
      fail_stream(source, session, gst_flow_get_name(flow_result));
    }
  } catch (const std::exception &error) {
    fail_stream(source, session, error.what());
  } catch (...) {
    fail_stream(source, session, "Unexpected C++ exception");
  }
}

void destroy_session(gpointer user_data) noexcept {
  delete static_cast<StreamSession *>(user_data);
}

void on_media_configure(GstRTSPMediaFactory * /*factory*/,
                        GstRTSPMedia *rtsp_media,
                        gpointer /*user_data*/) noexcept {
  ElementPtr element{gst_rtsp_media_get_element(rtsp_media), &gst_object_unref};

  if (!element || !GST_IS_BIN(element.get())) {
    g_printerr("Failed to retrieve RTSP media pipeline\n");
    return;
  }

  ElementPtr source{gst_bin_get_by_name(GST_BIN(element.get()), "video_source"),
                    &gst_object_unref};

  if (!source || !GST_IS_APP_SRC(source.get())) {
    g_printerr("Failed to retrieve RTSP application source\n");
    return;
  }

  try {
    auto session = std::make_unique<StreamSession>();

    GstAppSrcCallbacks callbacks{};
    callbacks.need_data = &on_need_data;

    gst_app_src_set_callbacks(GST_APP_SRC(source.get()), &callbacks,
                              session.release(), &destroy_session);

    g_print("RTSP media session configured\n");
  } catch (...) {
    g_printerr("Failed to create RTSP media session\n");

    gst_app_src_end_of_stream(GST_APP_SRC(source.get()));
  }
}

gboolean on_shutdown(gpointer user_data) noexcept {
  auto *loop = static_cast<GMainLoop *>(user_data);

  g_main_loop_quit(loop);

  return G_SOURCE_CONTINUE;
}

void close_clients(GstRTSPServer *server) {
  GList *clients = gst_rtsp_server_client_filter(server, nullptr, nullptr);

  for (auto *item = clients; item; item = item->next) {
    gst_rtsp_client_close(GST_RTSP_CLIENT(item->data));
  }

  g_list_free_full(clients, &g_object_unref);
}

} // namespace

int main() {
  GError *error = nullptr;

  if (!gst_init_check(nullptr, nullptr, &error)) {
    g_printerr("GStreamer initialization failed: %s\n",
               error ? error->message : "Unknown error");

    g_clear_error(&error);
    return 1;
  }

  MainLoopPtr loop{g_main_loop_new(nullptr, FALSE), &g_main_loop_unref};
  ServerPtr server{gst_rtsp_server_new(), &g_object_unref};

  if (!loop || !server) {
    g_printerr("Failed to initialize RTSP server\n");
    return 1;
  }

  gst_rtsp_server_set_address(server.get(), "127.0.0.1");
  gst_rtsp_server_set_service(server.get(), "8554");

  FactoryPtr factory{gst_rtsp_media_factory_new(), &g_object_unref};
  MountPointsPtr mounts{gst_rtsp_server_get_mount_points(server.get()),
                        &g_object_unref};

  if (!factory || !mounts) {
    g_printerr("Failed to create RTSP media factory\n");
    return 1;
  }

  gst_rtsp_media_factory_set_launch(
      factory.get(), "( appsrc name=video_source "
                     "is-live=true format=time do-timestamp=false "
                     "block=false max-buffers=4 "
                     "caps=\"video/x-h264,"
                     "stream-format=(string)byte-stream,"
                     "alignment=(string)au\" "
                     "! rtph264pay name=pay0 pt=96 "
                     "config-interval=-1 aggregate-mode=none )");

  gst_rtsp_media_factory_set_shared(factory.get(), TRUE);
  gst_rtsp_media_factory_set_protocols(factory.get(), GST_RTSP_LOWER_TRANS_TCP);

  g_signal_connect(factory.get(), "media-configure",
                   G_CALLBACK(on_media_configure), nullptr);

  gst_rtsp_mount_points_add_factory(mounts.get(), "/live", factory.release());

  const auto server_id = gst_rtsp_server_attach(server.get(), nullptr);

  if (server_id == 0) {
    g_printerr("Failed to bind RTSP server to port 8554\n");
    return 1;
  }

  const auto sigint_id = g_unix_signal_add(SIGINT, &on_shutdown, loop.get());
  const auto sigterm_id = g_unix_signal_add(SIGTERM, &on_shutdown, loop.get());

  g_print("LensForge RTSP development server\n");
  g_print("Stream: rtsp://127.0.0.1:8554/live\n");
  g_print("Press Ctrl+C to stop\n");

  g_main_loop_run(loop.get());

  g_source_remove(server_id);
  g_source_remove(sigint_id);
  g_source_remove(sigterm_id);

  close_clients(server.get());

  g_print("RTSP server stopped\n");

  return 0;
}
