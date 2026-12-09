# Compiles GLSL shaders to SPIR-V at build time and wraps each one in a C++
# header (a uint32_t array), so the binary carries its shaders and needs no
# shader files at run time.
#
# Uses glslangValidator from the system when there is one (Linux distros
# and the Flatpak SDK ship it). Otherwise builds it from a pinned glslang
# release. glslang is only a build tool: none of its code ends up in
# GoBlocks, but it is listed in THIRD_PARTY_NOTICES.md all the same.

find_program(GLSLANG_VALIDATOR glslangValidator)
if(GLSLANG_VALIDATOR)
    set(GOBLOCKS_GLSLANG ${GLSLANG_VALIDATOR})
    message(STATUS "Shaders: using ${GLSLANG_VALIDATOR}")
else()
    include(FetchContent)
    set(ENABLE_OPT OFF CACHE BOOL "" FORCE)            # no SPIRV-Tools needed
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
    set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glslang
        GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
        GIT_TAG d1af4663be4afac702c852479b233a93272165b9  # 16.7.0; a commit, because tags can move
        SYSTEM)
    FetchContent_MakeAvailable(glslang)
    set(GOBLOCKS_GLSLANG $<TARGET_FILE:glslang-standalone>)
    message(STATUS "Shaders: building glslangValidator from glslang 16.7.0")
endif()

# goblocks_compile_shaders(<target> <output dir> <shader files...>)
# Writes <output dir>/shaders/<name>.<stage>.h for each shader, defining
# kNameStage (for example part.frag -> kPartFrag), and makes <target>
# depend on them.
function(goblocks_compile_shaders target out_dir)
    set(headers)
    foreach(src ${ARGN})
        get_filename_component(file ${src} NAME)          # part.frag
        get_filename_component(stem ${src} NAME_WE)       # part
        get_filename_component(ext ${src} LAST_EXT)       # .frag
        string(SUBSTRING ${ext} 1 -1 stage)
        string(SUBSTRING ${stem} 0 1 first)
        string(TOUPPER ${first} first)
        string(SUBSTRING ${stem} 1 -1 rest)
        string(SUBSTRING ${stage} 0 1 sfirst)
        string(TOUPPER ${sfirst} sfirst)
        string(SUBSTRING ${stage} 1 -1 srest)
        set(var "k${first}${rest}${sfirst}${srest}")
        set(header ${out_dir}/shaders/${file}.h)
        add_custom_command(
            OUTPUT ${header}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${out_dir}/shaders
            COMMAND ${GOBLOCKS_GLSLANG} -V --quiet --target-env vulkan1.0 --vn ${var} -o ${header} ${src}
            DEPENDS ${src} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common.glsl
                    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/skin.glsl
            COMMENT "Compiling shader ${file}"
            VERBATIM)
        list(APPEND headers ${header})
    endforeach()
    add_custom_target(${target}_shaders DEPENDS ${headers})
    add_dependencies(${target} ${target}_shaders)
    target_include_directories(${target} PRIVATE ${out_dir})
endfunction()
