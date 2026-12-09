# 0032: BillboardGui, SurfaceGui and UIGradient

- **Status:** Done (both steps)
- **Module:** `engine/gui` (layout), `engine/render` (drawing), `editor` (wiring); step 2 also `engine/core`
- **Pull request:** the one that adds this note; each step gets its own

## What and why

Name tags over heads, health bars, signs on walls and screens on parts are
`BillboardGui`s and `SurfaceGui`s: interfaces placed in the 3D world
instead of on the screen. Gradients on buttons and bars are `UIGradient`s.
GoBlocks draws only `ScreenGui`s today (note 0025). Plan task:
"BillboardGui, SurfaceGui and UIGradient" (M6).

Behaviour follows the Creator Hub class pages for `BillboardGui`,
`SurfaceGui` and `UIGradient`; defaults come from the Studio probe
(`studio-probes/results/class-defaults.md`). Guesses are marked in the
code and listed below.

## How it fits

- **Uses:** nothing new. `engine/gui` keeps using only `engine/core`.
- **Used by:** `engine/render` and `editor`, as today.
- **Public interface (`gui_layout.hpp`):**
  - `WorldView`: the camera's position and pixels per stud at one stud
    away (viewport height / (2 tan(fov / 2))), which a billboard needs to
    know its size before it can be laid out.
  - `WorldGui`: one laid-out world interface: a `GuiDrawList` in its own
    canvas pixels, and where the canvas goes. A surface gives the world
    position of canvas pixel (0, 0) and the world step of one pixel along
    x and y. A billboard gives the world point it hangs from, its size in
    canvas pixels and its pixel offset (`SizeOffset`); it always faces the
    camera. Both carry `AlwaysOnTop` and a depth nudge (`ZOffset`).
  - `build_world_gui(roots, view, text, images)`: every enabled
    `BillboardGui` and `SurfaceGui` under the given roots (the
    `Workspace`, and `StarterGui` or the player's `PlayerGui`), with an
    `Adornee` or a part, attachment or model parent to sit on.
- **Renderer (`renderer.hpp`):** `FrameInput` gains a list of
  `WorldGui`s. The gui pipeline's screen uniform becomes a 4x4 matrix
  from GUI pixels to clip space, so the same shader, quads, clipping,
  corners, text and images draw both kinds; world interfaces are drawn
  after the 3D scene with depth testing (none for `AlwaysOnTop`), then
  the screen interface on top.

## How it works

Step 1, `BillboardGui` and `SurfaceGui` (`engine/gui/world_gui.cpp`):

- **Where it sits.** `Adornee` if set, else the parent: a `BasePart`
  (its `CFrame`), an `Attachment` (its world position) or a `Model` (its
  `PrimaryPart`, a guess). Anything else draws nothing.
- **SurfaceGui.** The canvas covers the `Face` of the part. `FixedSize`
  stretches `CanvasSize` over the face; `PixelsPerStud` makes the canvas
  face size times `PixelsPerStud`. Canvas x runs along the face's right
  and y down its up direction as seen from outside the face; for Top and
  Bottom the canvas top is towards the part's Front (guess, to check in
  Studio). `ZOffset` moves it off the surface by a small depth bias.
- **BillboardGui.** The anchor is the part's position plus `StudsOffset`
  (in camera axes), `StudsOffsetWorldSpace` (world axes) and the
  `ExtentsOffset` pair (as studs, a guess: they are meant to be in units
  of the part's extents). `Size` is studs for scale and pixels for
  offset, so its canvas is `scale * pixels_per_stud / distance + offset`
  pixels; `SizeOffset` moves it by a share of its own size. Hidden past
  `MaxDistance`. It is drawn flat on the screen, centred on the projected
  anchor, at the anchor's depth. `AlwaysOnTop` interfaces are drawn after
  all the others.
- Children are laid out with `build_gui`'s own rules (layouts, constraints,
  text, images) on the canvas, so everything from notes 0025 and 0014
  works inside.
- `Brightness` and `LightInfluence` are ignored for now: world interfaces
  are drawn unlit, at full brightness.

Step 2, `UIGradient`:

- `ColorSequence` and `NumberSequence` values were already in
  `engine/core` (added for particles), so only the `UIGradient` class was
  needed there.
- A gradient applies to its parent's background, image and text (and to a
  `UIStroke` when it is the stroke's child, over the stroke's box). Layout
  records each one in `GuiDrawList::gradients` and marks the quads it
  tints. The renderer puts the gradients in the quad buffer after the
  quads (all 20 keypoints a sequence can have, `Rotation`, `Offset`), and
  `gui.frag` reads them as a storage buffer: it works out the position
  along the gradient from the pixel's place in the object's box and
  multiplies colour and opacity. Uniforms were too small (4 KB).
- Guesses, flagged for probe 13: the border (`BorderSizePixel`) is not
  tinted; a rotated gradient is worked out in the box's own 0..1 space, so
  it stretches with the box; `Rotation` turns clockwise; `Offset` moves
  the gradient by a share of the box's size; colours blend in sRGB.

## Choices made

- One shader with a matrix, not drawing each world interface into its own
  texture first: no extra render targets, text stays sharp at any angle,
  and clipping keeps working because it is done in canvas pixels.
- Billboards drawn as screen-facing rectangles from the projected anchor
  rather than as world quads facing the camera: offset sizes are in
  pixels, which only the screen knows.
- No mouse input on world interfaces yet: that waits for button input
  on screen interfaces.

## How it is tested

`tests/test_gui.cpp` (placement on each face, sizing modes, billboard size
by distance, offsets, `MaxDistance`, adornee rules) and `tests/test_render`
(a SurfaceGui on a part and a billboard, with and without `AlwaysOnTop`,
drawn with lavapipe). Step 2 adds sequence round-trips to the core and
formats tests and gradient colours to the GUI tests.

## Open questions

- Which way up the canvas is on Top and Bottom faces.
- What `ExtentsOffset` multiplies.
- How `Brightness` and `LightInfluence` should look; unlit until then.
