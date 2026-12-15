cmake_minimum_required(VERSION 3.25)

project(
  LensForge
  VERSION 0.1.0
  DESCRIPTION "An extensible IP camera framework"
  LANGUAGES CXX)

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

add_executable(lensforge src/main.cpp)

target_compile_features(lensforge PRIVATE cxx_std_23)

target_link_libraries(lensforge PRIVATE lensforge::warnings)

set_target_properties(lensforge PROPERTIES CXX_EXTENSIONS OFF)

# ==================================================
# Testing
# ==================================================

include(CTest)

if(BUILD_TESTING)
  add_executable(lensforge_toolchain_test tests/toolchain_smoke.cpp)

  target_compile_features(lensforge_toolchain_test PRIVATE cxx_std_23)

  target_link_libraries(lensforge_toolchain_test PRIVATE lensforge::warnings)

  set_target_properties(lensforge_toolchain_test PROPERTIES CXX_EXTENSIONS OFF)

  add_test(NAME toolchain_smoke COMMAND lensforge_toolchain_test)
endif()
