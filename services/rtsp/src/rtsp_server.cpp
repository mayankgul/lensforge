#include "lensforge/services/rtsp/rtsp_server.hpp"
#include "lensforge/camera/camera_controller.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include "lensforge/media/media_distributor.hpp"

#include <cstdint>
#include <exception>
#include <expected>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>
#include <gst/rtsp-server/rtsp-server.h>

#include <atomic>
#include <chrono>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace lensforge::services::rtsp {

namespace {

using ElementPtr = std::unique_ptr<GstElement, decltype(&gst_object_unref)>;
using BufferPtr = std::unique_ptr<GstBuffer, decltype(&gst_buffer_unref)>;
using ServerPtr = std::unique_ptr<GstRTSPServer, decltype(&g_object_unref)>;
using FactoryPtr =
    std::unique_ptr<GstRTSPMediaFactory, decltype(&g_object_unref)>;
using MountPointsPtr =
    std::unique_ptr<GstRTSPMountPoints, decltype(&g_object_unref)>;
using SessionPoolPtr =
    std::unique_ptr<GstRTSPSessionPool, decltype(&g_object_unref)>;

constexpr auto kReadInterval = std::chrono::milliseconds{200};
constexpr auto kMediaTimeout = std::chrono::seconds{3};

constexpr media::VideoQueueLimits kQueueLimits{.max_units = 30,
                                               .max_bytes = 4U * 1024U * 1024U};

struct FactoryContext {
  std::weak_ptr<camera::CameraController> controller;
  std::atomic<bool> stopping{false};
};

struct StreamSession {
  std::shared_ptr<FactoryContext> context;
  std::shared_ptr<media::VideoSubscription> subscription;
  std::optional<std::chrono::nanoseconds> timestamp_origin;

  bool ended{false};
};

GstClockTime
to_gst_time(const std::optional<std::chrono::nanoseconds> &timestamp) {
  if (!timestamp || timestamp->count() < 0) {
    return GST_CLOCK_TIME_NONE;
  }

  return static_cast<GstClockTime>(timestamp->count());
}

GstClockTime
rebase_timestamp(const std::optional<std::chrono::nanoseconds> &timestamp,
                 std::chrono::nanoseconds origin) {
  if (!timestamp || *timestamp < origin) {
    return GST_CLOCK_TIME_NONE;
  }

  return to_gst_time(*timestamp - origin);
}

void end_stream(GstAppSrc *source, StreamSession &session,
                const char *reason) noexcept {
  if (session.ended) {
    return;
  }

  session.ended = true;

  g_print("RTSP stream ended: %s\n", reason);

  gst_app_src_end_of_stream(source);
}

void on_need_data(GstAppSrc *source, guint /*length*/,
                  gpointer user_data) noexcept {
  auto &session = *static_cast<StreamSession *>(user_data);

  if (session.ended) {
    return;
  }

  try {
    if (session.context->stopping.load()) {
      end_stream(source, session, "Server stopping");
      return;
    }

    // subscribe on first demand, not when the
    // media object is initially constructed
    if (!session.subscription) {
      const auto controller = session.context->controller.lock();

      if (!controller) {
        end_stream(source, session, "Camera unavailable");
        return;
      }

      auto subscribed = controller->subscribe(kQueueLimits);

      if (!subscribed) {
        end_stream(source, session, subscribed.error().message.c_str());
        return;
      }

      session.subscription = std::move(*subscribed);

      g_print("RTSP video subscription created\n");
    }

    const auto deadline = std::chrono::steady_clock::now() + kMediaTimeout;

    std::optional<media::VideoDelivery> delivery;

    while (!delivery) {
      if (session.context->stopping.load()) {
        end_stream(source, session, "Server stopping");
        return;
      }

      auto result = session.subscription->read(kReadInterval);

      if (!result) {
        end_stream(source, session, result.error().message.c_str());
        return;
      }

      if (session.context->stopping.load()) {
        end_stream(source, session, "Server stopping");
        return;
      }

      if (result->has_value()) {
        delivery = std::move(result->value());
        break;
      }

      if (std::chrono::steady_clock::now() >= deadline) {
        end_stream(source, session, "Timed out waiting for video");
        return;
      }
    }

    if (!delivery->unit) {
      end_stream(source, session, "Missing video access unit");
      return;
    }

    const auto &unit = *delivery->unit;

    if (unit.codec != core::VideoCodec::H264 || unit.payload.empty() ||
        !unit.pts || unit.pts->count() < 0) {
      end_stream(source, session, "Invalid H264 access unit");
      return;
    }

    if (!session.timestamp_origin) {
      if (!unit.is_keyframe) {
        end_stream(source, session, "Stream did not begin with a keyframe");
        return;
      }

      session.timestamp_origin = unit.pts;
    }

    const auto pts = rebase_timestamp(unit.pts, *session.timestamp_origin);

    if (pts == GST_CLOCK_TIME_NONE) {
      end_stream(source, session, "Invalid presentation timestamp");
      return;
    }

    BufferPtr buffer{
        gst_buffer_new_allocate(nullptr, unit.payload.size(), nullptr),
        &gst_buffer_unref};

    if (!buffer) {
      end_stream(source, session, "Buffer allocation failed");
      return;
    }

    const auto written = gst_buffer_fill(buffer.get(), 0, unit.payload.data(),
                                         unit.payload.size());

    if (written != unit.payload.size()) {
      end_stream(source, session, "Buffer copy failed");
      return;
    }

    GST_BUFFER_PTS(buffer.get()) = pts;
    GST_BUFFER_DTS(buffer.get()) =
        rebase_timestamp(unit.dts, *session.timestamp_origin);
    GST_BUFFER_DURATION(buffer.get()) = to_gst_time(unit.duration);

    if (!unit.is_keyframe) {
      GST_BUFFER_FLAG_SET(buffer.get(), GST_BUFFER_FLAG_DELTA_UNIT);
    }

    if (delivery->discontinuity || unit.discontinuity) {
      GST_BUFFER_FLAG_SET(buffer.get(), GST_BUFFER_FLAG_DISCONT);
    }

    const auto flow = gst_app_src_push_buffer(source, buffer.release());

    if (flow != GST_FLOW_OK && flow != GST_FLOW_FLUSHING &&
        flow != GST_FLOW_EOS) {
      end_stream(source, session, gst_flow_get_name(flow));
    }
  } catch (const std::exception &exception) {
    end_stream(source, session, exception.what());
  } catch (...) {
    end_stream(source, session, "Unexpected streaming exception");
  }
}

void destroy_session(gpointer user_data) noexcept {
  delete static_cast<StreamSession *>(user_data);
}

void destroy_factory_context(gpointer user_data,
                             GClosure * /*closure*/) noexcept {
  delete static_cast<std::shared_ptr<FactoryContext> *>(user_data);
}

void on_media_configure(GstRTSPMediaFactory * /*factory*/,
                        GstRTSPMedia *rtsp_media, gpointer user_data) noexcept {
  try {
    const auto context =
        *static_cast<std::shared_ptr<FactoryContext> *>(user_data);

    ElementPtr element{gst_rtsp_media_get_element(rtsp_media),
                       &gst_object_unref};

    if (!element || !GST_IS_BIN(element.get())) {
      g_printerr("Failed to retrieve RTSP media\n");
      return;
    }

    ElementPtr source{
        gst_bin_get_by_name(GST_BIN(element.get()), "video_source"),
        &gst_object_unref};

    if (!source || !GST_IS_APP_SRC(source.get())) {
      g_printerr("Failed to retrieve RTSP appsrc\n");
      return;
    }

    if (context->stopping.load()) {
      gst_app_src_end_of_stream(GST_APP_SRC(source.get()));
      return;
    }

    // newly prepared media instance must receive
    // fresh subscription and timestamp origin
    gst_rtsp_media_set_reusable(rtsp_media, FALSE);

    auto session = std::make_unique<StreamSession>();

    session->context = context;

    GstAppSrcCallbacks callbacks{};
    callbacks.need_data = &on_need_data;

    gst_app_src_set_callbacks(GST_APP_SRC(source.get()), &callbacks,
                              session.release(), &destroy_session);

    g_print("RTSP media session configured\n");
  } catch (const std::exception &exception) {
    g_printerr("RTSP media configuration failed: %s\n", exception.what());
  } catch (...) {
    g_printerr("RTSP media configuration failed\n");
  }
}

GstRTSPFilterResult remove_session(GstRTSPSessionPool * /*pool*/,
                                   GstRTSPSession * /*session*/,
                                   gpointer /*user_data*/
                                   ) noexcept {
  return GST_RTSP_FILTER_REMOVE;
}

void close_clients(GstRTSPServer *server) {
  GList *clients = gst_rtsp_server_client_filter(server, nullptr, nullptr);

  for (auto *item = clients; item != nullptr; item = item->next) {
    gst_rtsp_client_close(GST_RTSP_CLIENT(item->data));
  }

  g_list_free_full(clients, &g_object_unref);
}

void clear_sessions(GstRTSPServer *server) {
  SessionPoolPtr pool{gst_rtsp_server_get_session_pool(server),
                      &g_object_unref};

  if (!pool) {
    return;
  }

  GList *remaining =
      gst_rtsp_session_pool_filter(pool.get(), &remove_session, nullptr);

  g_list_free_full(remaining, &g_object_unref);
}

} // namespace

struct RtspServer::Impl {
  explicit Impl(const std::shared_ptr<camera::CameraController> &owner,
                std::uint16_t requested_port)
      : controller{owner}, port{requested_port} {}

  std::weak_ptr<camera::CameraController> controller;

  const std::uint16_t port;
  std::uint16_t bound_port{};

  std::shared_ptr<FactoryContext> context;

  ServerPtr server{nullptr, &g_object_unref};

  guint source_id{};
};

RtspServer::RtspServer(
    const std::shared_ptr<camera::CameraController> &controller,
    std::uint16_t port)
    : impl_{std::make_unique<Impl>(controller, port)} {}

RtspServer::~RtspServer() { stop(); }

bool RtspServer::is_running() const noexcept { return impl_->source_id != 0; }

std::uint16_t RtspServer::bound_port() const noexcept {
  return impl_->bound_port;
}

core::Result<void> RtspServer::start() {
  if (is_running()) {
    return {};
  }

  const auto controller = impl_->controller.lock();

  if (!controller ||
      controller->status().state != camera::ControllerState::Running) {
    return std::unexpected(core::Error{core::ErrorCode::NotReady,
                                       "Camera controller is not running"});
  }

  GError *raw_error = nullptr;

  if (!gst_init_check(nullptr, nullptr, &raw_error)) {
    core::Error error{core::ErrorCode::InternalError,
                      raw_error ? raw_error->message
                                : "GStreamer initialization failed"};

    g_clear_error(&raw_error);
    return std::unexpected(std::move(error));
  }

  g_clear_error(&raw_error);

  ServerPtr server{gst_rtsp_server_new(), &g_object_unref};

  if (!server) {
    return std::unexpected(core::Error{core::ErrorCode::InternalError,
                                       "Failed to create RTSP server"});
  }

  gst_rtsp_server_set_address(server.get(), "127.0.0.1");

  const auto service = std::to_string(impl_->port);
  gst_rtsp_server_set_service(server.get(), service.c_str());

  FactoryPtr factory{gst_rtsp_media_factory_new(), &g_object_unref};

  MountPointsPtr mounts{gst_rtsp_server_get_mount_points(server.get()),
                        &g_object_unref};

  if (!factory || !mounts) {
    return std::unexpected(core::Error{core::ErrorCode::InternalError,
                                       "Failed to create RTSP media factory"});
  }

  auto context = std::make_shared<FactoryContext>();
  context->controller = controller;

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
  gst_rtsp_media_factory_set_suspend_mode(factory.get(),
                                          GST_RTSP_SUSPEND_MODE_NONE);
  gst_rtsp_media_factory_set_protocols(factory.get(), GST_RTSP_LOWER_TRANS_TCP);

  auto callback_context =
      std::make_unique<std::shared_ptr<FactoryContext>>(context);

  g_signal_connect_data(
      factory.get(), "media-configure", G_CALLBACK(on_media_configure),
      callback_context.release(), &destroy_factory_context, G_CONNECT_DEFAULT);

  gst_rtsp_mount_points_add_factory(mounts.get(), "/live", factory.release());

  const auto source_id = gst_rtsp_server_attach(server.get(), nullptr);

  if (source_id == 0) {
    return std::unexpected(core::Error{core::ErrorCode::InternalError,
                                       "Failed to bind RTSP server to port " +
                                           std::to_string(impl_->port)});
  }

  const auto actual_port = gst_rtsp_server_get_bound_port(server.get());

  if (actual_port <= 0 || actual_port > 65535) {
    g_source_remove(source_id);

    return std::unexpected(core::Error{core::ErrorCode::InternalError,
                                       "Failed to determine bound RTSP port"});
  }

  impl_->bound_port = static_cast<std::uint16_t>(actual_port);

  impl_->context = std::move(context);
  impl_->server = std::move(server);
  impl_->source_id = source_id;

  return {};
}

void RtspServer::stop() {
  if (!impl_->server) {
    return;
  }

  // tell media callbacks to stop consuming video
  impl_->context->stopping.store(true);

  // stop accepting new connections
  if (impl_->source_id != 0) {
    g_source_remove(impl_->source_id);

    impl_->source_id = 0;
  }

  // close active clients and remove their sessions
  close_clients(impl_->server.get());

  clear_sessions(impl_->server.get());

  impl_->server.reset();
  impl_->context.reset();

  impl_->bound_port = 0;
}

} // namespace lensforge::services::rtsp
