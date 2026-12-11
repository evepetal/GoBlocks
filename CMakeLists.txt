cmake_minimum_required(VERSION 3.28)  # FetchContent EXCLUDE_FROM_ALL
project(GoBlocks VERSION 0.0.1 LANGUAGES C CXX)  # C: SDL3, LZ4 and Zstandard are C

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(GNUInstallDirs)

option(GOBLOCKS_BUILD_TESTS "Build the test suite" ON)
option(GOBLOCKS_WERROR "Treat warnings in GoBlocks' own code as errors" OFF)
option(GOBLOCKS_BUILD_EDITOR "Build the editor window (fetches SDL3, Dear ImGui, Luau, NanoSVG)" ON)
set(GOBLOCKS_APP_ID "io.github.evepetal.GoBlocks" CACHE STRING "Desktop application id")

find_package(Python3 REQUIRED COMPONENTS Interpreter)
include(cmake/BuildSpeed.cmake)  # optional unity builds, precompiled headers, mold; all off by default
include(cmake/PrebuiltDeps.cmake)  # use compiled third-party libraries when a matching bundle exists

# Regenerate the reflection tables whenever the API database changes. The
# generator fails the build if the database is inconsistent or declares an
# excluded (online-only) class or global.
set(API_SOURCES
    ${CMAKE_SOURCE_DIR}/api/classes.gbapi
    ${CMAKE_SOURCE_DIR}/api/enums.gbapi
    ${CMAKE_SOURCE_DIR}/api/globals.gbapi
    ${CMAKE_SOURCE_DIR}/api/excluded.gbapi)
set(API_OUT ${CMAKE_BINARY_DIR}/generated)
add_custom_command(
    OUTPUT ${API_OUT}/reflection.gen.hpp ${API_OUT}/api.json
    COMMAND Python3::Interpreter -I ${CMAKE_SOURCE_DIR}/tools/gen_api.py ${CMAKE_SOURCE_DIR} ${API_OUT}
    DEPENDS ${API_SOURCES} ${CMAKE_SOURCE_DIR}/tools/gen_api.py ${CMAKE_SOURCE_DIR}/engine/core/api_types.hpp
    COMMENT "Generating GoBlocks API tables")
add_custom_target(goblocks_api DEPENDS ${API_OUT}/reflection.gen.hpp)

add_library(goblocks_core STATIC
    engine/core/value.cpp
    engine/core/reflection.cpp
    engine/core/instance.cpp
    engine/core/instance_id.cpp
    engine/core/attributes.cpp
    engine/core/tags.cpp
    engine/core/brickcolor.cpp
    engine/core/collision_groups.cpp
    engine/core/lighting.cpp
    engine/core/material_variants.cpp
    engine/core/clone.cpp)
add_dependencies(goblocks_core goblocks_api)
target_include_directories(goblocks_core PUBLIC ${CMAKE_SOURCE_DIR} ${API_OUT})
if(MSVC)
    target_compile_options(goblocks_core PRIVATE /W4)
else()
    target_compile_options(goblocks_core PRIVATE -Wall -Wextra -Wpedantic)
endif()
# Warnings as errors for our own code only, never for the pinned libraries.
# Every GoBlocks target passes through here, so it is also where the
# optional build-speed settings from cmake/BuildSpeed.cmake attach.
function(goblocks_warnings target)
    if(GOBLOCKS_WERROR)
        target_compile_options(${target} PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/WX,-Werror>)
    endif()
    goblocks_build_speed(${target})
endfunction()
goblocks_warnings(goblocks_core)

# Scripting: the Luau VM, the sandbox, the task scheduler and every binding
# scripts see. Needs Luau, so it is fetched even without the editor.
include(cmake/Luau.cmake)
# The Luau data types scripts see (Vector3, CFrame, Color3…), one file each.
# Each file names its Luau callbacks after the metamethod they implement
# (index, tostring, m_lerp…), in an anonymous namespace. That reads well, but
# two such files in one unity batch would define the same names twice, so
# these files are always compiled alone. Add a new type file to this list
# and it is covered.
set(GOBLOCKS_SCRIPT_TYPE_SOURCES
    engine/script/types/register.cpp
    engine/script/types/math.cpp
    engine/script/types/vector3.cpp
    engine/script/types/vector2.cpp
    engine/script/types/color3.cpp
    engine/script/types/cframe.cpp
    engine/script/types/udim.cpp
    engine/script/types/brickcolor.cpp
    engine/script/types/misc.cpp
    engine/script/types/sequences.cpp
    engine/script/types/random.cpp)
set_source_files_properties(${GOBLOCKS_SCRIPT_TYPE_SOURCES} PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
add_library(goblocks_script STATIC
    engine/script/script_vm.cpp
    engine/script/scheduler.cpp
    engine/script/luau_util.cpp
    engine/script/values.cpp
    engine/script/enums.cpp
    engine/script/instance_api.cpp
    engine/script/globals.cpp
    engine/script/signals.cpp
    engine/script/script_runner.cpp
    engine/script/local_player.cpp
    engine/script/pack.cpp
    engine/script/datastore_api.cpp
    engine/script/lighting_api.cpp
    engine/script/material_api.cpp
    engine/script/remotes.cpp
    engine/script/sound_api.cpp
    engine/script/humanoid_api.cpp
    engine/script/run_service.cpp
    engine/script/touch_events.cpp
    engine/script/collision_groups_api.cpp
    engine/script/collection_service.cpp
    engine/script/animation_api.cpp
    ${GOBLOCKS_SCRIPT_TYPE_SOURCES})
target_link_libraries(goblocks_script PUBLIC goblocks_core goblocks_codec goblocks_datastore Luau.VM Luau.Compiler PRIVATE goblocks_profile goblocks_animation)
target_compile_definitions(goblocks_script PRIVATE GOBLOCKS_VERSION="${PROJECT_VERSION}")
if(MSVC)
    target_compile_options(goblocks_script PRIVATE /W4)
else()
    target_compile_options(goblocks_script PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_script)
add_subdirectory(engine/input)
add_subdirectory(engine/backpack)

# Solid modelling: shapes and booleans (engine/geometry, the only code that
# sees Manifold) and the Union/Intersect/Negate/Separate tools on instances
# (engine/modeling).
include(cmake/Manifold.cmake)
include(cmake/MeshDependencies.cmake)
add_library(goblocks_geometry STATIC
    engine/geometry/mesh_file.cpp
    engine/geometry/primitives.cpp
    engine/geometry/solid.cpp)
target_link_libraries(goblocks_geometry PUBLIC goblocks_core PRIVATE manifold)
target_include_directories(goblocks_geometry SYSTEM PRIVATE ${GOBLOCKS_MESH_DIR}/cgltf)
add_library(goblocks_modeling STATIC
    engine/modeling/operation_data.cpp
    engine/modeling/solid_modeling.cpp)
target_link_libraries(goblocks_modeling PUBLIC goblocks_geometry goblocks_core)
foreach(target goblocks_geometry goblocks_modeling)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    goblocks_warnings(${target})
endforeach()

# Character rigs (Blocky and Jointed). See engine/characters/CMakeLists.txt.
add_subdirectory(engine/characters)
# Animation playback (Animator, KeyframeSequence clips). See engine/animation/CMakeLists.txt.
add_subdirectory(engine/animation)

# Script editing without the UI: text buffer, Luau colours, errors and
# completions. See engine/codeedit/CMakeLists.txt.
add_subdirectory(engine/codeedit)

# The on-screen interface (ScreenGuis), with its text rasteriser and font.
# See engine/gui/CMakeLists.txt and cmake/GuiDependencies.cmake.
include(cmake/GuiDependencies.cmake)
add_subdirectory(engine/gui)

# Sound playback (miniaudio). See engine/sound/CMakeLists.txt and
# cmake/SoundDependencies.cmake, which reuses the stb commit pinned above.
include(cmake/SoundDependencies.cmake)
add_subdirectory(engine/sound)

# Reading and writing place and model files (native formats, Roblox import).
add_library(goblocks_formats STATIC
    engine/formats/xml.cpp
    engine/formats/base64.cpp
    engine/formats/value_text.cpp
    engine/formats/native_xml.cpp
    engine/formats/roblox_xml.cpp
    engine/formats/roblox_attributes.cpp
    engine/formats/files.cpp
    engine/formats/document.cpp
    engine/formats/compression.cpp
    engine/formats/native_binary.cpp
    engine/formats/roblox_binary.cpp
    engine/formats/operations.cpp)
include(cmake/FormatDependencies.cmake)
target_link_libraries(goblocks_formats PUBLIC goblocks_core PRIVATE goblocks_modeling goblocks_lz4 goblocks_zstd)
if(MSVC)
    target_compile_options(goblocks_formats PRIVATE /W4)
else()
    target_compile_options(goblocks_formats PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_formats)

# Undo and redo. Its own library so the object model stays usable without
# it, and so the editor and the plugin layer depend on one clear module.
add_library(goblocks_history STATIC engine/history/history.cpp)
target_link_libraries(goblocks_history PUBLIC goblocks_core)
if(MSVC)
    target_compile_options(goblocks_history PRIVATE /W4)
else()
    target_compile_options(goblocks_history PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_history)

# Values leaving a script (remote arguments, data store values) as plain
# C++ data, and their JSON form. No Luau: engine/script/pack.cpp converts.
add_library(goblocks_codec STATIC engine/codec/json.cpp)
target_link_libraries(goblocks_codec PUBLIC goblocks_core)
if(MSVC)
    target_compile_options(goblocks_codec PRIVATE /W4)
else()
    target_compile_options(goblocks_codec PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_codec)

# Data store values in local files beside the place, with a throwaway
# overlay for Play. No Luau: engine/script/datastore_api.cpp binds it.
add_library(goblocks_datastore STATIC engine/datastore/local_store.cpp)
if(MSVC)
    target_compile_options(goblocks_datastore PRIVATE /W4)
else()
    target_compile_options(goblocks_datastore PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_datastore)

# Play's server and client worlds: server-to-client replication.
add_library(goblocks_replication STATIC engine/replication/replicator.cpp engine/replication/remote_bus.cpp)
target_link_libraries(goblocks_replication PUBLIC goblocks_core goblocks_codec)
if(MSVC)
    target_compile_options(goblocks_replication PRIVATE /W4)
else()
    target_compile_options(goblocks_replication PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_replication)

# The frame profiler: named zones per frame for the editor's Profiler panel.
# No dependencies, so any module may mark zones.
add_library(goblocks_profile STATIC engine/profile/profiler.cpp)
target_include_directories(goblocks_profile PUBLIC ${CMAKE_SOURCE_DIR})
if(MSVC)
    target_compile_options(goblocks_profile PRIVATE /W4)
else()
    target_compile_options(goblocks_profile PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_profile)

# Plugin host, Selection and ChangeHistoryService. No Luau here: the script
# runtime plugs in through PluginRunner, so this builds and tests on its own.
add_library(goblocks_plugins STATIC
    engine/plugins/selection.cpp
    engine/plugins/change_history.cpp
    engine/plugins/settings.cpp
    engine/plugins/plugin.cpp
    engine/plugins/plugin_host.cpp
    engine/plugins/plugin_mouse.cpp)
target_link_libraries(goblocks_plugins PUBLIC goblocks_history)
if(MSVC)
    target_compile_options(goblocks_plugins PRIVATE /W4)
else()
    target_compile_options(goblocks_plugins PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_plugins)

# Rigid-body physics on Jolt (MIT). Jolt is linked privately: nothing
# outside engine/physics sees its headers or build flags.
include(cmake/Jolt.cmake)
add_library(goblocks_physics STATIC
    engine/physics/materials.cpp
    engine/physics/assemblies.cpp
    engine/physics/part_shapes.cpp
    engine/physics/body_builder.cpp
    engine/physics/constraints.cpp
    engine/physics/physics_world.cpp)
target_link_libraries(goblocks_physics PUBLIC goblocks_core PRIVATE goblocks_modeling Jolt)
if(MSVC)
    target_compile_options(goblocks_physics PRIVATE /W4)
else()
    target_compile_options(goblocks_physics PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_physics)

# Plugins on Luau: the PluginRunner the editor uses and the `plugin` global.
# Kept apart from goblocks_plugins so the host stays testable without Luau.
add_library(goblocks_plugins_luau STATIC
    engine/plugins/luau/luau_runner.cpp
    engine/plugins/luau/plugin_api.cpp
    engine/plugins/luau/services_api.cpp)
target_link_libraries(goblocks_plugins_luau PUBLIC goblocks_plugins goblocks_script)
if(MSVC)
    target_compile_options(goblocks_plugins_luau PRIVATE /W4)
else()
    target_compile_options(goblocks_plugins_luau PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_plugins_luau)

add_executable(goblocks app/main.cpp)
target_link_libraries(goblocks PRIVATE goblocks_core goblocks_formats)
target_compile_definitions(goblocks PRIVATE GOBLOCKS_VERSION="${PROJECT_VERSION}")
goblocks_warnings(goblocks)

if(GOBLOCKS_BUILD_EDITOR)
    include(cmake/Dependencies.cmake)
endif()

# The 3D renderer: camera, part meshes, materials, and (in editor builds)
# the GPU drawing code. See engine/render/CMakeLists.txt.
add_subdirectory(engine/render)
add_subdirectory(editor/tools)
add_subdirectory(editor/settings)

if(GOBLOCKS_BUILD_EDITOR)
    add_library(goblocks_editor STATIC
        editor/editor.cpp editor/editor_main.cpp editor/actions.cpp editor/toolbar.cpp editor/style.cpp editor/icons.cpp
        editor/explorer.cpp editor/properties.cpp editor/toolbox.cpp editor/avatar.cpp editor/output.cpp editor/profiler.cpp editor/viewport.cpp
        editor/transform_tools.cpp editor/tools/overlay_imgui.cpp
        editor/settings_dialog.cpp editor/self_test.cpp editor/files.cpp editor/modeling.cpp editor/play.cpp editor/play_input.cpp editor/plugins.cpp editor/plugin_input.cpp)
    target_link_libraries(goblocks_editor PUBLIC goblocks_core goblocks_profile goblocks_history goblocks_formats goblocks_modeling goblocks_plugins goblocks_plugins_luau goblocks_renderer goblocks_tools goblocks_settings goblocks_script imgui nanosvg Luau.VM Luau.Compiler goblocks_physics goblocks_replication goblocks_characters goblocks_input goblocks_backpack)
    target_sources(goblocks_editor PRIVATE editor/clipboard.cpp editor/context_menu.cpp)  # own line: keeps merges with the list above clean
    target_link_libraries(goblocks_editor PUBLIC goblocks_sound)  # own line, for the same reason
    # Script tabs (own lines, for clean merges like clipboard.cpp above).
    target_sources(goblocks_editor PRIVATE editor/script_editor.cpp editor/code_view.cpp)
    target_sources(goblocks_editor PRIVATE editor/hotbar.cpp)  # own line, for clean merges
    target_link_libraries(goblocks_editor PUBLIC goblocks_codeedit)
    target_compile_definitions(goblocks_editor PRIVATE
        GOBLOCKS_VERSION="${PROJECT_VERSION}" GOBLOCKS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    if(NOT MSVC)
        target_compile_options(goblocks_editor PRIVATE -Wall -Wextra)
    endif()
    goblocks_warnings(goblocks_editor)
    target_link_libraries(goblocks PRIVATE goblocks_editor)
    target_compile_definitions(goblocks PRIVATE GOBLOCKS_HAS_EDITOR=1)
    foreach(dep imgui nanosvg)  # SDL3's and Luau's: cmake/SDL.cmake, cmake/Luau.cmake
        install(FILES ${${dep}_SOURCE_DIR}/LICENSE.txt RENAME ${dep}.LICENSE.txt
                DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID}/third-party)
    endforeach()
endif()

install(TARGETS goblocks RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES ${API_OUT}/api.json DESTINATION ${CMAKE_INSTALL_DATADIR}/goblocks)
install(FILES packaging/${GOBLOCKS_APP_ID}.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/${GOBLOCKS_APP_ID}.metainfo.xml
        DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES packaging/${GOBLOCKS_APP_ID}.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

install(DIRECTORY assets/icons/lucide/ DESTINATION ${CMAKE_INSTALL_DATADIR}/goblocks/icons/lucide)
install(FILES assets/icons/icons.map DESTINATION ${CMAKE_INSTALL_DATADIR}/goblocks/icons)
install(FILES assets/luau/members.d.luau DESTINATION ${CMAKE_INSTALL_DATADIR}/goblocks/luau)

# Flatpak picks up licences from share/licenses/<app id>/.
install(FILES LICENSE NOTICE THIRD_PARTY_NOTICES.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID})

if(GOBLOCKS_BUILD_TESTS)
    enable_testing()
    add_executable(test_properties tests/test_properties.cpp)
    target_link_libraries(test_properties PRIVATE goblocks_core)
    goblocks_warnings(test_properties)
    add_test(NAME properties COMMAND test_properties)
    add_executable(test_script tests/test_script.cpp)
    target_link_libraries(test_script PRIVATE goblocks_script)
    goblocks_warnings(test_script)
    # Each .luau file under tests/luau is a script run in a fresh VM; see
    # tests/test_script.cpp for the conventions.
    add_test(NAME script COMMAND test_script ${CMAKE_SOURCE_DIR}/tests/luau)

    add_executable(test_geometry tests/test_geometry.cpp)
    target_link_libraries(test_geometry PRIVATE goblocks_geometry)
    goblocks_warnings(test_geometry)
    add_test(NAME geometry COMMAND test_geometry)
    add_executable(test_solid_modeling tests/test_solid_modeling.cpp)
    target_link_libraries(test_solid_modeling PRIVATE goblocks_modeling)
    goblocks_warnings(test_solid_modeling)
    add_test(NAME solid_modeling COMMAND test_solid_modeling)
    add_executable(test_characters tests/test_characters.cpp)
    target_link_libraries(test_characters PRIVATE goblocks_characters)
    goblocks_warnings(test_characters)
    add_test(NAME characters COMMAND test_characters)
    add_executable(test_codeedit tests/test_codeedit.cpp)
    target_link_libraries(test_codeedit PRIVATE goblocks_codeedit)
    target_compile_definitions(test_codeedit PRIVATE GOBLOCKS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    goblocks_warnings(test_codeedit)
    add_test(NAME codeedit COMMAND test_codeedit)

    add_executable(test_humanoid tests/test_humanoid.cpp)
    target_link_libraries(test_humanoid PRIVATE goblocks_characters)
    goblocks_warnings(test_humanoid)
    add_test(NAME humanoid COMMAND test_humanoid)
    add_executable(test_character_play tests/test_character_play.cpp)
    target_link_libraries(test_character_play PRIVATE goblocks_characters goblocks_physics)
    goblocks_warnings(test_character_play)
    add_test(NAME character_play COMMAND test_character_play)
    add_executable(test_gui tests/test_gui.cpp)
    target_link_libraries(test_gui PRIVATE goblocks_gui)
    goblocks_warnings(test_gui)
    add_test(NAME gui COMMAND test_gui)
    add_executable(test_sound tests/test_sound.cpp)
    target_link_libraries(test_sound PRIVATE goblocks_sound)
    goblocks_warnings(test_sound)
    add_test(NAME sound COMMAND test_sound)

    foreach(t camera scene render_scene particles)
        add_executable(test_${t} tests/test_${t}.cpp)
        target_link_libraries(test_${t} PRIVATE goblocks_render)
        goblocks_warnings(test_${t})
        add_test(NAME ${t} COMMAND test_${t})
    endforeach()
    if(GOBLOCKS_BUILD_EDITOR)
        # Draws a small scene offscreen and checks the pixels. Skipped (exit
        # code 77) where there is no Vulkan device, such as the Flatpak
        # build sandbox.
        add_executable(test_render tests/test_render.cpp)
        target_link_libraries(test_render PRIVATE goblocks_renderer)
        goblocks_warnings(test_render)
        add_test(NAME render COMMAND test_render)
        # The GPU driver (Mesa in CI) keeps a few allocations until exit,
        # which LeakSanitizer reports. They are not ours: leak checking stays
        # on for every other test.
        set_tests_properties(render PROPERTIES SKIP_RETURN_CODE 77
                             ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
    endif()
    add_executable(test_tools tests/test_tools.cpp)
    target_link_libraries(test_tools PRIVATE goblocks_tools)
    goblocks_warnings(test_tools)
    add_test(NAME tools COMMAND test_tools)
    add_executable(test_settings tests/test_settings.cpp)
    target_link_libraries(test_settings PRIVATE goblocks_settings)
    goblocks_warnings(test_settings)
    add_test(NAME settings COMMAND test_settings)
    add_executable(test_signals tests/test_signals.cpp)
    target_link_libraries(test_signals PRIVATE goblocks_core)
    goblocks_warnings(test_signals)
    add_test(NAME signals COMMAND test_signals)
    add_executable(test_clone tests/test_clone.cpp)
    target_link_libraries(test_clone PRIVATE goblocks_core)
    goblocks_warnings(test_clone)
    add_test(NAME clone COMMAND test_clone)
    add_executable(test_formats tests/test_formats.cpp)
    target_link_libraries(test_formats PRIVATE goblocks_formats goblocks_modeling)
    target_compile_definitions(test_formats PRIVATE GOBLOCKS_TEST_DATA="${CMAKE_SOURCE_DIR}/tests/data")
    goblocks_warnings(test_formats)
    add_test(NAME formats COMMAND test_formats)

    add_executable(test_history tests/test_history.cpp)
    target_link_libraries(test_history PRIVATE goblocks_history)
    goblocks_warnings(test_history)
    add_test(NAME history COMMAND test_history)
    add_executable(test_codec tests/test_codec.cpp)
    target_link_libraries(test_codec PRIVATE goblocks_codec)
    goblocks_warnings(test_codec)
    add_test(NAME codec COMMAND test_codec)
    add_executable(test_datastore tests/test_datastore.cpp)
    target_link_libraries(test_datastore PRIVATE goblocks_datastore)
    goblocks_warnings(test_datastore)
    add_test(NAME datastore COMMAND test_datastore)
    add_executable(test_replication tests/test_replication.cpp)
    target_link_libraries(test_replication PRIVATE goblocks_replication)
    goblocks_warnings(test_replication)
    add_test(NAME replication COMMAND test_replication)
    add_executable(test_input tests/test_input.cpp)
    target_link_libraries(test_input PRIVATE goblocks_input)
    goblocks_warnings(test_input)
    add_test(NAME input COMMAND test_input)
    add_executable(test_backpack tests/test_backpack.cpp)
    target_link_libraries(test_backpack PRIVATE goblocks_backpack goblocks_characters goblocks_physics)
    goblocks_warnings(test_backpack)
    add_test(NAME backpack COMMAND test_backpack)
    add_executable(test_input_actions tests/test_input_actions.cpp)
    target_link_libraries(test_input_actions PRIVATE goblocks_input)
    goblocks_warnings(test_input_actions)
    add_test(NAME input_actions COMMAND test_input_actions)
    add_executable(test_profile tests/test_profile.cpp)
    target_link_libraries(test_profile PRIVATE goblocks_profile)
    goblocks_warnings(test_profile)
    add_test(NAME profile COMMAND test_profile)
    add_executable(test_plugins tests/test_plugins.cpp)
    target_link_libraries(test_plugins PRIVATE goblocks_plugins)
    goblocks_warnings(test_plugins)
    add_test(NAME plugins COMMAND test_plugins)

    add_executable(test_physics tests/test_physics.cpp)
    target_link_libraries(test_physics PRIVATE goblocks_physics goblocks_modeling)
    goblocks_warnings(test_physics)
    add_test(NAME physics COMMAND test_physics)

    add_executable(test_animation tests/test_animation.cpp)
    target_link_libraries(test_animation PRIVATE goblocks_animation goblocks_formats)
    goblocks_warnings(test_animation)
    add_test(NAME animation COMMAND test_animation)

    add_executable(test_plugins_luau tests/test_plugins_luau.cpp)
    target_link_libraries(test_plugins_luau PRIVATE goblocks_plugins_luau)
    goblocks_warnings(test_plugins_luau)
    add_test(NAME plugins_luau COMMAND test_plugins_luau)

    # Compatibility suite: toolbar plugins in tests/plugins run end to end.
    add_executable(test_plugin_compat tests/test_plugin_compat.cpp)
    target_link_libraries(test_plugin_compat PRIVATE goblocks_plugins_luau)
    target_compile_definitions(test_plugin_compat PRIVATE
        GOBLOCKS_COMPAT_PLUGINS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/plugins")
    goblocks_warnings(test_plugin_compat)
    add_test(NAME plugin_compat COMMAND test_plugin_compat)

    # Contract tests: what one module promises the modules that use it,
    # through public headers only (tests/contracts/README.md).
    add_executable(test_contract_files tests/contracts/test_contract_files.cpp)
    target_link_libraries(test_contract_files PRIVATE goblocks_formats)
    goblocks_warnings(test_contract_files)
    add_test(NAME contract_files COMMAND test_contract_files)
    add_executable(test_contract_undo tests/contracts/test_contract_undo.cpp)
    target_link_libraries(test_contract_undo PRIVATE goblocks_history)
    goblocks_warnings(test_contract_undo)
    add_test(NAME contract_undo COMMAND test_contract_undo)
    add_executable(test_contract_shapes tests/contracts/test_contract_shapes.cpp)
    target_link_libraries(test_contract_shapes PRIVATE goblocks_modeling)
    goblocks_warnings(test_contract_shapes)
    add_test(NAME contract_shapes COMMAND test_contract_shapes)

    add_test(NAME self_test COMMAND goblocks --self-test)
    if(GOBLOCKS_BUILD_EDITOR)
        # Opens the real editor offscreen. Skips (77) where there is no GPU,
        # such as the Flatpak build sandbox; CI sets GOBLOCKS_REQUIRE_GPU and
        # installs lavapipe so it always runs there.
        add_test(NAME editor_headless COMMAND goblocks --editor-test)
        set_tests_properties(editor_headless PROPERTIES
            # Mesa's software Vulkan driver keeps a few allocations until
            # exit; LeakSanitizer reports them from an already-unloaded
            # module, so a suppression cannot name them. Same as the render
            # test; ASan's other checks stay on.
            ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen;ASAN_OPTIONS=detect_leaks=0"
            SKIP_RETURN_CODE 77
            TIMEOUT 120)
    endif()
    add_test(NAME icons COMMAND Python3::Interpreter -I ${CMAKE_SOURCE_DIR}/tools/fetch_icons.py --check)
endif()
