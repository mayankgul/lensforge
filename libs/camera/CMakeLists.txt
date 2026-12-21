find_package(Threads REQUIRED)

add_library(lensforge_camera STATIC src/camera_controller.cpp)

add_library(lensforge::camera ALIAS lensforge_camera)

target_compile_features(lensforge_camera PUBLIC cxx_std_23)

target_include_directories(lensforge_camera
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(
  lensforge_camera
  PUBLIC lensforge::media Threads::Threads
  PRIVATE lensforge::warnings)

set_target_properties(lensforge_camera PROPERTIES CXX_EXTENSIONS OFF)
