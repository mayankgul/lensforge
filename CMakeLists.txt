cmake_minimum_required(VERSION 3.25)

project(
  LensForge
  VERSION 0.1.0
  DESCRIPTION "An extensible IP camera framework"
  LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(LENSFORGE_ENABLE_GSTREAMER "Enable the GStreamer backend" OFF)
option(LENSFORGE_ENABLE_RTSP "Enable the RTSP streaming service" OFF)

# ==================================================
# Libraries
# ==================================================

add_subdirectory(libs/core)
add_subdirectory(libs/media)
add_subdirectory(libs/camera)
add_subdirectory(libs/config)

# ==================================================
# Backends
# ==================================================

add_subdirectory(backends/mock)

if(LENSFORGE_ENABLE_GSTREAMER)
  add_subdirectory(backends/gstreamer)
endif()

# ==================================================
# Services
# ==================================================

if(LENSFORGE_ENABLE_RTSP)
  if(NOT LENSFORGE_ENABLE_GSTREAMER)
    message(FATAL_ERROR "RTSP currently requires the GStreamer backend")
  endif()

  add_subdirectory(services/rtsp)
endif()

# ==================================================
# Compiler warnings
# ==================================================

add_library(lensforge_warnings INTERFACE)

add_library(lensforge::warnings ALIAS lensforge_warnings)

target_compile_options(
  lensforge_warnings
  INTERFACE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall>
            $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wextra>
            $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wpedantic>
            $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wshadow>
            $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wconversion>
            $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wsign-conversion>
            $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wnon-virtual-dtor>)

# ==================================================
# Main application
# ==================================================

if(LENSFORGE_ENABLE_RTSP)
  add_executable(lensforge src/rtsp_main.cpp)
else()
  add_executable(lensforge src/main.cpp)
endif()

target_compile_features(lensforge PRIVATE cxx_std_23)

target_link_libraries(lensforge PRIVATE lensforge::mock_backend
                                        lensforge::warnings)

if(LENSFORGE_ENABLE_RTSP)
  target_link_libraries(
    lensforge PRIVATE lensforge::rtsp lensforge::camera lensforge::config
                      lensforge::gstreamer_backend PkgConfig::GSTREAMER)
endif()

set_target_properties(lensforge PROPERTIES CXX_EXTENSIONS OFF)
#
# ==================================================
# Testing
# ==================================================

include(CTest)

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
