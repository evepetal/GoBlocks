# Player input: UserInputService, ContextActionService and InputObject for a
# script VM. On top of engine/script (and through it engine/core and Luau).

add_library(goblocks_input STATIC
    input_host.cpp
    context_actions.cpp
    input_actions.cpp)
target_link_libraries(goblocks_input PUBLIC goblocks_core goblocks_script)
if(MSVC)
    target_compile_options(goblocks_input PRIVATE /W4)
else()
    target_compile_options(goblocks_input PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_input)
