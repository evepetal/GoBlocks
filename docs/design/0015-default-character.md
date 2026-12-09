# 0015: Default character, Humanoid movement and camera

- **Status:** Done
- **Module:** `engine/characters` (spawn, movement), `engine/script` (small hooks), `editor` (Play wiring)
- **Pull request:** the draft pull request that claims this plan task

## What and why

When Play starts, the player should appear as a character that walks,
jumps and is followed by the camera, as the Creator Hub describes for
the default character ("Characters", "Humanoid", "Camera"). Today the
player joins with no character (`engine/script/local_player.hpp`), so
LocalScripts that wait for `Player.Character` never continue and the
camera sits where the editor left it.

## How it fits

- **Uses:** `engine/core`, `engine/geometry`, the existing rig presets
  (`build_rig`), and the public interface of `engine/physics`.
- **Used by:** `editor/play.cpp` (spawns in Play), later Humanoid states
  and respawn, the Animate script and custom rigs.
- **Public interface (planned):** `character_spawn.hpp` (`spawn_character`
  puts a rig for a player in Workspace at a SpawnLocation, sets
  `Player.Character`, `Humanoid.RootPart`) and `humanoid_controller.hpp`
  (`HumanoidController::step(dt)` moves one Humanoid from its
  `MoveDirection`, `WalkSpeed`, `Jump` and `JumpPower`).

## How it works

1. **Spawn.** After the player joins, pick the first enabled SpawnLocation
   (else the origin), build the rig named by `StarterPlayer`/Avatar
   settings, name it after the player, add it to Workspace, set
   `Player.Character`, then copy `StarterCharacterScripts` into it.
2. **Movement.** Each Play step, per Humanoid: turn `MoveDirection` into a
   target horizontal velocity of `WalkSpeed`, accelerate toward it, apply
   gravity, jump when `Jump` is set and the feet are on the floor, and turn
   the body toward the move direction when `AutoRotate` is on. `MoveTo`,
   `Move` and `Jump` come from scripts; the keyboard source is added by
   the input module's pull request, so this task works without it.
3. **Camera.** A follow camera on `Workspace.CurrentCamera` with
   `CameraType = Custom` and `CameraSubject` = the Humanoid: orbit with
   right-drag, zoom with the wheel between `Player.CameraMin/MaxZoomDistance`.
   Mouse input arrives through a small camera-input struct filled by the
   editor, not through UserInputService, so the two tasks do not collide.
   The editor also reads W, A, S, D and Space for walking (`editor/viewport.cpp`)
   until the input module can.

## Choices made

- Kinematic movement (we set the velocity and let physics collide), not a
  physics-driven body: it matches Humanoid behaviour (no sliding, steady speed).
- Spawn lives in `engine/characters`, not `engine/script`, so scripts can
  stay about Luau only.

## How it is tested

`tests/test_characters.cpp`: spawn puts a Model with a Humanoid under
Workspace and sets `Player.Character`; stepping with a move direction
moves the root part by about `WalkSpeed * dt`; jumping leaves the floor
and lands again.

## Open questions

- Floor contact: the controller scans parts as boxes (a shortcut); a ray cast
  on the physics world would replace it.
