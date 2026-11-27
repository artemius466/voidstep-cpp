cmake_minimum_required(VERSION 3.25)
project(Voidstep VERSION 1.0 LANGUAGES C CXX)

find_package(raylib 5.5 QUIET)
if(NOT TARGET raylib)
    include(FetchContent)
    set(BUILD_EXAMPLES OFF CACHE BOOL "Build raylib examples")
    FetchContent_Declare(raylib
        URL https://codeload.github.com/raysan5/raylib/tar.gz/refs/tags/5.5
        URL_HASH SHA256=aea98ecf5bc5c5e0b789a76de0083a21a70457050ea4cc2aec7566935f5e258e
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(raylib)
    set_target_properties(raylib PROPERTIES SYSTEM TRUE)
endif()

add_executable(voidstep
    src/main.cpp
    src/course.cpp
    src/renderer.cpp
    src/preferences.cpp
)
target_compile_features(voidstep PRIVATE cxx_std_20)
set_target_properties(voidstep PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(voidstep PRIVATE raylib)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(voidstep PRIVATE -Wall -Wextra -Wpedantic)
elseif(MSVC)
    target_compile_options(voidstep PRIVATE /W4)
endif()

add_custom_target(voidstep_assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:voidstep>/assets"
    VERBATIM
)
add_dependencies(voidstep voidstep_assets)
