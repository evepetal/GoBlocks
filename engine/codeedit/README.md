# engine/codeedit: script editing without the UI

The text work behind the editor's script tabs: a text buffer with the
edits a code editor makes, and what the editor shows about Luau (colours,
errors, completions and types). No window and no Dear ImGui here, so the tests
can type into a buffer and ask for suggestions directly. The editor draws
all of it in `editor/code_view.cpp`.

| File | What it holds |
| --- | --- |
| `text_buffer.hpp/.cpp` | `TextBuffer`: lines, a cursor with a selection, typing, Enter with auto-indent, Tab and Shift+Tab over lines, word moves, undo and redo. Start here. |
| `luau_assist.hpp/.cpp` | `colour_luau` (Luau's lexer gives each token a colour), `check_luau` (Luau's parser gives syntax errors; unknown globals get a warning), `complete_luau` (suggestions for the word at the cursor). |
| `luau_types.hpp/.cpp` | `ScriptAnalysis`: Luau's type checker (`Luau.Analysis`) loaded with GoBlocks' definitions. Type errors and lint warnings, completions that know types, and the type under the mouse. |
| `assets/luau/members.d.luau` | Hand-written definitions: data types, globals, and class methods and events (the class database has only properties). Read by `luau_types.cpp`. |

## Rules

- Its interface is `text_buffer.hpp`, `luau_assist.hpp` and
  `luau_types.hpp` (the `public` line in `modules.txt`).
- Uses `engine/core` (the class database, and the open place's objects for
  completions), Luau's `Luau.Ast` library (lexer and parser) and
  `Luau.Analysis` (type checker). It never runs code.
- A method or event added to the engine needs a line in
  `assets/luau/members.d.luau`, or the editor will not suggest it.
  `editor_headless` fails if that file lists one that does not exist.
- Columns are byte offsets in a line, as in Luau's own positions, so a
  diagnostic, a token and the cursor all count the same way.
- Colours and syntax errors are worked out again from the whole text on
  each change; type checking waits for a pause in typing. That
  is fast enough for scripts of a few thousand lines; see the design note
  if it ever is not.
- Tests: `tests/test_codeedit.cpp`.
- Design: `docs/design/0021-script-editor.md`.
