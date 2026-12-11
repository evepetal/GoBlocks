# engine/gui: the on-screen interface

Lays out a place's `ScreenGui`s and the `GuiObject`s in them (frames,
labels, buttons, scrolling frames) into a flat list of rectangles, in the
order they are drawn. `engine/render` draws the list over the 3D view; the
editor picks which interface to show (`StarterGui` while editing, the
player's `PlayerGui` in Play).

| File | What it holds |
| --- | --- |
| `gui_layout.hpp` | `GuiQuad`, `GuiDrawList`, `build_gui`, and the small rules (`resolve`, `place`, `intersect`). Start here. |
| `gui_layout.cpp` | The layout pass: placing each object, size constraints, list and grid layouts, clipping, `UIPadding`, `ScrollingFrame` canvases and bars, `ZIndex` order, backgrounds and borders, and handing each label's text to the text engine. |
| `text.hpp/.cpp` | `TextEngine`: measuring, wrapping, scaling, truncating and placing text, and the `GlyphAtlas` its letters are rasterised into (stb_truetype). `decode_utf8`. |
| `world_gui.cpp` | `build_world_gui`: `BillboardGui`s and `SurfaceGui`s, each laid out on its own canvas (`build_layer`), and where the canvas goes in the world (design note 0032). |
| `images.hpp/.cpp` | `ImageCache`: loads the file an `Image` names, once (stb_image); `local_path` says which ids are local files. |
| `gui_font_data.cpp` (build folder) | The built-in font as a byte array, made by `cmake/GuiDependencies.cmake`. |

How it works and why it is built this way:
`docs/design/0025-gui-objects.md`, and for layouts and constraints
`docs/design/0014-gui-layouts.md`. In short:

- A `GuiObject` is placed in its parent's content box:
  `Size.Scale * parent + Size.Offset`, `Position` likewise, then moved back
  by `AnchorPoint * size`. `UIPadding` shrinks the content box.
- `UISizeConstraint` clamps that size and `UIAspectRatioConstraint` fixes
  its shape, keeping the anchor point in place. A `UIListLayout` or
  `UIGridLayout` in the parent then sets every sibling's position (and a
  grid its size), ignoring `Position` and `AnchorPoint`. `AutomaticSize`
  grows a box to its children and text before the constraints;
  `AutomaticCanvasSize` grows a canvas the same way. `UIScale` makes
  everything inside an object (and the object) bigger: layout runs in
  each object's own pixels and a scale is carried down to map them.
- `ZIndexBehavior` Sibling draws a parent, then its children by `ZIndex`;
  Global orders the whole `ScreenGui` by `ZIndex`. Ties keep tree order.
- Clipping is a rectangle carried on each quad; the renderer discards
  pixels outside it. `UICorner` and `UIStroke` set a corner radius and a
  band width on a quad, which the shader cuts with a rounded-box distance.
- A `UIGradient` is listed in `GuiDrawList::gradients` with the box it
  spans, and the quads it tints carry its number; the shader works out
  the colour and opacity at each pixel (design note 0032).
- While playing, the editor calls `write_absolute` (Absolute*,
  `TextBounds`, `TextFits`, layout content sizes, only when changed) and gives the mouse wheel
  to `scroll_at` before the camera.

## Rules

- Uses `engine/core`, stb_truetype and stb_image (`modules.txt`), plus
  the Source Sans 3 font. All are fetched by `cmake/GuiDependencies.cmake`, pinned by hash, and
  listed with their licences in `THIRD_PARTY_NOTICES.md`.
- Layout reads instances and never writes them; only `write_absolute`
  and `scroll_at` write, and the editor calls them only in Play, so undo
  never sees them. The only state kept between
  frames is the text engine's glyph atlas, which its owner (the editor)
  keeps.
- Public header: `gui_layout.hpp`.
- Tests: `tests/test_gui.cpp`.

## Not done yet

- Online and `rbxasset://` images, `Font`/`FontFace`, `RichText`,
  `TextStrokeColor3`, `Rotation`, `Wraps` and flex layouts, `UIPageLayout`,
  `UITableLayout`, button and text input, rounded corners on Fit, Crop,
  Tile and Slice images.
