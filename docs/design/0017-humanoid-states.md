# 0017: Humanoid states, death and respawn

- **Status:** Done (step 1: rules, script API, respawn timer; step 2: wired into Play)
- **Module:** `engine/characters` (the rules), `engine/script` (what scripts see), `editor` (Play wiring)
- **Pull request:** the pull request that claims this plan task

## What and why

A character in Play needs a state (running, jumping, falling, dead...),
health, a death that breaks the body apart, and a new body a few seconds
later, as the Creator Hub describes under "Humanoid", "HumanoidStateType"
and "Players.RespawnTime". Animation scripts listen to `Running`,
`Jumping` and `FreeFalling`; game scripts listen to `Died` and
`CharacterAdded`. The default character (note 0015) gives the body and
the movement; this note adds everything about state and life.

## How it fits

- **Uses:** `engine/core` only.
- **Used by:** `editor/play.cpp`, which steps it once per Play step on the
  server world, and the movement controller from note 0015, which reads
  the state (no movement while Dead or Physics; a jump impulse on entering
  Jumping).
- **Public interface:** `engine/characters/humanoid_state.hpp`
  (`HumanoidState`, `StateInputs`, `next_state`, `update_state`) and
  `engine/characters/respawn.hpp` (`Respawner`). In `engine/script`, a new
  binding file `humanoid_api.cpp` (registered like the remote API) and a
  `character_loader` hook on `ScriptVM` for `Player:LoadCharacter`.

## How it works

1. **The state lives on the Humanoid.** Three engine-only properties are
   added to `Humanoid` in `api/classes.gbapi`, marked `!hidden !nosave
   !noscript`: `State` (Enum.HumanoidStateType), `DisabledStates` (a bit
   per state) and `RunSpeed`. Scripts never see them as properties; they
   use `GetState`, `SetStateEnabled` and the events. Keeping them on the
   instance means the client world gets them through the replicator for
   free, and no per-VM table has to be kept in step.
2. **Rules.** `next_state(current, inputs)` is a plain function of the
   current state and a `StateInputs` struct (on floor, vertical speed,
   horizontal speed, Jump, Sit, PlatformStand, health, neck intact).
   Dead is final. Health at 0, or a missing neck with `RequiresNeck`,
   means Dead. Then PlatformStand, Sit, and floor contact decide between
   Jumping, Freefall, Landed and Running. Jumping lasts until the feet
   leave the floor (or it lands again without rising). Physics,
   FallingDown and Ragdoll only change when a script changes them. A
   disabled state is never entered. With `EvaluateStateMachine` off only
   death is checked.
3. **Each step** (`update_state`): clamp Health to `[0, MaxHealth]`, work
   out the next state and write it, and on entering Dead set Health to 0
   and, with `BreakJointsOnDeath`, destroy the joints (JointInstance and
   WeldConstraint) in the character so it falls apart.
4. **Events.** `humanoid_api.cpp` turns changes of the hidden properties
   into the script events: `StateChanged(old, new)`, `Died`, `Running(speed)`,
   `Jumping`, `FreeFalling`, `PlatformStanding`, `Seated`, `FallingDown`,
   `GettingUp`, `Ragdoll` (active true/false), `StateEnabledChanged`, and
   `HealthChanged`. Each connection remembers the last value it saw, so
   the C++ side only writes properties. Methods: `GetState`,
   `ChangeState`, `SetStateEnabled`, `GetStateEnabled`, `TakeDamage`.
5. **Respawn.** `Respawner::step(players, dt, load)` watches each player's
   character. When its Humanoid is Dead (or the character is gone) it
   waits `Players.RespawnTime`, then, if `Players.CharacterAutoLoads`,
   calls `load(player)`. `Respawner::load_character` sets
   `Player.Character` to nil (CharacterRemoving), destroys the old body
   and calls the spawn function from note 0015, which sets the new
   `Player.Character` (CharacterAdded). `Player:LoadCharacter` on the
   server calls the same through the VM's `character_loader`.

## Choices made

- State in hidden properties, not a table inside each ScriptVM: one place
  to look, replicated with everything else, nothing to keep in step
  between the server and client VMs.
- The rules in `engine/characters` without physics: `StateInputs` is
  filled by the caller, so the rules are tested without a physics world.
- Respawn takes the spawn function as a callback, so this module does not
  depend on how the body is built.

## How it is tested

`tests/test_characters.cpp`: state changes for each input, disabled
states, death and joint breaking, Health clamping, the respawn timer and
CharacterAutoLoads. `tests/luau/humanoid.luau`: the methods and events as
scripts see them.

## Open questions

- Unverified: the exact neck rule. We kill a humanoid with `RequiresNeck`
  when its model has a part named Head and no joint named Neck holding it.
- Unverified: when the reference engine fires `Running` (we fire on
  entering Running and whenever the speed changes by more than 0.1).
- `TakeDamage` ignores ForceField once that class exists; it does not yet.
- Not done: on respawn the reference engine copies StarterGui into PlayerGui
  again (ScreenGui.ResetOnSpawn); we keep the first copy.
- Characters get CustomPhysicalProperties with no elasticity at spawn, so
  they do not bounce on landing (our fix; a custom rig's own values stay).
- Studio probe 10 (studio-probes/10-humanoid-states.luau) checks the
  guesses above.
