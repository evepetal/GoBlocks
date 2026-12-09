# The editor's preferences store: setting definitions, limits and the text
# file they are saved in. Plain C++ with no window or ImGui code, so it
# builds and is tested without the editor; the editor links it and draws
# the dialog (editor/settings_dialog.cpp).

add_library(goblocks_settings STATIC settings.cpp)
target_include_directories(goblocks_settings PUBLIC ${CMAKE_SOURCE_DIR})
goblocks_warnings(goblocks_settings)
if(NOT MSVC)
    target_compile_options(goblocks_settings PRIVATE -Wall -Wextra -Wpedantic)
endif()
