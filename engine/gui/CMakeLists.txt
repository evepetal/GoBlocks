# On-screen interface: lays out ScreenGuis and their GuiObjects into
# rectangles for engine/render to draw. Plain C++ on top of engine/core;
# no third-party library.

add_library(goblocks_gui STATIC
    gui_layout.cpp)
target_link_libraries(goblocks_gui PUBLIC goblocks_core)
goblocks_warnings(goblocks_gui)
# goblocks_warnings only turns warnings into errors (GOBLOCKS_WERROR); the
# warnings themselves are switched on here, as for the other engine modules.
if(MSVC)
    target_compile_options(goblocks_gui PRIVATE /W4)
else()
    target_compile_options(goblocks_gui PRIVATE -Wall -Wextra -Wpedantic)
endif()
