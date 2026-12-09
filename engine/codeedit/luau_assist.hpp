// What the script editor knows about the Luau it shows: which colour each
// piece of text gets, which lines have errors, and what to suggest while
// typing.
//
// Colours come from Luau's own lexer and errors from Luau's own parser
// (Luau.Ast, already linked for the compiler), so the editor agrees exactly
// with what will run. Completions come from the class database
// (engine/core Reflection) and, where the code names real objects
// (workspace.Baseplate.), from the open place itself.
//
// Everything here is plain functions on text: no state, no UI.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "text_buffer.hpp"

namespace goblocks {
class Instance;
}

namespace goblocks::codeedit {

// ---- Colours ----

enum class TokenKind { Text, Keyword, Builtin, Number, String, Comment, Operator, Error };

// One coloured run of the source. A long string or block comment can span
// lines, so it has a start and an end position.
struct Token {
    Pos begin, end;
    TokenKind kind;
};

// Every non-plain token in the source, in order. Gaps between tokens are
// TokenKind::Text (names, whitespace).
std::vector<Token> colour_luau(std::string_view source);

// ---- Errors ----

struct Diagnostic {
    Pos begin, end;
    std::string message;
    bool error = true;  // false: a warning
};

// Syntax errors from the parser, then warnings for globals that are
// neither known to GoBlocks nor assigned anywhere in this script (usually
// a typo), and for globals GoBlocks leaves out on purpose.
std::vector<Diagnostic> check_luau(std::string_view source);

// ---- Completions ----

struct Completion {
    enum class Kind { Keyword, Global, Library, Variable, Property, Child, Enum, Class };
    std::string text;    // what is inserted
    Kind kind;
    std::string detail;  // shown beside it: a property's type, a child's class
};

struct Completions {
    Pos from;  // start of the word being typed; accepting replaces from..cursor
    std::vector<Completion> items;
};

// Suggestions for the word at `cursor`. `script` is the script being
// edited, if it is in a place: it resolves `script`, `game` and
// `workspace` to real objects so their children can be suggested.
// Returns no items inside comments and in strings other than the class
// name of Instance.new("...") and GetService("...").
Completions complete_luau(const std::vector<std::string>& lines, Pos cursor, const Instance* script);

}  // namespace goblocks::codeedit
