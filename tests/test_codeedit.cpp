// engine/codeedit: typing into a TextBuffer, and the colours, errors and
// completions the script editor shows for Luau.
#include <algorithm>
#include <string>

#include "check.hpp"
#include "engine/codeedit/luau_assist.hpp"
#include "engine/codeedit/text_buffer.hpp"
#include "engine/core/instance.hpp"

using namespace goblocks;
using namespace goblocks::codeedit;

static bool has(const Completions& c, const std::string& text) {
    return std::any_of(c.items.begin(), c.items.end(), [&](const Completion& i) { return i.text == text; });
}

static Completions complete_at_end(const std::string& source, const Instance* script = nullptr) {
    TextBuffer b(source);
    b.select_all();
    b.right(false, false);  // to the very end
    return complete_luau(b.lines(), b.cursor(), script);
}

static void test_typing() {
    TextBuffer b;
    for (char c : std::string("local x")) b.insert(std::string(1, c));
    CHECK(b.text() == "local x");
    b.undo();  // the word "x" goes back as one step...
    CHECK(b.text() == "local ");
    b.undo();  // ...then the space, then "local"
    b.undo();
    CHECK(b.text() == "");
    b.redo();
    CHECK(b.text() == "local");

    // Enter keeps the indent and adds one after a line that opens a block.
    b.reset("\tif a then");
    b.end(false);
    b.newline();
    CHECK(b.text() == "\tif a then\n\t\t");
    CHECK(b.cursor() == (Pos{1, 2}));
    b.reset("\tprint(1)");
    b.end(false);
    b.newline();
    CHECK(b.text() == "\tprint(1)\n\t");

    // Backspace joins lines; Ctrl+Backspace takes a word.
    b.reset("ab\ncd");
    b.move_to(Pos{1, 0}, false);
    b.backspace(false);
    CHECK(b.text() == "abcd");
    b.reset("local value");
    b.end(false);
    b.backspace(true);
    CHECK(b.text() == "local ");

    // Typing over a selection replaces it, across lines too.
    b.reset("one\ntwo\nthree");
    b.move_to(Pos{0, 1}, false);
    b.move_to(Pos{2, 2}, true);
    CHECK(b.selected_text() == "ne\ntwo\nth");
    b.insert("X");
    CHECK(b.text() == "oXree");

    // Tab over several lines indents each; Shift+Tab takes it back.
    b.reset("a\nb\nc");
    b.select_all();
    b.indent(false);
    CHECK(b.text() == "\ta\n\tb\n\tc");
    b.indent(true);
    CHECK(b.text() == "a\nb\nc");

    // Left and Right step over a whole UTF-8 character.
    b.reset("\xC3\xA9x");  // é then x
    b.end(false);
    b.left(false, false);
    b.left(false, false);
    CHECK(b.cursor() == (Pos{0, 0}));
    b.right(false, false);
    CHECK(b.cursor() == (Pos{0, 2}));

    // Up and Down keep the column through a shorter line.
    b.reset("abcdef\nab\nabcdef");
    b.move_to(Pos{0, 5}, false);
    b.down(1, false);
    CHECK(b.cursor() == (Pos{1, 2}));
    b.down(1, false);
    CHECK(b.cursor() == (Pos{2, 5}));

    // Home goes to the indent first, then column 0.
    b.reset("    x");
    b.end(false);
    b.home(false);
    CHECK(b.cursor().col == 4);
    b.home(false);
    CHECK(b.cursor().col == 0);

    b.reset("foo.bar_baz + 1");
    b.select_word_at(Pos{0, 6});
    CHECK(b.selected_text() == "bar_baz");
}

static void test_colours() {
    auto tokens = colour_luau("local x = 10 -- note\nprint(\"hi\")\n--[[ a\nb ]]");
    auto kind_at = [&](Pos p) {
        for (const Token& t : tokens)
            if (!(p < t.begin) && p < t.end) return t.kind;
        return TokenKind::Text;
    };
    CHECK(kind_at(Pos{0, 0}) == TokenKind::Keyword);  // local
    CHECK(kind_at(Pos{0, 6}) == TokenKind::Text);     // x
    CHECK(kind_at(Pos{0, 10}) == TokenKind::Number);
    CHECK(kind_at(Pos{0, 14}) == TokenKind::Comment);
    CHECK(kind_at(Pos{1, 0}) == TokenKind::Builtin);  // print
    CHECK(kind_at(Pos{1, 7}) == TokenKind::String);
    CHECK(kind_at(Pos{3, 1}) == TokenKind::Comment);  // inside a block comment, second line
}

static void test_diagnostics() {
    CHECK(check_luau("local x = 1\nprint(x)").empty());

    auto d = check_luau("if x then\nprint(1)");  // missing end; x is unknown too
    bool syntax = false, unknown = false;
    for (auto& e : d) {
        if (e.error) syntax = true;
        if (!e.error && e.message.find("'x'") != std::string::npos) unknown = true;
    }
    CHECK(syntax);
    CHECK(unknown);

    // A global the script sets itself is fine; a left-out one says why.
    CHECK(check_luau("Count = 1\nprint(Count)").empty());
    d = check_luau("loadstring('x')()");
    CHECK(d.size() == 1 && !d[0].error && d[0].message.find("not available") != std::string::npos);
}

static void test_completions() {
    // Keywords, globals and names from the script.
    CHECK(has(complete_at_end("loc"), "local"));
    CHECK(has(complete_at_end("pri"), "print"));
    CHECK(has(complete_at_end("local counter = 1\ncou"), "counter"));
    CHECK(complete_at_end("").items.empty());
    CHECK(complete_at_end("-- pri").items.empty());

    // Libraries and enums.
    CHECK(has(complete_at_end("math.fl"), "floor"));
    CHECK(has(complete_at_end("Enum.Mat"), "Material"));
    CHECK(has(complete_at_end("x = Enum.Material."), "Plastic"));

    // Class names inside Instance.new("...") and GetService("...").
    Completions c = complete_at_end("Instance.new(\"Pa");
    CHECK(has(c, "Part"));
    CHECK(!has(c, "BasePart"));  // abstract
    CHECK(c.from == (Pos{0, 14}));
    CHECK(has(complete_at_end("game:GetService(\"Ligh"), "Lighting"));
    CHECK(complete_at_end("print(\"Pa").items.empty());

    // Properties of a class reached through the code, and children of real
    // objects in the open place.
    auto game = Instance::create("DataModel", Access::Engine);
    auto ws = Instance::create("Workspace", Access::Engine);
    ws->set_parent(game.get());
    auto part = Instance::create("Part");
    part->set("Name", std::string("Baseplate"));
    part->set_parent(ws.get());
    auto script = Instance::create("Script");
    script->set_parent(ws.get());

    c = complete_at_end("workspace.Base", script.get());
    CHECK(has(c, "Baseplate"));
    CHECK(has(complete_at_end("workspace.Baseplate.Anch", script.get()), "Anchored"));
    CHECK(has(complete_at_end("game:GetService(\"Workspace\").Baseplate.Si", script.get()), "Size"));
    CHECK(has(complete_at_end("game.Lighting.Brigh"), "Brightness"));
    CHECK(has(complete_at_end("script.Parent.", script.get()), "Baseplate"));
    CHECK(complete_at_end("foo().").items.empty());
}

static void test_edge_cases() {
    // Interpolated strings and long strings colour as strings throughout.
    auto tokens = colour_luau("local s = `a {1} b`\nlocal t = [[x\ny]]");
    int strings = 0;
    for (const Token& t : tokens) strings += t.kind == TokenKind::String;
    CHECK(strings >= 3);  // the `a {` and `} b` halves, and the long string

    // No suggestions inside a long string that spans lines.
    CHECK(complete_at_end("local t = [[\nPar").items.empty());
    // Services by class name with real objects missing still list properties.
    CHECK(has(complete_at_end("game:GetService(\"Lighting\").Clock"), "ClockTime"));
    // An unknown start gives nothing rather than a guess.
    CHECK(complete_at_end("someTable.").items.empty());
    // Nothing for a number like 1.5 (the dot is not a member access).
    CHECK(complete_at_end("local x = 1.").items.empty());

    // Undo after a reset has nothing to undo; redo after a new edit is gone.
    TextBuffer b("abc");
    CHECK(!b.undo());
    b.end(false);
    b.insert("d");
    b.undo();
    b.insert("e");
    CHECK(!b.redo());
    CHECK(b.text() == "abce");
}

int main() {
    test_typing();
    test_colours();
    test_diagnostics();
    test_completions();
    test_edge_cases();
    if (failures == 0) std::printf("codeedit: all checks passed\n");
    return failures;
}
