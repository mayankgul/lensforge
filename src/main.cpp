#include "lensforge/backends/mock/mock_media_pipeline.hpp"
#include "lensforge/core/video_types.hpp"
#include "lensforge/media/media_pipeline.hpp"

#include <iostream>
#include <memory>

int main() {
  std::cout << "LensForge v0.1.0\n";

  std::unique_ptr<lensforge::media::IMediaPipeline> pipeline =
      std::make_unique<lensforge::backends::mock::MockMediaPipeline>();

  const lensforge::core::EncoderConfig config{
      .codec = lensforge::core::VideoCodec::H264,
      .resolution = {1920, 1080},
      .frame_rate = {30, 1},
      .target_bitrate = {4'000'000}};

  const auto configure_result = pipeline->configure(config);

  if (!configure_result) {
    std::cerr << "Configuration failed: " << configure_result.error().message
              << '\n';

    return 1;
  }

  std::cout << "Mock pipeline configured\n";

  const auto start_result = pipeline->start();

  if (!start_result) {
    std::cerr << "Start failed: " << start_result.error().message << '\n';

    return 1;
  }

  std::cout << "Mock pipeline started\n";

  const auto stop_result = pipeline->stop();

  if (!stop_result) {
    std::cerr << "Stop failed: " << stop_result.error().message << '\n';

    return 1;
  }

  std::cout << "Mock pipeline stopped\n";

  return 0;
}
