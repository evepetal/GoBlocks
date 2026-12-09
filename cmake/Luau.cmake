# Luau: the scripting VM and compiler (MIT licence), pinned to an exact
# release. The engine's scripting module (engine/script) needs it, so it is
# fetched even when the editor window is not built.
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
