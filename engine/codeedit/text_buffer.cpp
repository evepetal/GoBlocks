#include "text_buffer.hpp"

#include <algorithm>
#include <cctype>

namespace goblocks::codeedit {

namespace {

bool is_word(unsigned char c) { return c == '_' || c >= 0x80 || std::isalnum(c); }
bool is_continuation(unsigned char c) { return (c & 0xC0) == 0x80; }  // a UTF-8 byte after the first

std::vector<std::string> split_lines(std::string_view text) {
    std::vector<std::string> out(1);
    for (char c : text) {
        if (c == '\n') out.emplace_back();
        else if (c != '\r') out.back() += c;  // Windows line endings become plain "\n"
    }
    return out;
}

std::string leading_space(const std::string& line) {
    size_t n = 0;
    while (n < line.size() && (line[n] == ' ' || line[n] == '\t')) ++n;
    return line.substr(0, n);
}

bool ends_with_word(std::string_view s, std::string_view word) {
    if (s.size() < word.size() || s.substr(s.size() - word.size()) != word) return false;
    return s.size() == word.size() || !is_word(static_cast<unsigned char>(s[s.size() - word.size() - 1]));
}

// True when a new line typed after `before` should be indented one more
// level: the line opens a block that `end`, `until`, `}` or `)` closes.
bool opens_block(std::string_view before) {
    while (!before.empty() && (before.back() == ' ' || before.back() == '\t')) before.remove_suffix(1);
    if (before.empty()) return false;
    if (before.back() == '{' || before.back() == '(') return true;
    for (std::string_view w : {"then", "do", "else", "repeat"})
        if (ends_with_word(before, w)) return true;
    // function f(a, b)  /  local g = function()
    return before.back() == ')' && before.find("function") != std::string_view::npos;
}

}  // namespace

TextBuffer::TextBuffer(std::string_view text) { reset(text); }

void TextBuffer::reset(std::string_view text) {
    lines_ = split_lines(text);
    cursor_ = anchor_ = Pos{};
    undo_.clear();
    redo_.clear();
    last_kind_ = EditKind::Other;
    changed();
}

std::string TextBuffer::text() const {
    std::string out;
    for (size_t i = 0; i < lines_.size(); ++i) {
        if (i) out += '\n';
        out += lines_[i];
    }
    return out;
}

std::string TextBuffer::selected_text() const {
    Pos a = selection_start(), b = selection_end();
    if (a.line == b.line) return lines_[a.line].substr(a.col, b.col - a.col);
    std::string out = lines_[a.line].substr(a.col);
    for (int l = a.line + 1; l < b.line; ++l) out += "\n" + lines_[l];
    return out + "\n" + lines_[b.line].substr(0, b.col);
}

Pos TextBuffer::clamp(Pos p) const {
    p.line = std::clamp(p.line, 0, int(lines_.size()) - 1);
    const std::string& s = lines_[p.line];
    p.col = std::clamp(p.col, 0, int(s.size()));
    while (p.col > 0 && p.col < int(s.size()) && is_continuation(s[p.col])) --p.col;  // never inside a character
    return p;
}

void TextBuffer::move_to(Pos p, bool select) {
    cursor_ = clamp(p);
    if (!select) anchor_ = cursor_;
    preferred_col_ = -1;
    last_kind_ = EditKind::Other;
}

Pos TextBuffer::step_left(Pos p, bool word) const {
    const std::string& s = lines_[p.line];
    if (p.col == 0) return p.line > 0 ? Pos{p.line - 1, int(lines_[p.line - 1].size())} : p;
    if (!word) {
        do --p.col;
        while (p.col > 0 && is_continuation(s[p.col]));
        return p;
    }
    while (p.col > 0 && std::isspace(static_cast<unsigned char>(s[p.col - 1]))) --p.col;
    if (p.col > 0 && is_word(s[p.col - 1]))
        while (p.col > 0 && is_word(s[p.col - 1])) --p.col;
    else if (p.col > 0)
        --p.col;  // one punctuation character
    return p;
}

Pos TextBuffer::step_right(Pos p, bool word) const {
    const std::string& s = lines_[p.line];
    const int n = int(s.size());
    if (p.col == n) return p.line + 1 < int(lines_.size()) ? Pos{p.line + 1, 0} : p;
    if (!word) {
        do ++p.col;
        while (p.col < n && is_continuation(s[p.col]));
        return p;
    }
    if (is_word(s[p.col]))
        while (p.col < n && is_word(s[p.col])) ++p.col;
    else if (!std::isspace(static_cast<unsigned char>(s[p.col])))
        ++p.col;
    while (p.col < n && std::isspace(static_cast<unsigned char>(s[p.col]))) ++p.col;
    return p;
}

void TextBuffer::left(bool word, bool select) {
    // Without Shift, Left on a selection just drops it at its start.
    if (has_selection() && !select && !word) return move_to(selection_start(), false);
    move_to(step_left(cursor_, word), select);
}

void TextBuffer::right(bool word, bool select) {
    if (has_selection() && !select && !word) return move_to(selection_end(), false);
    move_to(step_right(cursor_, word), select);
}

void TextBuffer::up(int count, bool select) {
    const int col = preferred_col_ >= 0 ? preferred_col_ : cursor_.col;
    move_to(cursor_.line - count < 0 ? Pos{0, 0} : Pos{cursor_.line - count, col}, select);
    preferred_col_ = col;
}

void TextBuffer::down(int count, bool select) {
    const int last = int(lines_.size()) - 1;
    const int col = preferred_col_ >= 0 ? preferred_col_ : cursor_.col;
    move_to(cursor_.line + count > last ? Pos{last, int(lines_[last].size())} : Pos{cursor_.line + count, col}, select);
    preferred_col_ = col;
}

void TextBuffer::home(bool select) {
    const int indent = int(leading_space(lines_[cursor_.line]).size());
    move_to(Pos{cursor_.line, cursor_.col == indent ? 0 : indent}, select);
}

void TextBuffer::end(bool select) { move_to(Pos{cursor_.line, int(lines_[cursor_.line].size())}, select); }

void TextBuffer::select_all() {
    anchor_ = Pos{};
    cursor_ = Pos{int(lines_.size()) - 1, int(lines_.back().size())};
    last_kind_ = EditKind::Other;
}

void TextBuffer::select_word_at(Pos p) {
    p = clamp(p);
    const std::string& s = lines_[p.line];
    int a = p.col, b = p.col;
    while (a > 0 && is_word(s[a - 1])) --a;
    while (b < int(s.size()) && is_word(s[b])) ++b;
    if (a == b && b < int(s.size())) ++b;  // not on a word: select the one character
    anchor_ = Pos{p.line, a};
    cursor_ = Pos{p.line, b};
    last_kind_ = EditKind::Other;
}

void TextBuffer::erase(Pos a, Pos b) {
    if (a.line == b.line) {
        lines_[a.line].erase(a.col, b.col - a.col);
    } else {
        lines_[a.line] = lines_[a.line].substr(0, a.col) + lines_[b.line].substr(b.col);
        lines_.erase(lines_.begin() + a.line + 1, lines_.begin() + b.line + 1);
    }
}

Pos TextBuffer::insert_at(Pos at, std::string_view s) {
    std::vector<std::string> parts = split_lines(s);
    std::string tail = lines_[at.line].substr(at.col);
    lines_[at.line].resize(at.col);
    lines_[at.line] += parts[0];
    for (size_t i = 1; i < parts.size(); ++i) lines_.insert(lines_.begin() + at.line + int(i), parts[i]);
    Pos end{at.line + int(parts.size()) - 1, int(lines_[at.line + parts.size() - 1].size())};
    lines_[end.line] += tail;
    return end;
}

void TextBuffer::remember(EditKind kind) {
    if (!(kind == EditKind::Typing && last_kind_ == EditKind::Typing)) {
        undo_.push_back({lines_, cursor_, anchor_});
        if (undo_.size() > kUndoLimit) undo_.erase(undo_.begin());
    }
    redo_.clear();
    last_kind_ = kind;
}

void TextBuffer::changed() {
    ++version_;
    preferred_col_ = -1;
}

void TextBuffer::insert(std::string_view s) {
    // A run of letters is one undo step; a space or symbol starts the next.
    const bool typing = s.size() == 1 && is_word(s[0]) && !has_selection();
    remember(typing ? EditKind::Typing : EditKind::Other);
    Pos at = selection_start();
    erase(at, selection_end());
    cursor_ = anchor_ = insert_at(at, s);
    changed();
}

void TextBuffer::newline() {
    const std::string& line = lines_[selection_start().line];
    std::string indent = leading_space(line);
    if (opens_block(std::string_view(line).substr(0, selection_start().col))) indent += '\t';
    insert("\n" + indent);
}

void TextBuffer::backspace(bool word) {
    if (!has_selection()) {
        if (cursor_ == Pos{}) return;
        anchor_ = cursor_;
        cursor_ = step_left(cursor_, word);
    }
    remember(EditKind::Other);
    Pos a = selection_start();
    erase(a, selection_end());
    cursor_ = anchor_ = a;
    changed();
}

void TextBuffer::del(bool word) {
    if (!has_selection()) {
        Pos next = step_right(cursor_, word);
        if (next == cursor_) return;
        anchor_ = next;
    }
    remember(EditKind::Other);
    Pos a = selection_start();
    erase(a, selection_end());
    cursor_ = anchor_ = a;
    changed();
}

void TextBuffer::indent(bool outdent) {
    Pos a = selection_start(), b = selection_end();
    if (!outdent && a.line == b.line) return insert("\t");
    int last = b.line;
    if (b.col == 0 && b.line > a.line) --last;  // a selection ending at column 0 leaves that line alone
    remember(EditKind::Other);
    for (int l = a.line; l <= last; ++l) {
        std::string& s = lines_[l];
        int delta;
        if (!outdent) {
            s.insert(0, "\t");
            delta = 1;
        } else {
            int n = 0;
            if (!s.empty() && s[0] == '\t') n = 1;
            else
                while (n < 4 && n < int(s.size()) && s[n] == ' ') ++n;
            s.erase(0, n);
            delta = -n;
        }
        for (Pos* p : {&cursor_, &anchor_})
            if (p->line == l) p->col = std::max(0, p->col + delta);
    }
    changed();
}

bool TextBuffer::undo() {
    if (undo_.empty()) return false;
    redo_.push_back({lines_, cursor_, anchor_});
    Snapshot s = std::move(undo_.back());
    undo_.pop_back();
    lines_ = std::move(s.lines);
    cursor_ = s.cursor;
    anchor_ = s.anchor;
    last_kind_ = EditKind::Other;
    changed();
    return true;
}

bool TextBuffer::redo() {
    if (redo_.empty()) return false;
    undo_.push_back({lines_, cursor_, anchor_});
    Snapshot s = std::move(redo_.back());
    redo_.pop_back();
    lines_ = std::move(s.lines);
    cursor_ = s.cursor;
    anchor_ = s.anchor;
    last_kind_ = EditKind::Other;
    changed();
    return true;
}

}  // namespace goblocks::codeedit
