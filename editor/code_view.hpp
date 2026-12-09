// The code editing area of a script tab: line numbers, Luau colours, red
// and yellow underlines under errors and warnings, and a completion list.
//
// All editing rules (what Enter, Tab or Ctrl+Backspace do) live in
// engine/codeedit's TextBuffer, and colours, errors and completions in its
// luau_assist.hpp. This file only draws them with Dear ImGui and turns keys
// and mouse into buffer calls.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "engine/codeedit/luau_assist.hpp"
#include "engine/codeedit/text_buffer.hpp"

namespace goblocks {
class Instance;
}

namespace goblocks::editor {

struct CodeView {
    codeedit::TextBuffer buffer;
    // True while this view takes the keyboard: from a click inside it until
    // a click elsewhere, Escape, or its window losing focus.
    bool focused = false;

    // Worked out again whenever buffer.version() moves.
    int analysed_version = -1;
    std::vector<codeedit::Token> tokens;
    std::vector<codeedit::Diagnostic> diagnostics;
    float widest_line = 0;  // pixels, for the horizontal scroll range

    // The completion list, while it is showing.
    codeedit::Completions completions;
    bool completing = false;
    int pick = 0;  // highlighted row

    bool dragging = false;           // selecting with the mouse
    bool scroll_to_cursor = false;   // after a key moved the cursor
};

// One open script in the editor (script_editor.cpp).
struct ScriptTab {
    std::weak_ptr<Instance> script;  // weak: deleting the script closes the tab
    CodeView view;
    std::string source;       // Source as this tab last wrote or read it
    bool open = true;
    bool just_opened = true;  // dock beside the 3D view and come to the front
};

// Draws `view` filling the rest of the current window. `script` is the
// script being edited (for completions that name its place's objects).
// Returns true when the text changed this frame.
bool draw_code_view(const char* id, CodeView& view, bool read_only, const Instance* script);

}  // namespace goblocks::editor
