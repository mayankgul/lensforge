find_package(PkgConfig REQUIRED)

pkg_check_modules(GSTREAMER_RTSP REQUIRED IMPORTED_TARGET
                  "gstreamer-rtsp-server-1.0>=1.24")

add_executable(lensforge_rtsp_demo src/main.cpp)

target_compile_features(lensforge_rtsp_demo PRIVATE cxx_std_23)

target_link_libraries(
  lensforge_rtsp_demo PRIVATE lensforge::gstreamer_backend PkgConfig::GSTREAMER
                              PkgConfig::GSTREAMER_RTSP lensforge::warnings)

set_target_properties(lensforge_rtsp_demo PROPERTIES CXX_EXTENSIONS OFF)

# ==================================================
# Reusable RTSP service
# ==================================================

add_library(lensforge_rtsp STATIC src/rtsp_server.cpp)

add_library(lensforge::rtsp ALIAS lensforge_rtsp)

target_compile_features(lensforge_rtsp PUBLIC cxx_std_23)

target_include_directories(lensforge_rtsp
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(
  lensforge_rtsp
  PUBLIC lensforge::camera
  PRIVATE PkgConfig::GSTREAMER PkgConfig::GSTREAMER_RTSP lensforge::warnings)

set_target_properties(lensforge_rtsp PROPERTIES CXX_EXTENSIONS OFF)
