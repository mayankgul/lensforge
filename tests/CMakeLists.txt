# ==================================================
# Toolchain smoke test
# ==================================================

add_executable(lensforge_toolchain_test toolchain_smoke.cpp)

target_compile_features(lensforge_toolchain_test PRIVATE cxx_std_23)

target_link_libraries(lensforge_toolchain_test PRIVATE lensforge::warnings)

set_target_properties(lensforge_toolchain_test PROPERTIES CXX_EXTENSIONS OFF)

add_test(NAME toolchain_smoke COMMAND lensforge_toolchain_test)

# ==================================================
# Catch2 dependency
# ==================================================

include(FetchContent)

# Avoid non-standard __COUNTER__ macro in Catch2.
set(CATCH_CONFIG_NO_COUNTER ON)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

FetchContent_Declare(
  Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG v3.15.2
  GIT_SHALLOW TRUE)

FetchContent_MakeAvailable(Catch2)

# ==================================================
# Unit tests
# ==================================================

add_executable(
  lensforge_unit_tests
  expected_test.cpp
  core/video_types_test.cpp
  core/camera_capabilities_test.cpp
  core/uuid_test.cpp
  media/media_pipeline_test.cpp
  media/encoded_video_test.cpp
  media/media_distributor_test.cpp
  camera/camera_controller_test.cpp
  config/application_config_test.cpp
  config/config_toml_test.cpp
  config/config_file_test.cpp
  config/identity_store_test.cpp
  config/configuration_manager_test.cpp
  backends/mock_media_pipeline_test.cpp)

target_compile_features(lensforge_unit_tests PRIVATE cxx_std_23)

target_link_libraries(
  lensforge_unit_tests
  PRIVATE Catch2::Catch2WithMain lensforge::mock_backend lensforge::camera
          lensforge::config lensforge::warnings)

set_target_properties(lensforge_unit_tests PROPERTIES CXX_EXTENSIONS OFF)

# Register Catch2 test cases with CTest
list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")

include(Catch)

catch_discover_tests(lensforge_unit_tests)

# ==================================================
# GStreamer integration test
# ==================================================

if(LENSFORGE_ENABLE_GSTREAMER)
  add_executable(lensforge_gstreamer_smoke integration/gstreamer_smoke.cpp)

  target_compile_features(lensforge_gstreamer_smoke PRIVATE cxx_std_23)

  target_link_libraries(lensforge_gstreamer_smoke PRIVATE PkgConfig::GSTREAMER
                                                          lensforge::warnings)

  set_target_properties(lensforge_gstreamer_smoke PROPERTIES CXX_EXTENSIONS OFF)

  add_test(NAME gstreamer_smoke COMMAND lensforge_gstreamer_smoke)

  set_tests_properties(gstreamer_smoke PROPERTIES TIMEOUT 20 LABELS integration)

  # GStreamer backend integration tests
  add_executable(lensforge_gstreamer_tests
                 integration/gstreamer_media_pipeline_test.cpp)

  target_compile_features(lensforge_gstreamer_tests PRIVATE cxx_std_23)

  target_link_libraries(
    lensforge_gstreamer_tests
    PRIVATE Catch2::Catch2WithMain lensforge::gstreamer_backend
            lensforge::camera lensforge::warnings)

  set_target_properties(lensforge_gstreamer_tests PROPERTIES CXX_EXTENSIONS OFF)

  catch_discover_tests(
    lensforge_gstreamer_tests
    TEST_PREFIX
    "gstreamer_backend: "
    PROPERTIES
    TIMEOUT
    30
    LABELS
    integration)
endif()

# ==================================================
# RTSP end-to-end integration tests
# ==================================================

if(LENSFORGE_ENABLE_RTSP)
  find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)

  add_executable(lensforge_rtsp_test_client integration/rtsp_test_client.cpp)

  target_compile_features(lensforge_rtsp_test_client PRIVATE cxx_std_23)

  target_link_libraries(lensforge_rtsp_test_client PRIVATE PkgConfig::GSTREAMER
                                                           lensforge::warnings)

  set_target_properties(lensforge_rtsp_test_client PROPERTIES CXX_EXTENSIONS
                                                              OFF)

  foreach(scenario IN
          ITEMS playback_reconnect multiple_clients shutdown_restart config_cli
                config_playback identity_persistence)
    add_test(
      NAME rtsp_${scenario}
      COMMAND
        "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/integration/rtsp_e2e.py"
        "$<TARGET_FILE:lensforge>" "$<TARGET_FILE:lensforge_rtsp_test_client>"
        "${scenario}")

    set_tests_properties(rtsp_${scenario} PROPERTIES TIMEOUT 180 LABELS
                                                     "integration;rtsp")
  endforeach()
endif()
