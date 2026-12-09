# Animation playback: KeyframeSequence clips, blended per joint by each
# Animator into Motor6D.Transform. Plain C++ on top of engine/core,
# engine/geometry (CFrame maths) and engine/formats (reading clip files).

add_library(goblocks_animation STATIC
    clip.cpp
    animator.cpp)
target_link_libraries(goblocks_animation PUBLIC goblocks_core PRIVATE goblocks_geometry goblocks_formats)
goblocks_warnings(goblocks_animation)
# goblocks_warnings only turns warnings into errors (GOBLOCKS_WERROR); the
# warnings themselves are switched on here, as for the other engine modules.
if(MSVC)
    target_compile_options(goblocks_animation PRIVATE /W4)
else()
    target_compile_options(goblocks_animation PRIVATE -Wall -Wextra -Wpedantic)
endif()
