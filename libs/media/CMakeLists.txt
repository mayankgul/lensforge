add_library(lensforge_media INTERFACE)

add_library(lensforge::media ALIAS lensforge_media)

target_compile_features(lensforge_media INTERFACE cxx_std_23)

target_include_directories(lensforge_media
                           INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(lensforge_media INTERFACE lensforge::core)
