# Luau: the scripting VM and compiler (MIT licence), pinned to an exact
# release. The engine's scripting module (engine/script) needs it, so it is
# fetched even when the editor window is not built.
# A prebuilt bundle, when one matches, already provides these targets
# (cmake/PrebuiltDeps.cmake), so there is nothing to fetch or build.
if(GOBLOCKS_DEPS_BUNDLE)
    return()
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET ON)
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(luau
    GIT_REPOSITORY https://github.com/luau-lang/luau.git
    GIT_TAG 5d0e79e61d11ac01888802afabf2476d4e18a0f4  # release 0.749
    SYSTEM)
FetchContent_MakeAvailable(luau)

# Luau.Bytecode reads a flag defined in Luau.Ast (DebugLuauUserDefinedClasses,
# Ast/src/Parser.cpp) but Luau's CMake does not say so. With static
# libraries the link then works or fails depending on the order other
# targets happen to list them in, so state the dependency here.
target_link_libraries(Luau.Bytecode INTERFACE Luau.Ast)

# Luau 0.749's Bytecode library reads FFlag::DebugLuauUserDefinedClasses,
# which is defined in Luau.Ast, but does not link Ast. Normally nothing pulls
# BytecodeBuilder in, but a static link can still extract it (in a Debug
# build it carries copies of std::string members other libraries need), and
# then the flag is missing. Declaring the dependency fixes the link order.
target_link_libraries(Luau.Bytecode PUBLIC Luau.Ast)

install(FILES ${luau_SOURCE_DIR}/LICENSE.txt RENAME luau.LICENSE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID}/third-party)
