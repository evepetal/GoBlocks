# engine/characters: character rigs

The two built-in character rigs, **Blocky** and **Jointed**, the mesh
deformation that lets Jointed bodies bend smoothly at their joints, and the
default character in Play: spawning, walking and jumping, and the camera that
follows. Rig building and deformation move nothing; the controller runs once
per Play step (`docs/design/0015-default-character.md`).

Both bodies are original GoBlocks art: their sizes, shapes and colours are
our own. They share with Roblox rigs only what scripts depend on: part
names, joint names and classes (`Motor6D`), the joint hierarchy, attachment
names and `Humanoid.RigType` (Blocky reports `R6`, Jointed `R15`). The
editor only ever shows the names Blocky and Jointed.

| File | What it holds |
| --- | --- |
| `rig_presets.hpp` | `RigPreset`, `build_rig`, `preset_name`, `rig_height`. Start here. |
| `rig_presets.cpp` | The two rigs as tables of parts, joints and attachments, and the code that turns a table into instances. Edit the tables to change a body. |
| `body_skin.hpp` | `BodySkin`, the skin a Jointed body part keeps in its engine-data slot; `find_body_skin`; `bone_moves` (each bone's move from rest to now, which the renderer bends skins with on the GPU); `deform` (the same bend on the CPU). |
| `body_skin.cpp` | Building a skin (the body-part mesh and its vertex weights) and bending it. |
| `spawn.hpp/.cpp` | `spawn_character`: builds the player's rig, stands it on the first enabled SpawnLocation, sets `Player.Character`, `Humanoid.RootPart` and the camera's subject. |
| `humanoid_controller.hpp/.cpp` | `step_humanoids`, once per Play step on the server, before physics: walking at `WalkSpeed`, jumping, `AutoRotate`, staying upright. It sets the root part's velocity; physics does the colliding. |
| `follow_camera.hpp/.cpp` | `FollowCamera`: the orbit-behind-the-character maths (right-drag turns, wheel zooms). The editor's viewport feeds it the mouse. |
| `skin_builder.hpp` | Private: the inputs `rig_presets.cpp` hands to the skin builder. |
| `humanoid_state.hpp/.cpp` | Humanoid states (`HumanoidState`, `next_state`, `update_state`), health clamping, death and joint breaking. The state lives in engine-only Humanoid properties (`State`, `DisabledStates`, `RunSpeed`). Design note 0033. |
| `respawn.hpp/.cpp` | `load_character` (Player:LoadCharacter) and `Respawner`, which brings dead characters back after `Players.RespawnTime`. Takes the spawn function as a callback. |

How it works, and why it is built this way, is in
`docs/design/0005-rig-presets.md`. In short:

- A Motor6D holds Part1 at `Part0.CFrame * C0 * inverse(C1)`. The tables
  give only a pivot per joint; C0 and C1 are both worked out from that
  pivot, so a joint always holds its parts where the table put them.
- A Jointed vertex near a joint is pulled by both parts of the joint, half
  and half exactly on it, fading to its own part alone at
  `kBlendDistance`, and on the upper side also fading sideways past the
  lower part's outline (limbs taper). Both sides use the same rule, and neighbouring limb
  segments share their outline at the joint, so the skin stays closed in
  any pose.

## Rules

- Uses `engine/core` and `engine/geometry` (`modules.txt`). No
  third-party library. `engine/physics` is listed only because the
  `character_play` test walks a character over a real physics world.
- Public headers: `rig_presets.hpp`, `body_skin.hpp`, `spawn.hpp`,
  `humanoid_controller.hpp`, `follow_camera.hpp`, `humanoid_state.hpp` and
  `respawn.hpp`.
- A `BodySkin` never changes after `build_rig` makes it: clones share it.
- Tests: `tests/test_characters.cpp` (rigs and skins) and `tests/test_character_play.cpp` (spawn, walk, jump, camera) and `tests/test_humanoid.cpp` (states, death, respawn).

## Not done yet

- Floors are found by scanning parts as boxes, so a character walks on a ball
  or cylinder as if it were a box. Use the physics world's ray cast when it
  has one.
- The keyboard drives the character only through `editor/viewport.cpp`
  (WASD, Space). The input module replaces that.
- `Humanoid:Move`, `MoveTo` and `WalkToPoint` are not wired to scripts yet;
  scripts can set `Jump`. The camera does not avoid walls.

- Files do not store skins, so a Jointed rig read back from a file has
  none.
