#pragma once

#include "lensforge/media/media_pipeline.hpp"

#include <cstdint>
#include <optional>

namespace lensforge::backends::mock {

enum class MockStartFailure : std::uint8_t { Recoverable, Unrecoverable };

class MockMediaPipeline final : public media::IMediaPipeline {
public:
  MockMediaPipeline();

  [[nodiscard]] core::Result<core::CameraCapabilities>
  capabilities() const override;

  [[nodiscard]] media::PipelineStatus status() const noexcept override;

  [[nodiscard]] core::Result<void>
  configure(const core::EncoderConfig &config) override;

  [[nodiscard]] core::Result<void> start() override;
  [[nodiscard]] core::Result<void> stop() override;

  // fail the next actual start ateempt
  void fail_next_start(MockStartFailure failure) noexcept;

  // simulate an unrecoverable pipeline failure
  void inject_fault() noexcept;

private:
  core::CameraCapabilities capabilities_;
  media::PipelineStatus status_{};
  std::optional<MockStartFailure> pending_start_failure_{};
};

} // namespace lensforge::backends::mock
