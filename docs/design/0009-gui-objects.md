# 0009: GUI objects drawn by GoBlocks

- **Status:** Accepted (all four steps done)
- **Module:** `engine/gui` (new), drawn through `engine/render`, shown by `editor`
- **Pull request:** the one that adds this note (step 1); later steps each get their own

## What and why

Places put their on-screen interface in `ScreenGui`s: `Frame`s,
`TextLabel`s, `ImageLabel`s, `ScrollingFrame`s and so on. GoBlocks already
has these classes in the database and copies `StarterGui` into the
player's `PlayerGui` in Play, but draws none of them. This note makes them
appear in the viewport: `StarterGui` while editing (as Studio shows it,
when `StarterGui.ShowDevelopmentGui` is on) and the local player's
`PlayerGui` in Play. Plan task: "GUI objects drawn by GoBlocks: frames,
text, images, scrolling" (M6).

Behaviour follows the Creator Hub pages "Position and size", "On-screen
containers", `GuiObject`, `ScreenGui`, `ScrollingFrame`, `TextLabel` and
`ImageLabel` (research/gaps/gui-system.md). Defaults marked UNCERTAIN there
keep the values already in `api/classes.gbapi`.

## How it fits

- **Uses:** `engine/core` (instances and values), stb_truetype with the
  built-in font (step 2) and stb_image (step 3), one header each.
- **Used by:** `engine/render` (draws the list) and `editor` (picks the
  root and the screen size each frame).
- **Public interface:** `engine/gui/gui_layout.hpp`:
  - `GuiQuad`: one filled rectangle in screen pixels, with an RGBA colour
    and the clip rectangle it must stay inside.
  - `GuiDrawList`: the quads in back-to-front order.
  - `build_gui(root, screen_size)`: lays out every enabled `ScreenGui`
    under `root` (a `StarterGui` or a `PlayerGui`) and returns the list.
  - `resolve(udim2, parent_size)` and the other small rules, so tests and
    later input code use the same maths.

## How it works

**Layout** (`gui_layout.cpp`), plain C++, runs once per frame on the main
thread, reads properties and writes nothing:

1. `ScreenGui`s with `Enabled` on are drawn in `DisplayOrder` order
   (lowest first), ties in tree order. Each covers the whole viewport.
2. A `GuiObject` with `Visible` on gets a rectangle inside its parent's
   content rectangle: size = `Size.Scale * parent + Size.Offset` per axis
   (`SizeConstraint` RelativeXX / RelativeYY measure both axes against one
   parent axis), position = `Position.Scale * parent + Position.Offset`,
   then moved back by `AnchorPoint * size`. An invisible object hides its
   descendants.
3. A `UIPadding` child shrinks the content rectangle its parent's
   children are laid out in (each side `Scale * parent size + Offset`).
4. `ClipsDescendants` clips descendants to the object's rectangle.
   A `ScrollingFrame` always clips, lays its children out in its canvas
   (`CanvasSize` resolved against the frame's own size, moved by
   `-CanvasPosition`), and draws a scroll bar along each scrollable axis
   when the canvas is bigger than the window (`ScrollBarThickness`,
   `ScrollBarImageColor3`, `ScrollBarImageTransparency`).
5. Draw order follows `ZIndexBehavior`. `Sibling` (the default): a parent
   before its children, siblings by `ZIndex`, ties in tree order.
   `Global`: every object of the `ScreenGui` by `ZIndex`, ties in tree
   order (parents come first in tree order).
6. Each object draws its background (`BackgroundColor3`, opacity
   `1 - BackgroundTransparency`) and its border (`BorderSizePixel` in
   `BorderColor3`; `BorderMode` Outline outside the rectangle, Middle
   centred on its edge, Inset inside it). Text and images come in steps 2
   and 3; until then labels and buttons draw their background and border.

Units are GUI pixels (device-independent). The editor passes the viewport
size in GUI pixels and the renderer scales by the display's pixel density.

**Drawing** (`engine/render`): one more pipeline (`gui.vert`, `gui.frag`)
draws the quads as instances, in list order, after the 3D scene in the
same pass, with no depth test and alpha blending. The fragment shader
discards pixels outside each quad's clip rectangle, so clipping needs no
scissor changes and the whole list is one draw.

**Editor** (`viewport.cpp`): the root is the local player's `PlayerGui`
while playing, otherwise `StarterGui` when `ShowDevelopmentGui` is on.

## Steps (one pull request each)

1. This note, `engine/gui` layout with backgrounds, borders, clipping,
   `UIPadding`, `ScrollingFrame` canvas and bars, the GUI pass in the
   renderer, and the editor hook.
2. Text (`text.hpp/.cpp`, done): stb_truetype and one built-in OFL font
   (Source Sans 3 Regular, which matches the look of Roblox's long-time
   default `SourceSans` and is not Roblox's own work), both fetched at
   configure time by `cmake/GuiDependencies.cmake` and checked by SHA-256; letters
   rasterised on demand into one 1024-pixel 8-bit atlas, at output pixels
   so they stay sharp on high-density screens. `TextSize`, `TextColor3`,
   `TextTransparency`, both alignments, `TextWrapped` (at spaces),
   `TextScaled` (largest whole size up to 100 that fits), `TextTruncate`
   (ellipsis), `LineHeight`, and the TextBox placeholder. `TextBounds` and
   `TextFits` are written back in step 4 with the other read-only sizes.
   Not yet: `Font`/`FontFace` (one font for all), `RichText` tags (shown
   as typed), `TextStrokeColor3`/`TextStrokeTransparency`,
   `MaxVisibleGraphemes`, right-to-left and complex scripts (no shaping).
3. Images (`images.hpp/.cpp`, done): stb_image loads the file an
   `Image` names, once, into an `ImageCache` the editor keeps; the
   renderer uploads each image once as its own texture and draws runs of
   quads per texture, in list order. Only files on this computer load (a
   path, or `file://`); `rbxassetid://` and web ids are online and
   `rbxasset://` names Roblox's own install, so those draw nothing
   (flagged for a later local content folder). Larger than 4096 pixels a
   side is refused. `ImageColor3`, `ImageTransparency`, `ScaleType`
   (Stretch, Fit, Crop, Tile, Slice with `SliceCenter` and `SliceScale`),
   `ImageRectOffset` / `ImageRectSize`. Tiles are separate quads (capped
   at 4096), so tiling needs no repeating sampler and works with
   `ImageRect*`. Not yet: `HoverImage` / `PressedImage` (need button
   input), `IsLoaded`, `ResampleMode`.
4. Done. `build_gui` also lists where each ScreenGui and GuiObject went;
   while playing, `write_absolute` copies that into `AbsolutePosition`,
   `AbsoluteSize`, `AbsoluteCanvasSize`, `AbsoluteWindowSize` (the
   window less its scroll bars), `TextBounds` and `TextFits`, each only
   when it changed. `scroll_at` gives the mouse wheel to the innermost
   ScrollingFrame under the pointer that can still scroll (40 GUI pixels
   a notch, a guess; sideways when it only scrolls on X), else to the
   camera. `UICorner` rounds fills and Stretch images (scale is a share
   of the shorter side) and hides the border; `UIStroke` is a band
   outside the box (Border, or Contextual on non-text) or, on text, the
   letters drawn in the stroke colour shifted in eight directions. The
   shader cuts corners and bands with a rounded-box distance and one
   pixel of soft edge. Not yet: rounded Fit/Crop/Tile/Slice images,
   `LineJoinMode` Bevel (drawn as Miter), `TextStrokeColor3`.

## Choices made

- **A new module, not part of `engine/render`.** Layout is plain maths on
  instances that input handling (buttons, scrolling) also needs without a
  GPU; the renderer only draws rectangles.
- **Layout every frame, not cached.** Interfaces have tens to hundreds of
  objects; a full pass is microseconds. Caching can come later if the
  profiler says so.
- **Read-only in step 1.** Writing `Absolute*` properties fires `Changed`
  every frame, which the undo history and Properties panel would see in
  edit mode; step 4 writes them only when they change, and only in Play.
- **Clip in the shader, not with scissor rectangles.** One draw call for
  the whole interface and no state changes, at the cost of a compare per
  pixel.
- **stb_truetype, not FreeType.** The plan named FreeType; one
  public-domain header does what interface text needs (outlines to
  coverage, metrics, kerning) with nothing to compile into the dependency
  bundle. FreeType (with HarfBuzz for shaping) is the upgrade if complex
  scripts or hinting are needed.
- **The font built into the program**, not a file beside it, the same way
  shaders are: nothing to find at run time, in the Flatpak or a build
  folder.
- **No `Rotation` yet.** Rotated objects are drawn unrotated until a later
  step; few interfaces use it.

## How it is tested

`tests/test_gui.cpp` (no GPU): UDim2 and AnchorPoint resolution against
the Creator Hub examples; SizeConstraint; UIPadding; invisible subtrees;
DisplayOrder and Enabled; Sibling and Global ZIndex order; clipping;
ScrollingFrame canvas offset and bars; border modes.
`tests/test_render.cpp` draws a ScreenGui over the 3D view and checks a
frame's colour and that a clipped child stops at its parent's edge.

## Open questions

- UNCERTAIN defaults from the research (ScreenGui.DisplayOrder,
  ScrollBarThickness, border defaults) keep the database's values until a
  Studio check confirms them.
- `IgnoreGuiInset`: GoBlocks has no top bar in the viewport, so there is
  no inset to ignore yet.
