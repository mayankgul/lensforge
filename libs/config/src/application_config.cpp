#include "lensforge/config/application_config.hpp"
#include "lensforge/core/camera_capabilities.hpp"
#include "lensforge/core/result.hpp"
#include "lensforge/core/video_types.hpp"
#include <expected>

namespace lensforge::config {

core::Result<void>
validate_application_config(const ApplicationConfig &config) {
  auto valid = core::validate_encoder_config(config.encoder);

  if (!valid) {
    return valid;
  }

  //  NOTE: current RTSP implementation supports H264 only
  if (config.encoder.codec != core::VideoCodec::H264) {
    return std::unexpected(
        core::Error{core::ErrorCode::Unsupported,
                    "The current RTSP service requires H264 video"});
  }

  return {};
}

core::Result<void> validate_application_config_for_capabilities(
    const ApplicationConfig &config,
    const core::CameraCapabilities &capabilities) {
  auto valid = validate_application_config(config);

  if (!valid) {
    return valid;
  }

  return core::validate_encoder_config_for_capabilities(config.encoder,
                                                        capabilities);
}

} // namespace lensforge::config
