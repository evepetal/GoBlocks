# Script editing without the UI: the text buffer, Luau colours, syntax
# errors and completions. Uses Luau's lexer and parser (Luau.Ast), already
# built for the compiler, and the class database from engine/core.

add_library(goblocks_codeedit STATIC
    text_buffer.cpp
    luau_assist.cpp
    luau_types.cpp)
target_link_libraries(goblocks_codeedit PUBLIC goblocks_core PRIVATE Luau.Ast Luau.Analysis)
goblocks_warnings(goblocks_codeedit)
# goblocks_warnings only turns warnings into errors (GOBLOCKS_WERROR); the
# warnings themselves are switched on here, as for the other engine modules.
if(MSVC)
    target_compile_options(goblocks_codeedit PRIVATE /W4)
else()
    target_compile_options(goblocks_codeedit PRIVATE -Wall -Wextra -Wpedantic)
endif()
