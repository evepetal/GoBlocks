# 0002: Rebuild a union's geometry only when it is first needed

- **Status:** Done
- **Module:** `engine/modeling`, with a small change in `engine/formats`
- **Pull request:** the one that adds this note

## What and why

Files store a union as its source parts, not its geometry
(`docs/file-format.md`, "Solid modelling operations"). Opening a file
used to run every union's boolean straight away, so a place with 1,000
unions took about 7 seconds to open in a debug build, even when most of
them were off screen or in ServerStorage. Now a union read from a file
only keeps the recipe, and runs the boolean the first time something
asks for its shape: the renderer when it comes into view, Separate,
or a union made from it.

## How it fits

- **Uses:** nothing new (`engine/core`, `engine/geometry`).
- **Used by:** `engine/formats` (unchanged calls), `engine/render`
  (unchanged calls).
- **Public interface:** in `engine/modeling/operation_data.hpp`, the
  `solid` field of `OperationData` becomes a `solid()` method. New:
  `is_built()` and `build_error()`. `rebuild_operation_data` keeps its
  signature and now returns at once.

## How it works

1. **A recipe instead of a solid.** `OperationData` (`operation_data.hpp`)
   holds either a finished solid (Union, Intersect and Negate in the
   editor make one anyway) or a function that builds it. `solid()` runs
   that function once, guarded by `std::call_once` so two threads asking
   at the same moment are safe, and keeps the result. The data is shared
   by every copy of the union (clone shares it), so copies build once.
2. **What the recipe does.** It is the old body of
   `rebuild_operation_data` (`solid_modeling.cpp`), moved into a lambda
   that owns the source parts: combine the sources, move the result into
   the union's own frame, or, if the boolean fails, a box of the original
   size. The failure reason is kept as `build_error()`.
3. **Damaged files still warn at open.** Before deferring, the cheap
   checks run straight away: the right number of sources, each one a
   part that solid modelling understands, with finite size and position,
   and nested unions that have data. These are the problems a damaged
   file has, and they still give the open-time warning and the stand-in
   box exactly as before. Only a boolean that fails on good parts (an
   intersection of parts that do not touch, a result over the triangle
   limit) is found later, and then the union shows as a box and its
   `build_error()` says why.
4. **Nested unions.** A union made from unions asks each inner one for
   its `solid()` when it builds, so the inner ones are built then too,
   once each.

## Choices made

- Cache the mesh in the file instead: turned down for now. It makes the
  files bigger, needs a format version bump, and a cached mesh can drift
  from its sources. Lazy building fixes opening without touching the
  format; caching can still be added later if drawing a whole large place
  at once is slow.
- Build on a background thread: not yet. `call_once` keeps that open,
  but nothing needs it until the profiler shows a hitch on first view.
- Keep `rebuild_operation_data` eager and make formats lazy instead: the
  laziness belongs with the data, so every reader (formats today, a
  future cache or undo) gets it for free.

## How it is tested

- `test_solid_modeling`: data from `rebuild_operation_data` is not built
  until `solid()` is asked for; a nested union builds its inner one; an
  intersection of parts that do not touch gives a box and a build error.
- `test_formats`: after opening, no union is built; the damaged-file
  warnings are unchanged; save and reopen still round-trip without
  building anything.

## Open questions

- Where a later boolean failure is shown to the user. For now it is only
  in `build_error()`; the Output panel can show it once that panel lands.
