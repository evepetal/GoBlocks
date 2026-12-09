# 0018: Touched, TouchEnded and collision groups

- **Status:** Done
- **Module:** `engine/physics`, with small parts in `engine/core`, `engine/script` and `editor`
- **Pull request:** (this one)

## What and why

Scripts need `BasePart.Touched` and `BasePart.TouchEnded` for kill bricks,
pickups and doors, and places need collision groups so that chosen sets
of parts pass through each other. This follows the Creator Hub pages on
BasePart and on collisions (summarised in
`research/gaps/constraints-and-joints.md`, since the cloud proxy blocks
the site).

## How it fits

- **Uses:** nothing new. Physics and scripting still do not know about
  each other; the editor's Play joins them, as it already does for
  RunService.
- **Public interface:**
  - `engine/core/collision_groups.hpp` (new, public): `CollisionGroups`,
    the group table read from and written to the hidden
    `Workspace.CollisionGroups` string. Both physics and scripts use it.
  - `PhysicsWorld::touched()` and `touch_ended()`: `Signal<Instance*,
    Instance*>`, fired once for each side as (part, other part).
  - `engine/script/touch_events.hpp` (new, public):
    `set_touch_events(vm, touched, ended)` makes `part.Touched` and
    `part.TouchEnded` connect to those two signals.

## How it works

**Group table.** Up to 32 groups. Each has an id (0 to 31), a name and a
32-bit mask: bit j set means it collides with group j. `Default` is id 0,
always there, and cannot be removed or renamed. A new group takes the
lowest free id and collides with everything. The table is stored on
Workspace as text, one group per line, `id mask name` (mask in hex), so a
place file keeps it and Play's copy can change it without touching the
saved place. A part's `CollisionGroup` names its group; a name that is not
registered acts as Default.

**Contact rules** (`jolt_glue.hpp`). Each part's `Surface` already holds
CanCollide; it gains CanTouch, the group id and the part. For a pair of
touching parts:

- they *collide* when both have CanCollide and their groups collide;
- they *touch* when both have CanTouch and, if
  `Workspace.TouchesUseCollisionGroups` is on, their groups collide.

The shape filter keeps a contact when the pair collides or touches. A
contact that only touches is marked as a sensor contact, so Jolt reports
it but pushes nothing apart. Two anchored parts never meet (Jolt never
tests static against static), so they never touch, as in Roblox.

**Touch events** (`physics_world.cpp`). A Jolt contact listener runs on
Jolt's worker threads: under a mutex it counts contacts per pair of parts.
After each frame's simulation, on the main thread, the world compares the
pairs touching now with those touching after the last frame. A new pair
fires Touched on both parts; a pair that is gone fires TouchEnded. A pair
that began and ended inside one frame fires both. Comparing whole frames
means a body rebuilt by an edit (which Jolt sees as contacts removed and
added) fires nothing. Parts that left the place or were destroyed fire
nothing.

Bodies of more than one part turn off Jolt's manifold reduction: it
merges contacts of different parts into one named after just one of
them, which would blame the wrong part for a touch, and a merged contact
named after a CanCollide-off part would become a sensor and let the
whole body sink.

Any change to CanTouch, CollisionGroup, the group table or
TouchesUseCollisionGroups rebuilds the affected bodies, as CanCollide
already does, so Jolt's cached contacts never keep old rules.

**Scripts.** `engine/script/touch_events.cpp` adds the two events to
BasePart. `engine/script/collision_groups_api.cpp` adds the group methods
to Workspace and to PhysicsService (older scripts use PhysicsService):
RegisterCollisionGroup, UnregisterCollisionGroup, RenameCollisionGroup,
CollisionGroupSetCollidable, CollisionGroupsAreCollidable,
IsCollisionGroupRegistered, GetRegisteredCollisionGroups and
GetMaxCollisionGroups. They edit the Workspace string; physics sees the
change.

**Play** (`editor/play.cpp`). The server's script VM gets the server
world's touch signals. The client has no physics yet, so its VM gets two
signals that never fire: LocalScripts can connect without an error.

## Choices made

- Per-part C++ signals were turned down: a world-level pair of signals
  keeps physics free of per-part state, and the script side filters by
  part. Shortcut: each touch walks every connected Touched handler; a
  per-part index is the fix if a place with thousands of handlers shows
  it.
- Mirroring server touches to the client's twins was turned down: Roblox
  fires client touches only for parts the client simulates, and copying
  every server touch would fire events Roblox does not.
- Changing rules rebuilds bodies instead of patching Surfaces in place:
  simpler, and Jolt re-runs its filters for new bodies. A group table
  change rebuilds every body, which is rare.

## How it is tested

- `tests/test_properties.cpp`: the group table (parse, format, add,
  remove, rename, collidable, the 32 limit, bad text).
- `tests/test_physics.cpp`: a falling part fires Touched once on each
  side and TouchEnded when lifted away; CanTouch off fires nothing; a
  CanCollide-off part falls through and still touches; non-colliding
  groups fall through, with and without TouchesUseCollisionGroups.
- `tests/test_script.cpp`: Touched and TouchEnded handlers get the other
  part; the group methods and their errors.

## Open questions

Unverified against Roblox, chosen for now:

- Touched needs CanTouch on both parts (the docs say only that CanTouch
  off stops both events for that part).
- A group collides with itself by default.
- Registering a name that exists does nothing; CollisionGroupsAreCollidable
  errors on an unknown name; renaming a group does not rename parts' groups.
- Group names may not be empty or contain a line break (our storage rule).
