# Third-party libraries for the editor, pinned to exact versions. Each one is
# listed with its licence in THIRD_PARTY_NOTICES.md.
include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# SDL3 has its own file, cmake/SDL.cmake.
include(${CMAKE_CURRENT_LIST_DIR}/SDL.cmake)

# Dear ImGui, docking branch (MIT licence). No CMake of its own.
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.93.1-docking
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR not-a-cmake-project  # we compile it ourselves below
    SYSTEM)

# Luau is fetched by cmake/Luau.cmake: the engine needs it even without the
# editor window.

# NanoSVG: rasterises the Lucide SVG icons (zlib licence). Header-only.
FetchContent_Declare(nanosvg
    GIT_REPOSITORY https://github.com/memononen/nanosvg.git
    GIT_TAG 239e102ec2c691f2902e20ace2ed36ee4a35cfe6
    SOURCE_SUBDIR not-a-cmake-project  # headers only; do not add its CMake
    SYSTEM)

FetchContent_MakeAvailable(imgui nanosvg)

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_link_libraries(imgui PUBLIC SDL3::SDL3-static)

add_library(nanosvg INTERFACE)
target_include_directories(nanosvg SYSTEM INTERFACE ${nanosvg_SOURCE_DIR}/src)
