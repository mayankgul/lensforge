find_package(PkgConfig REQUIRED)

pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET GLOBAL
                  "gstreamer-1.0>=1.24" "gstreamer-app-1.0>=1.24")

# ==================================================
# GStreamer backend
# ==================================================

add_library(lensforge_gstreamer_backend STATIC src/gstreamer_media_pipeline.cpp)

add_library(lensforge::gstreamer_backend ALIAS lensforge_gstreamer_backend)

target_compile_features(lensforge_gstreamer_backend PUBLIC cxx_std_23)

target_include_directories(lensforge_gstreamer_backend
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(
  lensforge_gstreamer_backend
  PUBLIC lensforge::media
  PRIVATE PkgConfig::GSTREAMER lensforge::warnings)

set_target_properties(lensforge_gstreamer_backend PROPERTIES CXX_EXTENSIONS OFF)
