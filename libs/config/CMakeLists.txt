add_library(lensforge_config STATIC src/application_config.cpp)

add_library(lensforge::config ALIAS lensforge_config)

target_compile_features(lensforge_config PUBLIC cxx_std_23)

target_include_directories(lensforge_config
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(
  lensforge_config
  PUBLIC lensforge::core
  PRIVATE lensforge::warnings)

set_target_properties(lensforge_config PROPERTIES CXX_EXTENSIONS OFF)
