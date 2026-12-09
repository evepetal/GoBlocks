# engine/gui: the on-screen interface

Lays out a place's `ScreenGui`s and the `GuiObject`s in them (frames,
labels, buttons, scrolling frames) into a flat list of rectangles, in the
order they are drawn. `engine/render` draws the list over the 3D view; the
editor picks which interface to show (`StarterGui` while editing, the
player's `PlayerGui` in Play).

| File | What it holds |
| --- | --- |
| `gui_layout.hpp` | `GuiQuad`, `GuiDrawList`, `build_gui`, and the small rules (`resolve`, `place`, `intersect`). Start here. |
| `gui_layout.cpp` | The layout pass: placing each object, clipping, `UIPadding`, `ScrollingFrame` canvases and bars, `ZIndex` order, backgrounds and borders. |

How it works, the steps still to come (text, images, writing `Absolute*`
properties back, scrolling with the mouse) and why it is built this way:
`docs/design/0009-gui-objects.md`. In short:

- A `GuiObject` is placed in its parent's content box:
  `Size.Scale * parent + Size.Offset`, `Position` likewise, then moved back
  by `AnchorPoint * size`. `UIPadding` shrinks the content box.
- `ZIndexBehavior` Sibling draws a parent, then its children by `ZIndex`;
  Global orders the whole `ScreenGui` by `ZIndex`. Ties keep tree order.
- Clipping is a rectangle carried on each quad; the renderer discards
  pixels outside it.

## Rules

- Uses `engine/core` only (`modules.txt`). No third-party library yet, so
  no notices of its own; step 2 (text) adds FreeType and a font, and their
  notices go in `THIRD_PARTY_NOTICES.md` in that change.
- Reads instances, never writes them, and keeps nothing between frames.
- Public header: `gui_layout.hpp`.
- Tests: `tests/test_gui.cpp`.

## Not done yet

- Text, images, `Rotation`, `UICorner`, `UIStroke`, layouts
  (`UIListLayout` and friends), `AutomaticSize`, input and the read-only
  `Absolute*` properties.
