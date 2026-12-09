// The text of one script while it is open in the script editor: lines, a
// cursor with a selection, the edits a code editor makes, and undo.
//
// No UI here. The editor's code view (editor/code_view.cpp) turns keys and
// mouse clicks into these calls and draws lines(). Keeping the editing
// rules here means tests can type into a buffer without a window.
//
// Columns count bytes, not characters, as Luau's lexer and parser do, so a
// diagnostic's column and the cursor's column mean the same thing. Moving
// left and right steps over whole UTF-8 characters.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace goblocks::codeedit {

struct Pos {
    int line = 0;
    int col = 0;  // byte offset in the line
    bool operator==(const Pos&) const = default;
    bool operator<(const Pos& o) const { return line != o.line ? line < o.line : col < o.col; }
};

class TextBuffer {
public:
    explicit TextBuffer(std::string_view text = {});

    // Replaces everything and forgets undo (opening a script, or its
    // Source changed from outside the editor).
    void reset(std::string_view text);
    std::string text() const;  // lines joined with "\n"
    const std::vector<std::string>& lines() const { return lines_; }
    // Goes up by one on every change to the text, so callers can redo
    // derived work (colours, errors) only when it moved.
    int version() const { return version_; }

    Pos cursor() const { return cursor_; }
    Pos anchor() const { return anchor_; }  // the other end of the selection
    bool has_selection() const { return cursor_ != anchor_; }
    Pos selection_start() const { return cursor_ < anchor_ ? cursor_ : anchor_; }
    Pos selection_end() const { return cursor_ < anchor_ ? anchor_ : cursor_; }
    std::string selected_text() const;

    // Cursor movement. `select` keeps the anchor where it is (Shift held).
    void move_to(Pos p, bool select);  // clamped into the text
    void left(bool word, bool select);
    void right(bool word, bool select);
    void up(int lines, bool select);
    void down(int lines, bool select);
    // Home goes to the first non-blank character, or to column 0 when it is
    // already there, as most code editors do.
    void home(bool select);
    void end(bool select);
    void select_all();
    void select_word_at(Pos p);

    // Edits. Each replaces the selection, if any.
    void insert(std::string_view s);
    // Enter: keeps the line's indent, and indents one more level after a
    // line that opens a block (then, do, function, repeat, else, {, ( ...).
    void newline();
    void backspace(bool word);
    void del(bool word);
    // Tab with a selection over several lines indents them all; Shift+Tab
    // removes one level. Without a selection Tab inserts a tab.
    void indent(bool outdent);

    bool undo();
    bool redo();

private:
    Pos clamp(Pos p) const;
    Pos step_left(Pos p, bool word) const;
    Pos step_right(Pos p, bool word) const;
    void erase(Pos from, Pos to);
    Pos insert_at(Pos at, std::string_view s);
    // Saves the state before an edit. Typing letters one after another
    // shares one undo entry, so undo takes back a word, not a letter.
    enum class EditKind { Typing, Other };
    void remember(EditKind kind);
    void changed();

    std::vector<std::string> lines_{std::string()};
    Pos cursor_, anchor_;
    int version_ = 0;
    int preferred_col_ = -1;  // keeps the column across Up/Down through short lines

    struct Snapshot {
        std::vector<std::string> lines;
        Pos cursor, anchor;
    };
    // shortcut: whole-text snapshots, capped at kUndoLimit; switch to
    // storing edits if scripts get large enough for this to use real memory.
    static constexpr size_t kUndoLimit = 200;
    std::vector<Snapshot> undo_, redo_;
    EditKind last_kind_ = EditKind::Other;
};

}  // namespace goblocks::codeedit
