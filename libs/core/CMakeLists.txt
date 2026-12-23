add_library(lensforge_core STATIC src/video_types.cpp
                                  src/camera_capabilities.cpp src/uuid.cpp)

add_library(lensforge::core ALIAS lensforge_core)

target_compile_features(lensforge_core PUBLIC cxx_std_23)

target_include_directories(lensforge_core
                           PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(lensforge_core PRIVATE lensforge::warnings)

set_target_properties(lensforge_core PROPERTIES CXX_EXTENSIONS OFF)
