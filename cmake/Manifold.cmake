# Manifold: robust mesh booleans for solid modelling (Apache-2.0). Listed in
# THIRD_PARTY_NOTICES.md. Kept apart from Dependencies.cmake because the
# engine needs it even when the editor window is not built.
include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# Only the 3D core: no 2D CrossSection (that would pull in Clipper2), no
# parallel backend (TBB), no tests or language bindings.
set(MANIFOLD_CROSS_SECTION OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PAR OFF CACHE BOOL "" FORCE)
set(MANIFOLD_TEST OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PYBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_JSBIND OFF CACHE BOOL "" FORCE)
# Manifold defaults to a shared library; link it into the app instead.
set(_goblocks_saved_shared ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF)
FetchContent_Declare(manifold
    GIT_REPOSITORY https://github.com/elalish/manifold.git
    GIT_TAG 32271a1a999ce721ffaf5ab10e9746ceeb696547  # v3.5.5; a commit, because tags can move
    EXCLUDE_FROM_ALL  # build only what we link, and install none of it
    SYSTEM)
FetchContent_MakeAvailable(manifold)
set(BUILD_SHARED_LIBS ${_goblocks_saved_shared})
