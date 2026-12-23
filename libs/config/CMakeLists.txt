include(FetchContent)

FetchContent_Declare(
  tomlplusplus
  GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
  GIT_TAG v3.4.0
  GIT_SHALLOW TRUE)

FetchContent_MakeAvailable(tomlplusplus)

find_package(Threads REQUIRED)

add_library(
  lensforge_config STATIC
  src/application_config.cpp
  src/config_toml.cpp
  src/config_file.cpp
  src/atomic_file.cpp
  src/identity_store.cpp
  src/state_directory.cpp
  src/configuration_manager.cpp)

add_library(lensforge::config ALIAS lensforge_config)

target_compile_features(lensforge_config PUBLIC cxx_std_23)

target_include_directories(lensforge_config
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(
  lensforge_config
  PUBLIC lensforge::core Threads::Threads
  PRIVATE tomlplusplus::tomlplusplus lensforge::warnings)

set_target_properties(lensforge_config PROPERTIES CXX_EXTENSIONS OFF)
