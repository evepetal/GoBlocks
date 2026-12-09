# engine/characters: character rigs

The two built-in character rigs, **Blocky** and **Jointed**, and the mesh
deformation that lets Jointed bodies bend smoothly at their joints. No
instances are moved here and nothing runs every frame: this module builds
rigs and, when asked, bends a body part's mesh to the pose its rig is in.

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
| `skin_builder.hpp` | Private: the inputs `rig_presets.cpp` hands to the skin builder. |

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
  third-party library.
- Public headers: `rig_presets.hpp` and `body_skin.hpp`.
- A `BodySkin` never changes after `build_rig` makes it: clones share it.
- Tests: `tests/test_characters.cpp`.

## Not done yet

- Files do not store skins, so a Jointed rig read back from a file has
  none.
