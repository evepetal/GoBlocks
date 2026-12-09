# Tools: equipping, the Tool events and the hotbar's list of what a player
# carries. On top of engine/script (and through it engine/core and Luau).

add_library(goblocks_backpack STATIC
    equip.cpp
    hotbar.cpp
    tool_host.cpp)
target_link_libraries(goblocks_backpack PUBLIC goblocks_core goblocks_geometry goblocks_script)
if(MSVC)
    target_compile_options(goblocks_backpack PRIVATE /W4)
else()
    target_compile_options(goblocks_backpack PRIVATE -Wall -Wextra -Wpedantic)
endif()
goblocks_warnings(goblocks_backpack)
