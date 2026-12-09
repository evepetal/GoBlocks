# SDL3: window, input and the GPU API (zlib licence), pinned to an exact
# release. Built static so the app carries exactly the version tested here.
# Used by engine/render (goblocks_renderer) and the editor.

# A prebuilt bundle, when one matches, already provides these targets
# (cmake/PrebuiltDeps.cmake), so there is nothing to fetch or build.
if(GOBLOCKS_DEPS_BUNDLE)
    return()
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET ON)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-3.4.22
    GIT_SHALLOW TRUE
    SYSTEM)
FetchContent_MakeAvailable(SDL3)

install(FILES ${sdl3_SOURCE_DIR}/LICENSE.txt RENAME sdl3.LICENSE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID}/third-party)
