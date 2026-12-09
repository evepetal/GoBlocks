# 0021: Script editor

- **Status:** Accepted (step 1 in this pull request; step 2 below)
- **Module:** `engine/codeedit` (new) and `editor/` (script tabs)
- **Pull request:** see the PR that adds this note

## What and why

Scripts can run in Play, but their Source could only be set from the
command bar or a file. This adds the script editor: double-click a Script,
LocalScript or ModuleScript in the Explorer and it opens in a tab beside
the 3D view, with line numbers, syntax colours, errors underlined as you
type, and suggestions. Behaviour reference: the Creator Hub's Script Editor
page (tabs next to the place view, errors underlined, suggestions while
typing). The look and colours are GoBlocks' own.

## How it fits

- **Uses:** `engine/core` (class database, the open place's objects) and
  Luau's `Luau.Ast` library (lexer and parser). `Luau.Ast` is already built
  and linked for the compiler, so there is no new dependency and nothing new
  for the third-party notices.
- **Used by:** `editor/` only.
- **Public interface:** `text_buffer.hpp` (`TextBuffer`, `Pos`) and
  `luau_assist.hpp` (`colour_luau`, `check_luau`, `complete_luau`).

## How it works

- `engine/codeedit/text_buffer.cpp` holds a script's lines, cursor and
  selection, and does every edit (typing, Enter with auto-indent, Tab and
  Shift+Tab over lines, word moves, undo). Undo keeps whole snapshots,
  capped at 200; a run of letters is one step.
- `engine/codeedit/luau_assist.cpp`:
  - colours come from Luau's own lexer, so long strings, block comments
    and interpolated strings colour exactly as Luau reads them;
  - errors come from Luau's own parser, plus a warning for a global that
    is neither in `api/globals.gbapi` nor assigned in the script (usually a
    typo), and for globals GoBlocks leaves out, with the reason;
  - completions: keywords, globals and the script's own names; library
    members (`math.`), `Enum.` names and items; class names inside
    `Instance.new("`, `GetService("` and `IsA("`; and after `.`,
    properties from the class database plus, where the code starts at
    `game`, `workspace` or `script`, the real children in the open place
    (`workspace.Baseplate.`). `:GetService("X")`, `:FindFirstChild("X")`
    and `:WaitForChild("X")` are followed too.
- `editor/code_view.cpp` draws a buffer with Dear ImGui and turns keys
  and mouse into buffer calls. It is a plain child window, not an ImGui
  text box, so it can draw coloured runs, underlines and the list.
  Colours, errors and the widest line are worked out again only when the
  text changes.
- `editor/script_editor.cpp` keeps one `ScriptTab` per open script (a weak
  pointer, so a deleted script closes its tab). Typing writes Source at
  once, so Save, Play and plugins always see the current text. While a tab
  has the keyboard, `Editor::frame` does not close undo steps, so a typing
  session is one place undo step ("Edit Script"); Ctrl+Z inside the tab
  undoes text. When Source changes from outside (place undo, a plugin), the
  tab reloads it. Tabs are read-only during Play.

## Choices made

- **Not luau-lsp, for now.** The plan named luau-lsp as the language
  server. It is a separate program spoken to over JSON-RPC, which means
  shipping and packaging a second binary, a JSON and process layer, and a
  second Luau version to keep in step with the runtime. Its features come
  from Luau's own `Luau.Analysis` library, which we can link directly
  instead (step 2). The maintainer chose this on 9 Dec 2026: step 2 uses the
  built-in Luau analysis, not luau-lsp.
- **Own text widget, not `ImGui::InputTextMultiline`.** ImGui's box cannot
  colour text, underline ranges or place a list at the cursor without
  reaching into its internals.
- **Re-analyse the whole text on each change.** Simple and fast enough for
  normal scripts; incremental lexing can come if profiling shows a need.

## Step 2: types, hover and methods (next pull request)

Link `Luau.Analysis` (MIT, part of the same Luau release) and feed it a
GoBlocks definitions file built from the class database at start-up. That
gives type errors, hover types, and completions for methods and events
(`part:` and `part.Touched`). The class database has no methods or events
yet, so this needs a member list first: either new lines in
`api/classes.gbapi` (engine/core, needs that module's owner), or a list
read from the script bindings. Until then `:` offers nothing.

## How it is tested

- `tests/test_codeedit.cpp`: typing, undo grouping, auto-indent, block
  indent, UTF-8 cursor moves; colours of each token kind; syntax errors
  and unknown-global warnings; completions for keywords, libraries, enums,
  class-name strings, properties and real children.
- `editor_headless` (`editor/self_test.cpp`): opens a script tab, edits it,
  checks the error and warning show, that the edit is one undo step that
  the tab follows, and that deleting the script closes its tab.

## Open questions

- Methods and events in completions, hover types and type errors (step 2).
- Mouse picking in the completion list (keyboard only for now).
- Ctrl+S and F5 do not work while a script tab has the keyboard, because
  the editor's shortcuts pause during text input; the shortcuts work owns
  this.
- Find, Go to Line and Format on the Script ribbon tab still say "later".
