#include "lensforge/media/media_pipeline.hpp"

#include <catch2/catch_test_macros.hpp>
#include <type_traits>

static_assert(std::is_abstract_v<lensforge::media::IMediaPipeline>);
static_assert(std::has_virtual_destructor_v<lensforge::media::IMediaPipeline>);

TEST_CASE("Default pipeline status is unconfigured", "[media][pipeline]") {
  const lensforge::media::PipelineStatus status{};

  CHECK(status.state == lensforge::media::PipelineState::Unconfigured);
  CHECK_FALSE(status.configured_encoder.has_value());
}
