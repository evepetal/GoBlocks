# 0003: Physics sleep, one wake path, and the Awake Parts overlay

- **Status:** Done
- **Module:** `engine/physics`, with a View menu item in `editor/`
- **Pull request:** the one that adds this note

## What and why

Assemblies at rest should stop simulating, and anything that changes
what they rest on should wake them again, as the Creator Hub's
[sleep system](https://create.roblox.com/docs/physics/sleep-system)
page describes. Before this change a part resting on another part that
was deleted kept floating in mid-air, because nothing woke it. The page
also describes an "Awake parts" view for debugging. Research notes:
the project research notes, section 5.

## How it fits

- **Uses:** nothing new. Jolt already sleeps bodies.
- **Used by:** `editor/` (play mode and the View menu).
- **Public interface:** two new members on `PhysicsWorld`:
  `wake(part)` and `awake_parts()`. `is_awake(part)` was already there.

## How it works

- Jolt puts bodies to sleep island by island. A body sleeps once every
  point on it has moved slower than `mPointVelocitySleepThreshold`
  (0.33 studs/s, the documented linear threshold) for Jolt's
  `mTimeBeforeSleep`. Jolt wakes sleeping bodies when an awake body
  touches them.
- Jolt does not wake bodies resting against one that is moved by hand,
  rebuilt or removed. `physics_world.cpp` therefore sends every reason to
  wake through two functions, `Impl::wake(body)` and
  `Impl::wake_around(box)`. They are called by velocity writes, CFrame
  writes (at the old place and the new one), body creation, and body
  removal (which also covers rebuilds, for example a CanCollide or
  Anchored change). A Gravity change wakes every unanchored body
  directly, with no neighbour search. Edit mode never wakes anything.
- `PhysicsWorld::wake(part)` is the public way in, for scripts and the
  editor.
- In the editor, View > Awake Parts outlines every part whose assembly
  is awake, in orange, while playing. The outlines are drawn into the
  transform tools' 2D overlay (`Editor::add_awake_parts` in `play.cpp`),
  with at most 2,000 per frame.

## Choices made

- I kept Jolt's sleep rather than writing our own velocity and
  acceleration tracker. Jolt measures speed at the body's extremities,
  which is close to the page's "measured on the bounding sphere". The
  separate rotational (0.42) and acceleration (0.24 studs/s²) thresholds
  are not reproduced.
- The "sleep-checking" state is not modelled separately. Jolt's islands
  wake a whole touching group together, which is how it shows up in
  practice.

## How it is tested

- `tests/test_physics.cpp`, `test_sleep_and_wake`: resting parts sleep,
  a velocity write and `wake()` wake them, and removing a support (or
  turning off its CanCollide) lets the parts on it fall. The support
  case fails without this change.
- `editor_headless` draws a frame with Awake Parts on and checks that a
  falling part counts as awake.

## Open questions

None for this change. Motors and servos will need the stricter
"actuated joint" thresholds when they are added. Whether the reference
engine's thresholds are fixed or change between versions is unverified.
