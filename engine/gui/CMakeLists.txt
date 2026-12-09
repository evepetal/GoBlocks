# On-screen interface: lays out ScreenGuis and their GuiObjects into
# rectangles and glyphs for engine/render to draw. On top of engine/core,
# with stb_truetype (header only) and the built-in font from
# cmake/GuiDependencies.cmake.

add_library(goblocks_gui STATIC
    gui_layout.cpp
    world_gui.cpp
    text.cpp
    images.cpp
    ${GOBLOCKS_FONT_CPP})
target_link_libraries(goblocks_gui PUBLIC goblocks_core)
target_include_directories(goblocks_gui SYSTEM PRIVATE ${GOBLOCKS_TEXT_DIR}/stb)
goblocks_warnings(goblocks_gui)
# goblocks_warnings only turns warnings into errors (GOBLOCKS_WERROR); the
# warnings themselves are switched on here, as for the other engine modules.
if(MSVC)
    target_compile_options(goblocks_gui PRIVATE /W4)
else()
    target_compile_options(goblocks_gui PRIVATE -Wall -Wextra -Wpedantic)
endif()
