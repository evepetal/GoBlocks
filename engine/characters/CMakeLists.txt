# Character rigs: the Blocky and Jointed presets and the skins that bend
# Jointed bodies at their joints. Plain C++ on top of engine/core and
# engine/geometry; no third-party library.

add_library(goblocks_characters STATIC
    rig_presets.cpp
    body_skin.cpp
    spawn.cpp
    humanoid_controller.cpp
    follow_camera.cpp
    humanoid_state.cpp
    respawn.cpp)
target_link_libraries(goblocks_characters PUBLIC goblocks_core goblocks_geometry)
goblocks_warnings(goblocks_characters)
# goblocks_warnings only turns warnings into errors (GOBLOCKS_WERROR); the
# warnings themselves are switched on here, as for the other engine modules.
if(MSVC)
    target_compile_options(goblocks_characters PRIVATE /W4)
else()
    target_compile_options(goblocks_characters PRIVATE -Wall -Wextra -Wpedantic)
endif()
