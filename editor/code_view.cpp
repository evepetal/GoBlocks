// Draws a CodeView and feeds it keys and mouse. See code_view.hpp.
#include "code_view.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

#include "style.hpp"

namespace goblocks::editor {

using codeedit::Pos;
using codeedit::TokenKind;

namespace {

constexpr int kTabWidth = 4;        // spaces a tab shows as
constexpr int kCompletionRows = 10;  // rows the completion list shows at once

// Code colours (original to GoBlocks, tuned to the slate panels).
ImU32 colour_of(TokenKind k) {
    switch (k) {
    case TokenKind::Keyword: return ImGui::GetColorU32(rgb(86, 200, 190));
    case TokenKind::Builtin: return ImGui::GetColorU32(rgb(130, 170, 255));
    case TokenKind::Number: return ImGui::GetColorU32(rgb(240, 180, 110));
    case TokenKind::String: return ImGui::GetColorU32(rgb(170, 220, 130));
    case TokenKind::Comment: return ImGui::GetColorU32(rgb(110, 125, 140));
    case TokenKind::Operator: return ImGui::GetColorU32(rgb(200, 205, 215));
    case TokenKind::Error: return ImGui::GetColorU32(kError);
    case TokenKind::Text: break;
    }
    return ImGui::GetColorU32(kText);
}

const char* kind_label(codeedit::Completion::Kind k) {
    using K = codeedit::Completion::Kind;
    switch (k) {
    case K::Keyword: return "keyword";
    case K::Global: return "global";
    case K::Library: return "library";
    case K::Variable: return "name";
    case K::Property: return "property";
    case K::Child: return "child";
    case K::Enum: return "enum";
    case K::Class: return "class";
    }
    return "";
}

bool utf8_continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

// Horizontal position of byte `col` in `s`, measured from the line start,
// with tabs stopping every kTabWidth spaces.
float x_at(const std::string& s, int col) {
    const float tab = ImGui::CalcTextSize(" ").x * kTabWidth;
    float x = 0;
    int run = 0;  // start of the current run without tabs
    for (int i = 0; i < col; ++i) {
        if (s[i] != '\t') continue;
        x += ImGui::CalcTextSize(s.data() + run, s.data() + i).x;
        x = (std::floor(x / tab + 0.001f) + 1) * tab;
        run = i + 1;
    }
    return x + ImGui::CalcTextSize(s.data() + run, s.data() + col).x;
}

// The byte column nearest to horizontal position `x` in `s`.
int col_at(const std::string& s, float x) {
    float left = 0;
    for (int i = 0; i < int(s.size());) {
        int next = i + 1;
        while (next < int(s.size()) && utf8_continuation(s[next])) ++next;
        const float right = x_at(s, next);
        if (x < (left + right) / 2) return i;
        left = right;
        i = next;
    }
    return int(s.size());
}

// Draws s[from, to) starting at the line's origin, skipping tabs (their
// space is already in x_at).
void draw_run(ImDrawList* dl, ImVec2 origin, const std::string& s, int from, int to, ImU32 colour) {
    while (from < to) {
        int end = from;
        while (end < to && s[end] != '\t') ++end;
        if (end > from)
            dl->AddText(ImVec2(origin.x + x_at(s, from), origin.y), colour, s.data() + from, s.data() + end);
        from = end + 1;
    }
}

void squiggle(ImDrawList* dl, float x0, float x1, float y, ImU32 colour) {
    std::vector<ImVec2> points;
    for (float x = x0; x <= x1 + 0.1f; x += 2.0f) points.push_back(ImVec2(x, y + ((points.size() % 2) ? -1.5f : 1.0f)));
    if (points.size() >= 2) dl->AddPolyline(points.data(), int(points.size()), colour, 1.0f);
}

void analyse(CodeView& v) {
    const std::string text = v.buffer.text();
    v.tokens = codeedit::colour_luau(text);
    if (!v.types) v.diagnostics = codeedit::check_luau(text);
    v.changed_at = ImGui::GetTime();
    v.hover_asked = false;
    v.widest_line = 0;
    for (const std::string& line : v.buffer.lines()) v.widest_line = std::max(v.widest_line, x_at(line, int(line.size())));
    v.analysed_version = v.buffer.version();
}

// Runs the type checker once typing has paused (or at once, the first time).
void type_check(CodeView& v) {
    constexpr double kPause = 0.3;  // seconds
    if (!v.types || v.typed_version == v.buffer.version()) return;
    if (v.typed_version >= 0 && ImGui::GetTime() - v.changed_at < kPause) return;
    v.diagnostics = v.types->check(v.buffer.text());
    v.typed_version = v.buffer.version();
}

void update_completions(CodeView& v, const Instance* script) {
    v.completions = codeedit::complete_luau(v.buffer.lines(), v.buffer.cursor(), script);
    if (v.types) {
        // Luau's suggestions know types (methods of a Part, fields of a
        // Vector3); luau_assist's add the place's real children. Same word
        // from both: keep Luau's, which shows the type.
        codeedit::Completions typed = v.types->complete(v.buffer.text(), v.buffer.cursor());
        for (codeedit::Completion& c : v.completions.items)
            if (std::none_of(typed.items.begin(), typed.items.end(), [&](const codeedit::Completion& t) { return t.text == c.text; }))
                typed.items.push_back(std::move(c));
        typed.from = v.completions.from;  // the same word; luau_assist also knows where strings start
        std::stable_sort(typed.items.begin(), typed.items.end(),
                         [](const codeedit::Completion& a, const codeedit::Completion& b) { return a.text < b.text; });
        v.completions = std::move(typed);
    }
    v.completing = !v.completions.items.empty();
    v.pick = 0;
}

// Keyboard input for a focused view. Returns true when the text changed.
bool handle_keys(CodeView& v, bool read_only, const Instance* script, int page_lines) {
    ImGuiIO& io = ImGui::GetIO();
    codeedit::TextBuffer& b = v.buffer;
    const bool ctrl = io.ConfigMacOSXBehaviors ? io.KeySuper : io.KeyCtrl;
    const bool shift = io.KeyShift;
    const int before = b.version();
    const Pos cursor_before = b.cursor();
    auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, true); };

    // The completion list takes Up, Down, Enter, Tab and Escape first.
    if (v.completing) {
        const int n = int(v.completions.items.size());
        if (pressed(ImGuiKey_DownArrow)) {
            v.pick = (v.pick + 1) % n;
            return false;
        }
        if (pressed(ImGuiKey_UpArrow)) {
            v.pick = (v.pick + n - 1) % n;
            return false;
        }
        if (pressed(ImGuiKey_Escape)) {
            v.completing = false;
            return false;
        }
        if (!read_only && (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter) || pressed(ImGuiKey_Tab))) {
            const Pos end = b.cursor();
            b.move_to(v.completions.from, false);
            b.move_to(end, true);
            b.insert(v.completions.items[v.pick].text);
            v.completing = false;
            v.scroll_to_cursor = true;
            return true;
        }
    }

    if (pressed(ImGuiKey_LeftArrow)) b.left(ctrl, shift);
    if (pressed(ImGuiKey_RightArrow)) b.right(ctrl, shift);
    if (pressed(ImGuiKey_UpArrow)) b.up(1, shift);
    if (pressed(ImGuiKey_DownArrow)) b.down(1, shift);
    if (pressed(ImGuiKey_PageUp)) b.up(page_lines, shift);
    if (pressed(ImGuiKey_PageDown)) b.down(page_lines, shift);
    if (pressed(ImGuiKey_Home)) ctrl ? b.move_to(Pos{}, shift) : b.home(shift);
    if (pressed(ImGuiKey_End)) ctrl ? b.move_to(Pos{int(b.lines().size()) - 1, 1 << 30}, shift) : b.end(shift);
    if (ctrl && pressed(ImGuiKey_A)) b.select_all();
    if (ctrl && (pressed(ImGuiKey_C) || pressed(ImGuiKey_X)) && b.has_selection())
        ImGui::SetClipboardText(b.selected_text().c_str());
    if (pressed(ImGuiKey_Escape)) v.focused = false;

    bool typed_word = false;  // a letter, digit, '.', ':' or quote: worth suggesting
    if (!read_only) {
        if (ctrl && pressed(ImGuiKey_X) && b.has_selection()) b.backspace(false);
        if (ctrl && pressed(ImGuiKey_V))
            if (const char* clip = ImGui::GetClipboardText()) b.insert(clip);
        if (ctrl && !shift && pressed(ImGuiKey_Z)) b.undo();
        if (ctrl && (pressed(ImGuiKey_Y) || (shift && pressed(ImGuiKey_Z)))) b.redo();
        if (pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter)) b.newline();
        if (pressed(ImGuiKey_Backspace)) b.backspace(ctrl);
        if (pressed(ImGuiKey_Delete)) b.del(ctrl);
        if (pressed(ImGuiKey_Tab)) b.indent(shift);
        if (!ctrl || io.KeyAlt) {  // AltGr arrives as Ctrl+Alt on Windows keyboards
            for (ImWchar c : io.InputQueueCharacters) {
                if (c < 32 || c == 127) continue;  // Enter and Tab arrive as keys above
                char utf8[5];
                const int n = ImTextCharToUtf8(utf8, c);
                b.insert(std::string(utf8, n));
                typed_word = c == '_' || c == '.' || c == ':' || c == '"' || c == '\'' || c >= 128 ||
                             (c < 128 && std::isalnum(int(c)));
            }
        }
        io.InputQueueCharacters.resize(0);
    }

    const bool changed = b.version() != before;
    if (changed || !(b.cursor() == cursor_before)) v.scroll_to_cursor = true;
    // Suggestions follow the word being typed; any other key closes them.
    if (typed_word || (v.completing && changed)) update_completions(v, script);
    else if (!(b.cursor() == cursor_before) || changed) v.completing = false;
    return changed;
}

}  // namespace

bool draw_code_view(const char* id, CodeView& v, bool read_only, const Instance* script) {
    codeedit::TextBuffer& b = v.buffer;
    if (v.analysed_version != b.version()) analyse(v);
    type_check(v);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, rgb(26, 28, 33));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_None,
                      ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNavInputs);
    ImGui::PopStyleColor();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::vector<std::string>& lines = b.lines();
    const float line_h = ImGui::GetTextLineHeight() + 2;
    const float space_w = ImGui::CalcTextSize(" ").x;
    const float gutter = space_w * (std::to_string(lines.size()).size() + 3);
    const ImVec2 view_size = ImGui::GetContentRegionAvail();
    const ImVec2 win_pos = ImGui::GetWindowPos();
    const ImVec2 start = ImGui::GetCursorScreenPos();          // content origin, already scrolled
    const ImVec2 origin(start.x + gutter, start.y);           // where column 0 of line 0 is drawn
    const ImVec2 view_min(win_pos.x, win_pos.y);
    const ImVec2 view_max(win_pos.x + ImGui::GetWindowWidth(), win_pos.y + ImGui::GetWindowHeight());

    // The scroll range: every line plus a little room past the end.
    ImGui::Dummy(ImVec2(gutter + v.widest_line + space_w * 4, line_h * (lines.size() + 2)));

    // One invisible button over the visible area takes the mouse, so a drag
    // selects text instead of moving the window.
    ImGui::SetCursorScreenPos(ImVec2(view_min.x + gutter, view_min.y));
    ImGui::InvisibleButton("##text", ImVec2(std::max(1.0f, view_size.x - gutter), std::max(1.0f, view_size.y)));
    const bool hovered = ImGui::IsItemHovered();
    auto pos_at_mouse = [&]() {
        const ImVec2 m = ImGui::GetMousePos();
        const int line = std::clamp(int((m.y - origin.y) / line_h), 0, int(lines.size()) - 1);
        return Pos{line, col_at(lines[line], m.x - origin.x)};
    };
    if (ImGui::IsItemActivated()) {
        v.focused = true;
        v.completing = false;
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            b.select_word_at(pos_at_mouse());
        } else {
            b.move_to(pos_at_mouse(), ImGui::GetIO().KeyShift);
            v.dragging = true;
        }
    }
    if (v.dragging && ImGui::IsItemActive()) b.move_to(pos_at_mouse(), true);
    if (!ImGui::IsItemActive()) v.dragging = false;
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    // A click anywhere else, or another window taking focus, lets go.
    if ((ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !hovered) ||
        !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
        v.focused = false;
    if (!v.focused) v.completing = false;

    bool changed = false;
    if (v.focused) {
        changed = handle_keys(v, read_only, script, std::max(1, int(view_size.y / line_h) - 1));
        if (changed) analyse(v);
    }

    // ---- Drawing ----
    const int first = std::max(0, int((view_min.y - origin.y) / line_h));
    const int last = std::min(int(lines.size()) - 1, int((view_max.y - origin.y) / line_h) + 1);
    const Pos cursor = b.cursor();
    const Pos sel_a = b.selection_start(), sel_b = b.selection_end();
    const ImU32 text_colour = colour_of(TokenKind::Text);

    // Current line and selection.
    if (v.focused && !b.has_selection())
        dl->AddRectFilled(ImVec2(view_min.x, origin.y + cursor.line * line_h),
                          ImVec2(view_max.x, origin.y + (cursor.line + 1) * line_h), ImGui::GetColorU32(rgb(40, 44, 52)));
    for (int l = std::max(first, sel_a.line); b.has_selection() && l <= std::min(last, sel_b.line); ++l) {
        const float x0 = l == sel_a.line ? x_at(lines[l], sel_a.col) : 0;
        const float x1 = l == sel_b.line ? x_at(lines[l], sel_b.col) : x_at(lines[l], int(lines[l].size())) + space_w;
        dl->AddRectFilled(ImVec2(origin.x + x0, origin.y + l * line_h), ImVec2(origin.x + x1, origin.y + (l + 1) * line_h),
                          ImGui::GetColorU32(rgb(38, 166, 154, 0.35f)));
    }

    // Text, coloured run by run. Tokens are in order and do not overlap, so
    // the first one that could touch line `first` is found by its end.
    auto tok = std::lower_bound(v.tokens.begin(), v.tokens.end(), first,
                                [](const codeedit::Token& t, int line) { return t.end.line < line; });
    for (int l = first; l <= last; ++l) {
        const std::string& s = lines[l];
        const ImVec2 line_origin(origin.x, origin.y + l * line_h + 1);
        int col = 0;
        while (tok != v.tokens.end() && tok->begin.line <= l) {
            const int from = tok->begin.line < l ? 0 : tok->begin.col;
            const int to = tok->end.line > l ? int(s.size()) : std::min(tok->end.col, int(s.size()));
            draw_run(dl, line_origin, s, col, from, text_colour);
            draw_run(dl, line_origin, s, from, to, colour_of(tok->kind));
            col = to;
            if (tok->end.line > l) break;  // continues on the next line
            ++tok;
        }
        draw_run(dl, line_origin, s, col, int(s.size()), text_colour);
    }

    // Errors and warnings: a wavy underline, with the message on hover.
    const Pos mouse = hovered ? pos_at_mouse() : Pos{-1, -1};
    bool on_message = false;
    for (const codeedit::Diagnostic& d : v.diagnostics) {
        if (d.begin.line < first || d.begin.line > last || d.begin.line >= int(lines.size())) continue;
        const std::string& s = lines[d.begin.line];
        const int c0 = std::min(d.begin.col, int(s.size()));
        int c1 = d.end.line == d.begin.line ? std::min(d.end.col, int(s.size())) : int(s.size());
        float x0 = x_at(s, c0), x1 = x_at(s, c1);
        if (x1 - x0 < space_w) x1 = x0 + space_w;  // an error at the end of a line still shows
        const float y = origin.y + (d.begin.line + 1) * line_h - 2;
        squiggle(dl, origin.x + x0, origin.x + x1, y, ImGui::GetColorU32(d.error ? kError : kWarn));
        if (mouse.line == d.begin.line && mouse.col >= c0 && mouse.col <= std::max(c1, c0 + 1)) {
            ImGui::SetTooltip("%s", d.message.c_str());
            on_message = true;
        }
    }

    // Resting the mouse on a name shows its type, unless an error is shown there.
    if (v.types && hovered && !on_message && mouse.line >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        constexpr double kRest = 0.5;  // seconds
        if (!(mouse == v.hover_at)) {
            v.hover_at = mouse;
            v.hover_since = ImGui::GetTime();
            v.hover_asked = false;
        } else if (!v.hover_asked && ImGui::GetTime() - v.hover_since > kRest) {
            v.hover_type = v.types->type_at(b.text(), mouse);
            v.hover_asked = true;
        }
        if (v.hover_asked && !v.hover_type.empty()) ImGui::SetTooltip("%s", v.hover_type.c_str());
    }

    // The cursor, blinking, and where a system input method should appear.
    const ImVec2 caret(origin.x + x_at(lines[cursor.line], cursor.col), origin.y + cursor.line * line_h);
    if (v.focused) {
        if (std::fmod(ImGui::GetTime(), 1.0) < 0.6 || ImGui::GetIO().InputQueueCharacters.Size)
            dl->AddLine(caret, ImVec2(caret.x, caret.y + line_h), ImGui::GetColorU32(kText), 1.5f);
        ImGuiPlatformImeData& ime = ImGui::GetCurrentContext()->PlatformImeData;
        ime.WantVisible = ime.WantTextInput = true;  // also stops the editor's shortcuts while typing
        ime.InputPos = caret;
        ime.InputLineHeight = line_h;
        ime.ViewportId = ImGui::GetWindowViewport()->ID;
    }

    // Line numbers, drawn last over a fixed strip so scrolled text hides under it.
    dl->AddRectFilled(view_min, ImVec2(view_min.x + gutter - space_w, view_max.y), ImGui::GetColorU32(rgb(30, 32, 38)));
    for (int l = first; l <= last; ++l) {
        const std::string n = std::to_string(l + 1);
        const float w = ImGui::CalcTextSize(n.c_str()).x;
        dl->AddText(ImVec2(view_min.x + gutter - space_w * 2 - w, origin.y + l * line_h + 1),
                    ImGui::GetColorU32(l == cursor.line ? kText : kTextDim), n.c_str());
    }

    // Keep the cursor in view after the keyboard moved it.
    if (v.scroll_to_cursor) {
        v.scroll_to_cursor = false;
        const float cy = cursor.line * line_h, cx = caret.x - origin.x;
        const float sy = ImGui::GetScrollY(), sx = ImGui::GetScrollX();
        if (cy < sy) ImGui::SetScrollY(cy);
        else if (cy + line_h > sy + view_size.y) ImGui::SetScrollY(cy + line_h - view_size.y);
        const float text_w = view_size.x - gutter;
        if (cx < sx) ImGui::SetScrollX(std::max(0.0f, cx - space_w * 4));
        else if (cx > sx + text_w - space_w) ImGui::SetScrollX(cx - text_w + space_w * 4);
    }

    // The completion list, under the cursor. Keyboard only: Up and Down
    // pick, Enter or Tab accepts, Escape closes.
    if (v.completing) {
        ImGui::SetNextWindowPos(ImVec2(caret.x, caret.y + line_h));
        ImGui::SetNextWindowBgAlpha(0.97f);
        ImGui::Begin("##code_completions", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking |
                         ImGuiWindowFlags_NoInputs);
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        const int n = int(v.completions.items.size());
        const int top = std::clamp(v.pick - kCompletionRows / 2, 0, std::max(0, n - kCompletionRows));
        if (ImGui::BeginTable("##items", 2)) {
            for (int i = top; i < std::min(n, top + kCompletionRows); ++i) {
                const codeedit::Completion& c = v.completions.items[i];
                ImGui::TableNextRow();
                if (i == v.pick) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(rgb(38, 166, 154, 0.45f)));
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(c.text.c_str());
                ImGui::TableNextColumn();
                ImGui::TextColored(kTextDim, "%s", c.detail.empty() ? kind_label(c.kind) : c.detail.c_str());
            }
            ImGui::EndTable();
        }
        if (n > kCompletionRows) ImGui::TextColored(kTextDim, "%d of %d", v.pick + 1, n);
        ImGui::End();
    }

    ImGui::EndChild();
    return changed;
}

}  // namespace goblocks::editor
