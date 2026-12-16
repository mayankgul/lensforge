add_library(lensforge_mock_backend STATIC src/mock_media_pipeline.cpp)

add_library(lensforge::mock_backend ALIAS lensforge_mock_backend)

target_compile_features(lensforge_mock_backend PUBLIC cxx_std_23)

target_include_directories(lensforge_mock_backend
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(
  lensforge_mock_backend
  PUBLIC lensforge::media
  PRIVATE lensforge::warnings)

set_target_properties(lensforge_mock_backend PROPERTIES CXX_EXTENSIONS OFF)
