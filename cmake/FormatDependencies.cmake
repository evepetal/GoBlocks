# Compression libraries for place files, pinned to exact versions. Used by
# engine/formats for native binary files (.gbp/.gbm) and to read Roblox
# binary files, which compress chunks with either of them. Both are listed
# with their licences in THIRD_PARTY_NOTICES.md.
#
# Built from their sources here (not through their own CMake projects) so
# only the parts GoBlocks uses are compiled, with no assembly and no threads.
# A prebuilt bundle, when one matches, already provides these targets
# (cmake/PrebuiltDeps.cmake), so there is nothing to fetch or build.
if(GOBLOCKS_DEPS_BUNDLE)
    return()
endif()

include(FetchContent)
enable_language(C)

FetchContent_Declare(lz4
    GIT_REPOSITORY https://github.com/lz4/lz4.git
    GIT_TAG v1.11.1
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR not-a-cmake-project  # we compile it ourselves below
    SYSTEM)
FetchContent_Declare(zstd
    GIT_REPOSITORY https://github.com/facebook/zstd.git
    GIT_TAG v1.6.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR not-a-cmake-project
    SYSTEM)
FetchContent_MakeAvailable(lz4 zstd)

# LZ4 (BSD-2-Clause for lib/): the block format only, plus the high
# compression variant used for saving.
add_library(goblocks_lz4 STATIC ${lz4_SOURCE_DIR}/lib/lz4.c ${lz4_SOURCE_DIR}/lib/lz4hc.c)
target_include_directories(goblocks_lz4 SYSTEM PUBLIC ${lz4_SOURCE_DIR}/lib)
set_target_properties(goblocks_lz4 PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Zstandard (BSD-3-Clause; its alternative GPLv2 licence is not used).
file(GLOB GOBLOCKS_ZSTD_SOURCES
    ${zstd_SOURCE_DIR}/lib/common/*.c
    ${zstd_SOURCE_DIR}/lib/compress/*.c
    ${zstd_SOURCE_DIR}/lib/decompress/*.c)
add_library(goblocks_zstd STATIC ${GOBLOCKS_ZSTD_SOURCES})
target_include_directories(goblocks_zstd SYSTEM PUBLIC ${zstd_SOURCE_DIR}/lib)
# Portable C only: no hand-written assembly decoder, no worker threads.
target_compile_definitions(goblocks_zstd PRIVATE ZSTD_DISABLE_ASM=1 ZSTD_MULTITHREAD=0)
set_target_properties(goblocks_zstd PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Their licences ship with every build, beside the others.
install(FILES ${lz4_SOURCE_DIR}/lib/LICENSE RENAME lz4.LICENSE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID}/third-party)
install(FILES ${zstd_SOURCE_DIR}/LICENSE RENAME zstd.LICENSE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID}/third-party)
