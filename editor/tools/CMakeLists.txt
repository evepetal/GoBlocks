# The Move, Scale and Rotate tools' logic: handles, drags, snapping and
# undo recordings. Plain C++ with no window or GPU code, so it builds and
# is tested without the editor; the editor links it and draws its overlay
# with Dear ImGui (overlay_imgui.cpp, compiled into goblocks_editor).

add_library(goblocks_tools STATIC
    transform.cpp
    targets.cpp
    handles.cpp
    drag.cpp
    tool_controller.cpp)
target_link_libraries(goblocks_tools PUBLIC goblocks_render goblocks_history)
goblocks_warnings(goblocks_tools)
if(NOT MSVC)
    target_compile_options(goblocks_tools PRIVATE -Wall -Wextra -Wpedantic)
endif()
