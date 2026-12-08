cmake_minimum_required(VERSION 3.24)
project(GoBlocks VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(GNUInstallDirs)

option(GOBLOCKS_BUILD_TESTS "Build the test suite" ON)
set(GOBLOCKS_APP_ID "io.github.evepetal.GoBlocks" CACHE STRING "Desktop application id")

find_package(Python3 REQUIRED COMPONENTS Interpreter)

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
    DEPENDS ${API_SOURCES} ${CMAKE_SOURCE_DIR}/tools/gen_api.py
    COMMENT "Generating GoBlocks API tables")
add_custom_target(goblocks_api DEPENDS ${API_OUT}/reflection.gen.hpp)

add_library(goblocks_core STATIC
    engine/core/reflection.cpp
    engine/core/instance.cpp)
add_dependencies(goblocks_core goblocks_api)
target_include_directories(goblocks_core PUBLIC ${CMAKE_SOURCE_DIR} ${API_OUT})
if(MSVC)
    target_compile_options(goblocks_core PRIVATE /W4)
else()
    target_compile_options(goblocks_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(goblocks app/main.cpp)
target_link_libraries(goblocks PRIVATE goblocks_core)
target_compile_definitions(goblocks PRIVATE GOBLOCKS_VERSION="${PROJECT_VERSION}")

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

# Flatpak picks up licences from share/licenses/<app id>/.
install(FILES LICENSE THIRD_PARTY_NOTICES.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID})

if(GOBLOCKS_BUILD_TESTS)
    enable_testing()
    add_executable(test_properties tests/test_properties.cpp)
    target_link_libraries(test_properties PRIVATE goblocks_core)
    add_test(NAME properties COMMAND test_properties)
    add_test(NAME self_test COMMAND goblocks --self-test)
    add_test(NAME icons COMMAND Python3::Interpreter -I ${CMAKE_SOURCE_DIR}/tools/fetch_icons.py --check)
endif()
