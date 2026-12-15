cmake_minimum_required(VERSION 3.10)

project(
  LensForge
  VERSION 0.1.0
  DESCRIPTION "An extensible IP camera framework",
  LANGUAGES CXX)

# Main Application
add_executable(lensforge src/main.cpp)

target_compile_features(lensforge PRIVATE cxx_std_23)
