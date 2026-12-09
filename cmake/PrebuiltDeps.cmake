# Prebuilt dependency bundles (tools/deps.py, deps/README.md).
#
# SDL3, Luau, Jolt, Manifold, LZ4 and Zstandard take about half of a fresh
# build. A bundle is those libraries compiled once, by deps/CMakeLists.txt,
# from the same cmake/*.cmake files, and kept on the "deps" GitHub release.
# Its name (the key) records the OS, compilers, build type, compiler flags
# and a hash of the dependency files, so a bundle is only ever used by a
# build that would have compiled the very same libraries.
#
# When a matching bundle is found here, this file defines the same targets
# the cmake/*.cmake files would (SDL3::SDL3-static, Luau.VM, Jolt, …) as
# imported libraries, and those files return early. When none is found,
# nothing changes: the libraries are fetched and built from source.
#
# Turn it off with -DGOBLOCKS_PREBUILT_DEPS=OFF.
option(GOBLOCKS_PREBUILT_DEPS "Use a prebuilt dependency bundle when one matches this build" ON)
set(GOBLOCKS_DEPS_BUNDLE "")

# The key depends on deps/CMakeLists.txt too; reconfigure when it changes.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/deps/CMakeLists.txt)

if(GOBLOCKS_PREBUILT_DEPS)
    # Prints the key, then the bundle's folder if one was found or downloaded.
    execute_process(
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/deps.py find
            --c-compiler "${CMAKE_C_COMPILER_ID}${CMAKE_C_COMPILER_VERSION}"
            --cxx-compiler "${CMAKE_CXX_COMPILER_ID}${CMAKE_CXX_COMPILER_VERSION}"
            "--build-type=${CMAKE_BUILD_TYPE}"
            "--c-flags=${CMAKE_C_FLAGS}"
            "--cxx-flags=${CMAKE_CXX_FLAGS}"
        OUTPUT_VARIABLE found
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REPLACE "\n" ";" found "${found}")
    list(GET found 0 key)
    # tools/deps.py build reads the key from here.
    set(GOBLOCKS_DEPS_KEY ${key} CACHE INTERNAL "Name of the dependency bundle this build would use")
    list(LENGTH found count)
    if(count EQUAL 2)
        list(GET found 1 GOBLOCKS_DEPS_BUNDLE)
        message(STATUS "Using prebuilt dependencies: ${GOBLOCKS_DEPS_BUNDLE}")
    else()
        message(STATUS "No prebuilt dependencies for this build (${key}); building them from source. "
                       "To make and share them: python3 tools/deps.py build ${CMAKE_BINARY_DIR} --upload")
    endif()
endif()

if(GOBLOCKS_DEPS_BUNDLE)
    set(bundle ${GOBLOCKS_DEPS_BUNDLE})
    include(${bundle}/flags.cmake)  # Jolt_DEFINITIONS, Jolt_OPTIONS, manifold_*

    # Makes one imported static library: its file and its header folders.
    function(goblocks_prebuilt_library target file)
        add_library(${target} STATIC IMPORTED GLOBAL)
        set_target_properties(${target} PROPERTIES
            IMPORTED_LOCATION ${bundle}/lib/${file}
            INTERFACE_INCLUDE_DIRECTORIES "${ARGN}")
    endfunction()

    # SDL3 loads X11, Wayland and the GPU drivers at run time; it only
    # needs the maths library at link time.
    goblocks_prebuilt_library(SDL3::SDL3-static libSDL3.a ${bundle}/include/sdl3)
    set_target_properties(SDL3::SDL3-static PROPERTIES INTERFACE_LINK_LIBRARIES m)

    # Luau: seven libraries, linked the way Luau's own CMakeLists links them
    # (plus Bytecode -> Ast, see cmake/Luau.cmake). Config and Analysis are
    # the script editor's type checker (engine/codeedit).
    foreach(part Common Ast Bytecode Compiler VM Config Analysis)
        goblocks_prebuilt_library(Luau.${part} libLuau.${part}.a ${bundle}/include/luau/${part})
    endforeach()
    set_target_properties(Luau.Ast Luau.VM PROPERTIES INTERFACE_LINK_LIBRARIES Luau.Common)
    set_target_properties(Luau.Bytecode PROPERTIES INTERFACE_LINK_LIBRARIES "Luau.Common;Luau.Ast")
    set_target_properties(Luau.Compiler PROPERTIES INTERFACE_LINK_LIBRARIES "Luau.Ast;Luau.Bytecode")
    set_target_properties(Luau.Config PROPERTIES INTERFACE_LINK_LIBRARIES "Luau.Ast;Luau.Compiler;Luau.VM")
    set_target_properties(Luau.Analysis PROPERTIES INTERFACE_LINK_LIBRARIES "Luau.Ast;Luau.Config;Luau.Compiler;Luau.VM")

    goblocks_prebuilt_library(Jolt libJolt.a ${bundle}/include/jolt)
    set_target_properties(Jolt PROPERTIES
        INTERFACE_COMPILE_DEFINITIONS "${Jolt_DEFINITIONS}"
        INTERFACE_COMPILE_OPTIONS "${Jolt_OPTIONS}")

    goblocks_prebuilt_library(manifold libmanifold.a ${bundle}/include/manifold)
    set_target_properties(manifold PROPERTIES
        INTERFACE_COMPILE_DEFINITIONS "${manifold_DEFINITIONS}"
        INTERFACE_COMPILE_OPTIONS "${manifold_OPTIONS}")

    goblocks_prebuilt_library(goblocks_lz4 libgoblocks_lz4.a ${bundle}/include/lz4)
    goblocks_prebuilt_library(goblocks_zstd libgoblocks_zstd.a ${bundle}/include/zstd)

    # Their licences ship with the app, as they do in a source build.
    install(DIRECTORY ${bundle}/share/licenses/goblocks/third-party/
            DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID}/third-party)
endif()
