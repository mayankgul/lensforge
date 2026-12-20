find_package(Threads REQUIRED)

add_library(lensforge_media STATIC src/media_distributor.cpp)

add_library(lensforge::media ALIAS lensforge_media)

target_compile_features(lensforge_media PUBLIC cxx_std_23)

target_include_directories(lensforge_media
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(
  lensforge_media
  PUBLIC lensforge::core
  PRIVATE Threads::Threads lensforge::warnings)

set_target_properties(lensforge_media PROPERTIES CXX_EXTENSIONS OFF)
