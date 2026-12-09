# Sound: plays the Sounds in Play's worlds through miniaudio. On top of
# engine/core; miniaudio and stb_vorbis come from
# cmake/SoundDependencies.cmake and are compiled in miniaudio_impl.c.

add_library(goblocks_miniaudio STATIC miniaudio_impl.c)
target_include_directories(goblocks_miniaudio SYSTEM PUBLIC ${GOBLOCKS_SOUND_DIR})
# Third-party code: its warnings are not ours to fix.
if(NOT MSVC)
    target_compile_options(goblocks_miniaudio PRIVATE -w)
endif()
target_link_libraries(goblocks_miniaudio PRIVATE ${CMAKE_DL_LIBS})
find_package(Threads REQUIRED)
target_link_libraries(goblocks_miniaudio PRIVATE Threads::Threads)
if(UNIX AND NOT APPLE)
    target_link_libraries(goblocks_miniaudio PRIVATE m)
endif()

add_library(goblocks_sound STATIC
    sound_world.cpp
    rolloff.cpp
    audio_output.cpp)
target_link_libraries(goblocks_sound PUBLIC goblocks_core PRIVATE goblocks_miniaudio)
goblocks_warnings(goblocks_sound)
# goblocks_warnings only turns warnings into errors (GOBLOCKS_WERROR); the
# warnings themselves are switched on here, as for the other engine modules.
if(MSVC)
    target_compile_options(goblocks_sound PRIVATE /W4)
else()
    target_compile_options(goblocks_sound PRIVATE -Wall -Wextra -Wpedantic)
endif()
