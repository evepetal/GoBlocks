# The renderer, in two libraries so most of it can be tested without a GPU:
#   goblocks_render     camera, materials, scene reading and culling (plain C++; part
#                       shapes come from engine/geometry, union meshes from
#                       engine/modeling, Jointed body skins from engine/characters;
#                       the interface's rectangles from engine/gui)
#   goblocks_renderer   the SDL GPU drawing code and its shaders (editor builds)

add_library(goblocks_render STATIC
    camera.cpp
    materials.cpp
    particles.cpp
    render_scene.cpp
    scene.cpp
    shadows.cpp)
target_link_libraries(goblocks_render PUBLIC goblocks_core goblocks_geometry goblocks_modeling goblocks_characters goblocks_gui)
goblocks_warnings(goblocks_render)
if(NOT MSVC)
    target_compile_options(goblocks_render PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(GOBLOCKS_BUILD_EDITOR)
    include(${PROJECT_SOURCE_DIR}/cmake/Shaders.cmake)
    add_library(goblocks_renderer STATIC renderer.cpp post_effects.cpp textures.cpp)
    target_link_libraries(goblocks_renderer PUBLIC goblocks_render SDL3::SDL3-static)
    goblocks_compile_shaders(goblocks_renderer ${CMAKE_CURRENT_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.vert
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.frag
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/part.vert
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/part.frag
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/grid.vert
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/grid.frag
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow.vert
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow.frag
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinned.vert
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinned_shadow.vert
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/gui.vert
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/gui.frag
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/post_down.frag
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/post_up.frag
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sun_rays.frag
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/composite.frag
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle.vert
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle.frag)
    goblocks_warnings(goblocks_renderer)
    if(NOT MSVC)
        target_compile_options(goblocks_renderer PRIVATE -Wall -Wextra)
    endif()
endif()
