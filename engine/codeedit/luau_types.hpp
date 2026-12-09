// Type checking for the script editor: Luau's own analysis library
// (Luau.Analysis, the engine luau-lsp is built on) linked into GoBlocks and
// told what GoBlocks scripts can see.
//
// What scripts can see comes from two places:
//   * the class database (engine/core Reflection): every class with its
//     properties, every enum, and which classes are services;
//   * assets/luau/members.d.luau, written by hand: data types (Vector3,
//     CFrame...), global functions, and the methods and events of classes.
// build_definitions() joins them into one Luau definitions text, which is
// loaded once when a ScriptAnalysis is made (design note 0021, step 2).
//
// Scripts are checked in Luau's nonstrict mode unless they start with
// --!strict, as in the reference engine. In nonstrict mode, reading a name
// that is not a property of an instance (workspace.Baseplate) is not an
// error: it is usually a child, which only exists at run time.
//
// One thread only: a ScriptAnalysis is used from the editor's frame loop.
#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "luau_assist.hpp"

namespace goblocks::codeedit {

class ScriptAnalysis {
public:
    // `members` is the text of assets/luau/members.d.luau.
    explicit ScriptAnalysis(std::string_view members);
    ~ScriptAnalysis();
    ScriptAnalysis(const ScriptAnalysis&) = delete;
    ScriptAnalysis& operator=(const ScriptAnalysis&) = delete;

    // Problems found loading the definitions; empty when all is well. A
    // problem here means members.d.luau or the database has a mistake.
    const std::vector<std::string>& load_errors() const;

    // Syntax errors, type errors (errors) and lint findings such as unused
    // variables (warnings) for one script.
    std::vector<Diagnostic> check(std::string_view source);

    // What Luau suggests at `cursor`: members of the value before `.` or
    // `:` (methods only after `:`), locals, globals and keywords, each with
    // its type as the detail. `from` is where the word being typed starts.
    Completions complete(std::string_view source, Pos cursor);

    // The type of the name or expression at `p`, as Luau writes it
    // ("Part", "(number) -> ()"), or "" when there is none.
    std::string type_at(std::string_view source, Pos p);

    // The full definitions text: generated from the database, plus members.
    static std::string build_definitions(std::string_view members);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace goblocks::codeedit
