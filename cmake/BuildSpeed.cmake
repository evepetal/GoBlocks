# Optional settings that make builds faster. All are OFF by default, so a
# plain `cmake -S . -B build && cmake --build build` builds every file on
# its own, links with the system linker, and gives the clearest compiler
# errors. Turn them on when you rebuild often:
#
#   cmake -S . -B build -DGOBLOCKS_UNITY_BUILD=ON -DGOBLOCKS_PRECOMPILED_HEADERS=ON -DGOBLOCKS_USE_MOLD=ON
#
# CI turns on mold only. It leaves unity builds and precompiled headers off
# on purpose: CI is the gate that proves the plain build above works, and
# both can hide a missing #include (a file then compiles only because a
# neighbour in its batch, or the precompiled header, included it first).
#
# None of them changes what the program does. If a build fails only with
# one of them on, the cause is almost always one of the two cases written
# next to the option below.

# Unity build: CMake glues several .cpp files of one target into a single
# file before compiling, so shared headers are parsed once per batch
# instead of once per file. Only GoBlocks' own targets use it.
# Breaks when two .cpp files of the same target each define a `static`
# function or an anonymous-namespace name with the same name: give one of
# them a more specific name.
option(GOBLOCKS_UNITY_BUILD "Compile GoBlocks' own files in batches (faster full builds)" OFF)

# Precompiled headers: the standard library headers that almost every file
# includes are parsed once per target and reused. Only standard headers are
# listed, so this cannot hide a missing #include of a GoBlocks header.
# Breaks only if a file relies on a standard header it forgot to include;
# add the #include to that file.
option(GOBLOCKS_PRECOMPILED_HEADERS "Precompile common standard headers (faster builds)" OFF)

# mold is a much faster linker than the default one, which matters most
# for the editor and test executables that link many libraries.
# Arch Linux: sudo pacman -S --needed mold
option(GOBLOCKS_USE_MOLD "Link with the mold linker if it is installed" OFF)

if(GOBLOCKS_USE_MOLD)
    find_program(GOBLOCKS_MOLD_PATH mold)
    if(GOBLOCKS_MOLD_PATH AND NOT MSVC)
        # -fuse-ld=mold works with both GCC (12.1 or newer) and Clang.
        add_link_options(-fuse-ld=mold)
        message(STATUS "GoBlocks: linking with mold (${GOBLOCKS_MOLD_PATH})")
    else()
        message(WARNING "GOBLOCKS_USE_MOLD is ON but mold was not found; using the default linker")
    endif()
endif()

# The standard headers used by most GoBlocks files (counted with
# `grep -h '#include <' -r engine editor | sort | uniq -c | sort -rn`).
set(GOBLOCKS_COMMON_STD_HEADERS
    <algorithm> <cstdint> <functional> <map> <memory> <optional>
    <string> <string_view> <unordered_map> <utility> <variant> <vector>)

# Applies the options above to one GoBlocks target. Called for every
# GoBlocks library, executable and test (through goblocks_warnings in the
# root CMakeLists.txt), never for third-party libraries.
function(goblocks_build_speed target)
    if(GOBLOCKS_UNITY_BUILD)
        # Batches of 8 keep the gain while leaving error messages and
        # rebuilds after a one-file edit reasonably small.
        set_target_properties(${target} PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 8)
    endif()
    if(GOBLOCKS_PRECOMPILED_HEADERS)
        get_target_property(type ${target} TYPE)
        if(NOT type STREQUAL "INTERFACE_LIBRARY")
            target_precompile_headers(${target} PRIVATE ${GOBLOCKS_COMMON_STD_HEADERS})
        endif()
    endif()
endfunction()
