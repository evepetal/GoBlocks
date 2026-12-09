# Builds the prebuilt dependency bundle: the pinned third-party libraries,
# compiled, with their headers and licences, laid out in one folder.
# tools/deps.py runs it; deps/README.md shows how to run it by hand.
#
# It includes the very same cmake/*.cmake files the main build uses, so a
# bundle holds exactly what the main build would otherwise compile itself.
# cmake/PrebuiltDeps.cmake reads the layout made here:
#
#   lib/            one static library per target
#   include/<lib>/  the headers each library's users need
#   flags.cmake     compile definitions and options the libraries require
#                   of their users (Jolt's must match exactly)
#   share/licenses/goblocks/third-party/   the libraries' licence files
cmake_minimum_required(VERSION 3.28)
project(GoBlocksDeps LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)  # the same as the main build
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(GNUInstallDirs)
set(GOBLOCKS_APP_ID goblocks)  # names the licence folder below

set(GOBLOCKS_CMAKE ${CMAKE_CURRENT_LIST_DIR}/../cmake)
include(${GOBLOCKS_CMAKE}/SDL.cmake)
include(${GOBLOCKS_CMAKE}/Luau.cmake)
include(${GOBLOCKS_CMAKE}/Jolt.cmake)
include(${GOBLOCKS_CMAKE}/Manifold.cmake)
include(${GOBLOCKS_CMAKE}/FormatDependencies.cmake)

set(BUNDLED_TARGETS
    SDL3-static
    Luau.Common Luau.Ast Luau.Bytecode Luau.Compiler Luau.VM Luau.Config Luau.Analysis
    Jolt manifold goblocks_lz4 goblocks_zstd)

# Some of these are EXCLUDE_FROM_ALL; this makes a plain build build them.
add_custom_target(bundle ALL)
add_dependencies(bundle ${BUNDLED_TARGETS})

# Libraries.
foreach(target ${BUNDLED_TARGETS})
    install(FILES $<TARGET_FILE:${target}> DESTINATION lib)
endforeach()

# Headers, one folder per library.
install(DIRECTORY ${sdl3_SOURCE_DIR}/include/SDL3 ${sdl3_BINARY_DIR}/include-revision/SDL3
        DESTINATION include/sdl3)
foreach(part Common Ast Bytecode Compiler VM Config Analysis)
    install(DIRECTORY ${luau_SOURCE_DIR}/${part}/include/ DESTINATION include/luau/${part})
endforeach()
install(DIRECTORY ${joltphysics_SOURCE_DIR}/Jolt DESTINATION include/jolt
        FILES_MATCHING PATTERN "*.h" PATTERN "*.inl")
install(DIRECTORY ${manifold_SOURCE_DIR}/include/manifold ${manifold_BINARY_DIR}/include/manifold
        DESTINATION include/manifold)
install(FILES ${lz4_SOURCE_DIR}/lib/lz4.h ${lz4_SOURCE_DIR}/lib/lz4hc.h DESTINATION include/lz4)
install(FILES ${zstd_SOURCE_DIR}/lib/zstd.h ${zstd_SOURCE_DIR}/lib/zstd_errors.h
              ${zstd_SOURCE_DIR}/lib/zdict.h DESTINATION include/zstd)

# The definitions and options each library asks of the code that uses it,
# evaluated for this build type. Jolt's matter most: its headers change
# shape with JPH_DEBUG, JPH_ENABLE_ASSERTS and friends, so users must see
# the same values the library was compiled with.
set(flags "# Written by deps/CMakeLists.txt. Read by cmake/PrebuiltDeps.cmake.\n")
foreach(target Jolt manifold)
    string(APPEND flags
        "set(${target}_DEFINITIONS \"$<TARGET_PROPERTY:${target},INTERFACE_COMPILE_DEFINITIONS>\")\n"
        "set(${target}_OPTIONS \"$<TARGET_PROPERTY:${target},INTERFACE_COMPILE_OPTIONS>\")\n")
endforeach()
file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/flags.cmake CONTENT "${flags}")
install(FILES ${CMAKE_BINARY_DIR}/flags.cmake DESTINATION .)
