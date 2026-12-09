# 0028: Settings dialog

- **Status:** Accepted
- **Module:** `editor` (with a small `editor/settings` library)
- **Pull request:** see the PR that adds this file

## What and why

An editor preferences window like Studio's: a page list on the left, a
search box on top, collapsible categories of rows on the right, "Reset all
settings" and "Close" at the bottom. Studio's settings sit in separate
pages (Studio, Selection, Script Editor, Diagnostics, Network, Physics,
Rendering). Behaviour reference: Creator Hub's Studio settings page and
screenshots of the window; layout and code here are our own.

## How it fits

- **Uses:** ImGui (dialog only). The store, `editor/settings`, uses
  nothing but the standard library.
- **Used by:** the viewport (camera, grid), the File menu and Alt+S open it.
- **Public interface:** none outside `editor`.

## How it works

- `Settings` holds a list of `SettingDef` (id, page, category, label, tip,
  kind Bool / Number / Info, default, limits). Values that differ from the
  default live in a map; `save` writes only those as `id=value` lines to
  `config_dir()/settings.ini` (never in tests).
- The editor reads values once per frame into the camera and grid, so the
  store is the one source of truth. The View gear popup in the viewport
  edits the same store.
- The dialog is a normal floating window, not a modal, so a change shows
  in the viewport while it is open. Searching lists matching rows from every
  page, as Studio does. A row that differs from the default is drawn
  brighter and has "Reset to default" on right click.
- Saved after a change once no mouse button is held (a slider drag is one
  write, not one per frame).

## Choices made

- Only settings that something reads are shown. Studio's pages are full of
  options for features that do not exist here; empty switches would lie.
- No account, cloud, collaboration or telemetry pages (project rule).
- Settings are not saved in the place file: they belong to the person.
- Colour and choice rows are not built yet; add the kind when the first
  setting needs it.

## How it is tested

`tests/test_settings.cpp` for the store; the headless editor test opens
the dialog, changes a setting and checks the camera and grid follow.

## Open questions

- Pages to add as their features land: Selection (colours, thickness;
  needs `editor/tools`), Script Editor (script editor thread), Physics,
  Rendering, Shortcuts (shortcuts thread).
- Studio's Shift multiplier needs a field on `EditorCamera` (engine/render).
