# Jolt Physics (MIT licence): rigid bodies for engine/physics. Kept apart
# from Dependencies.cmake because the engine needs it even when the editor
# window is not built (tests, command-line tools, a future player).
# A prebuilt bundle, when one matches, already provides these targets
# (cmake/PrebuiltDeps.cmake), so there is nothing to fetch or build.
if(GOBLOCKS_DEPS_BUNDLE)
    return()
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# Jolt's switches have generic names (USE_ASSERTS, USE_AVX, ENABLE_INSTALL…)
# that another library could also read. So they are set as normal
# variables, which Jolt's option() calls honour (policy CMP0077), and
# unset again right after Jolt is configured: nothing lands in the cache
# and nothing leaks into libraries configured later.
set(JOLT_SWITCHES
    USE_ASSERTS=ON                         # cheap, and catches misuse in Debug
    ENABLE_ALL_WARNINGS=OFF                # its warnings are not ours to fix
    INTERPROCEDURAL_OPTIMIZATION=OFF       # keeps link times and sanitizers sane
    OVERRIDE_CXX_FLAGS=OFF                 # keep the sanitizer flags CI passes
    FLOATING_POINT_EXCEPTIONS_ENABLED=OFF
    DEBUG_RENDERER_IN_DEBUG_AND_RELEASE=OFF
    PROFILER_IN_DEBUG_AND_RELEASE=OFF
    ENABLE_OBJECT_STREAM=OFF
    ENABLE_INSTALL=OFF
    CPP_RTTI_ENABLED=ON                    # our code uses RTTI and exceptions
    CPP_EXCEPTIONS_ENABLED=ON
    JPH_USE_DX12=OFF JPH_USE_VK=OFF JPH_USE_MTL=OFF JPH_USE_CPU_COMPUTE=OFF
    # AVX2/FMA builds would not start on older CPUs; SSE4.2 runs everywhere we ship.
    USE_AVX=OFF USE_AVX2=OFF USE_LZCNT=OFF USE_TZCNT=OFF USE_F16C=OFF USE_FMADD=OFF)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
foreach(switch ${JOLT_SWITCHES})
    string(REPLACE "=" ";" pair ${switch})
    list(GET pair 0 name)
    list(GET pair 1 value)
    set(${name} ${value})
endforeach()

# v5.7.0, pinned by commit because tags can move.
FetchContent_Declare(JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG cf16769bb0ede9c45d57d06068ff0689e9702f5c
    SOURCE_SUBDIR Build
    SYSTEM)
FetchContent_MakeAvailable(JoltPhysics)

foreach(switch ${JOLT_SWITCHES})
    string(REPLACE "=" ";" pair ${switch})
    list(GET pair 0 name)
    unset(${name})
endforeach()
unset(CMAKE_POLICY_DEFAULT_CMP0077)

install(FILES ${joltphysics_SOURCE_DIR}/LICENSE RENAME jolt.LICENSE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID}/third-party)
