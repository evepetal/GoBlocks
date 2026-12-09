// The editor as the rest of the program sees it: two functions that
// app/main.cpp calls. This is the editor's whole public interface, so a
// change anywhere inside the editor (panels, tools, the Editor class in
// editor.hpp) rebuilds only the editor, never the program's entry point.
#pragma once

#include <filesystem>

namespace goblocks::editor {

// Opens the editor window, with `file` open in it if one is given, and runs
// until it is closed. Returns the process exit code.
int run_editor(const std::filesystem::path& file = {});

// Runs the headless editor test CI uses (`goblocks --editor-test`) and
// returns 0 when it passes.
int run_editor_self_test();

}  // namespace goblocks::editor
