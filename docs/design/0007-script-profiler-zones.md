# 0007: Script zones in the profiler (debug.profilebegin / profileend)

- **Status:** Done
- **Module:** `engine/script`, with a small change in `engine/profile`
- **Pull request:** the one that adds this note

## What and why

Scripts mark their own work in the profiler with
`debug.profilebegin(label)` and `debug.profileend()`, as in the
reference engine's MicroProfiler. Until now both were no-ops, so script
time showed up only as one block in the editor's Profiler panel.

## How it fits

- **Uses:** `engine/script` gains `uses engine/profile` (a small module
  with no dependencies of its own).
- **Used by:** nothing new. The editor already shows every zone.
- **Public interface:** `ScriptVM::profile_begin(label)` and
  `ScriptVM::profile_end()`. In `profiler.hpp`, `Profiler::kMaxNames`
  and `kOtherZones`.

## How it works

- `globals.cpp` binds the two functions to `ScriptVM::profile_begin` /
  `profile_end`, which call `Profiler::get().begin_zone` / `end_zone`.
- The VM counts the zones scripts have open. `profileend` with none open
  does nothing, so a stray call cannot close a zone the engine opened
  around the scripts (the editor's "Scripts" zone, say).
- When the outermost resume ends, `ScriptVM::end_resume` closes any
  zones scripts left open. That happens when a script yields or errors
  between begin and end. The zone then covers that resume only, and a
  later `profileend` from the resumed thread finds nothing to close.
- Labels longer than 256 bytes are cut. The profiler keeps at most 4,096
  distinct zone names and records any newer name as "(other zones)". A
  script making a new label every frame would otherwise grow memory
  forever. This was a review follow-up on the profiler PR (47).

## Choices made

- Per-thread zone stacks, so a zone could stay open across a yield and
  close on resume, were turned down. A zone that spans frames cannot be
  drawn on a one-frame timeline, and the reference engine's MicroProfiler
  is also per frame.

## How it is tested

- `test_script.cpp`, `test_profile_zones`: zones nest at the right depth,
  an extra `profileend` leaves the engine's zone open, a zone left open
  across `task.wait` ends with the resume, and the resumed `profileend`
  closes nothing. A missing label is an error.
- `test_profile.cpp`, `test_name_cap`.

## Open questions

- Unverified: the reference engine's label length limit, and what it
  does with a zone left open across a yield.
