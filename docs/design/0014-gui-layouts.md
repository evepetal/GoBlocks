# 0014: GUI layouts and size constraints

- **Status:** Accepted (step 1 in progress)
- **Module:** `engine/gui`
- **Pull request:** the one that adds this note (step 1); step 2 gets its own

## What and why

Interfaces rarely place every button by hand: they drop a `UIListLayout`
or `UIGridLayout` in a frame and let it stack the children, and keep
shapes right with `UISizeConstraint` and `UIAspectRatioConstraint`. GUI
objects (note 0009) draw frames where their own `Position` says, so lists,
inventories and menus built this way come out as a pile in the corner.
This note adds the layouts and constraints. Plan task: "Layouts, padding,
corners and strokes" (M6); padding, corners and strokes are already done.

Behaviour follows the Creator Hub class pages for `UIListLayout`,
`UIGridLayout`, `UISizeConstraint` and `UIAspectRatioConstraint`; defaults
come from the Studio probe (`studio-probes/results/class-defaults.md`).
Where the docs say nothing, the choice is marked "guess" in the code.

## How it fits

- **Uses:** nothing new: `engine/core` only.
- **Used by:** `engine/render` and `editor`, unchanged.
- **Public interface:** `gui_layout.hpp` gains `GuiLayoutResult` and
  `GuiDrawList::layouts` (each layout's `AbsoluteContentSize`, and a
  grid's `AbsoluteCellSize` and `AbsoluteCellCount`), written back by
  `write_absolute` like the other read-only sizes.
- **Class database:** `UIGridLayout`, `UIConstraint`, `UISizeConstraint`
  and `UIAspectRatioConstraint`, the enums `StartCorner`, `AspectType` and
  `DominantAxis`, and `inf` as a number in `.gbapi` defaults (for
  `MaxSize`).

## How it works

All in `gui_layout.cpp`. `place_children` now works in two passes:

1. **Size each child.** `place` as before, then the child's
   `UISizeConstraint` clamps the size to `MinSize..MaxSize`, then its
   `UIAspectRatioConstraint` makes width / height equal `AspectRatio`:
   `FitWithinMaxSize` shrinks one side to fit inside the size it had;
   `ScaleWithParentSize` keeps the `DominantAxis` side and derives the other
   (guess: the docs do not spell it out). The box is re-anchored on its
   `AnchorPoint` after the size changes.
2. **Arrange.** If the parent has a `UIListLayout` or `UIGridLayout` (the
   first one, a guess for when there are several), it sets the position of
   every visible `GuiObject` sibling and ignores their `Position` and
   `AnchorPoint`. Children are ordered by `Name` or `LayoutOrder`
   (`SortOrder`; ties keep tree order, `Custom` is tree order).
   - List: one after another along `FillDirection`, `Padding` apart
     (scale is a share of the content box along that axis). The run as a
     whole is aligned along the fill axis, each child on its own across it.
   - Grid: every child gets `CellSize`; cells fill along `FillDirection`
     as many as fit (at most `FillDirectionMaxCells` when above 0), then
     start a new line. The block of cells is aligned in the content box and
     `StartCorner` mirrors it.

Then each child is recorded, clipped and recursed into as before. Step 2
adds `AutomaticSize` and `AutomaticCanvasSize` (a box grows to its
children's extent and its text; this needs a bottom-up pass before step 1
above), `UITextSizeConstraint` and `UIScale`.

## Choices made

- Layouts in the same recursive pass rather than a separate layout tree:
  sizes only flow down until `AutomaticSize`, so one pass is enough.
- No `Wraps`, flex (`UIFlexItem`, `HorizontalFlex`), `UIPageLayout` or
  `UITableLayout` yet: each is its own follow-up.

## How it is tested

`tests/test_gui.cpp`: list stacking, padding and alignment both ways,
sort orders, grid cells, wrapping, `FillDirectionMaxCells` and
`StartCorner`, both constraints, and the write-back of the read-only sizes.

## Open questions

- `ScaleWithParentSize` exact rule, alignment of a grid's last partial
  line, and the tie order for equal `LayoutOrder`: all guesses until
  checked in Studio.
