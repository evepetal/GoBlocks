# 0005: Blocky and Jointed rig presets

- **Status:** Done
- **Module:** `engine/characters` (new), with two classes added to `api/classes.gbapi`
- **Pull request:** the one that adds this note

## What and why

A place's player character starts from one of two GoBlocks rig presets,
Blocky or Jointed (plan, "Avatars and rigs"). Scripts written for Roblox
rigs look parts and joints up by name (`character.Torso`,
`character:FindFirstChild("LeftUpperArm")`, `Head.Neck.C0`), so the presets
use the same part names, joint names, joint classes and hierarchy:
Blocky reports `Enum.HumanoidRigType.R6`, Jointed reports `R15`. Sizes,
shapes, colours and meshes are GoBlocks' own. The names R6 and R15 never
appear in the editor.

The maintainer asked (2026-12-09) for **mesh deformation on Jointed rigs**: the
body bends smoothly at the joints instead of showing gaps between rigid
blocks. Blocky stays rigid blocks, which is its look.

Sources: Creator Hub "Humanoid", "Character body specifications",
"Convert games from R6 Only to R15 Only"; the Studio probe
(`research/studio-observations.md` section 6) for names only.

## How it fits

- **Uses:** `engine/core` (instances), `engine/geometry` (`Mesh`, CFrame
  maths). No third-party library.
- **Used by:** later, the default character (spawning in Play), the
  Avatar Settings panel, the Animate script, and `engine/render` (to draw
  the deformed body).
- **Public interface:**
  - `rig_presets.hpp`: `enum class RigPreset { Blocky, Jointed }`,
    `build_rig(RigPreset)` returns a detached `Model` named `Rig`.
  - `body_skin.hpp`: `BodySkin` (an `EngineData` on each Jointed body
    part), `find_body_skin(part)`, and `deform(skin, part, rig)` which
    returns the part's mesh bent to the rig's current pose.
- **API database:** adds `Motor` and `Motor6D` (property names and
  defaults from the Studio probe). Physics already joins every
  `JointInstance` rigidly with C0 and C1, so a Motor6D holds a rig
  together with no physics change. `Motor6D.Transform` is stored but not
  used until animation lands.

## How it works

**Building a rig** (`rig_presets.cpp`). Each preset is a table of parts
(name, size, rest position, colour) and joints (name, Part0, Part1, the
pivot). `build_rig` makes the Model, the parts, a `Humanoid`, the
attachments accessories and scripts look for (`HatAttachment`,
`NeckRigAttachment` and so on), and the `Motor6D` joints, and sets
`PrimaryPart` to `HumanoidRootPart`. The rest pose stands on y = 0 at the
origin, facing -Z. Blocky's joints keep the rotated C0/C1 frames that
Roblox R6 rigs use, so scripts that turn `Neck.C0` behave the same;
Jointed joints have unrotated C0/C1 taken from the matching
`*RigAttachment`s, as R15 does. Joint parents: Blocky in `Torso` (and
`RootJoint` in `HumanoidRootPart`); Jointed in the child part
(`LowerTorso.Root`, `UpperTorso.Waist`, `Head.Neck`, ...).

Proportions (studs, original): Blocky 5.0 tall, Jointed about 6.05 tall,
HipHeight 0 and 2.95. Every Jointed size is inside the body-spec limits.

**Mesh deformation** (`body_skin.cpp`). Every Jointed body part gets a
`BodySkin`: its own mesh (a bevelled octagonal prism cut into rings every
0.1 studs, so it can bend) plus, per vertex, up to four (part, weight)
pairs. Near a joint the vertex is shared between the two parts: weight
0.5 each exactly at the joint plane, fading to the part alone 0.35 studs
away. On part0's side a vertex must also lie across from part1; that
test fades over the same distance sideways beyond part1's outline, since
limbs taper and a hard cut-off would crease the bend. Both sides of a
joint use the same rule, so the seam stays closed in any pose. This is linear blend skinning with the parts as bones; no
`Bone` instances are needed.

`deform` takes the parts' current CFrames and computes, for each
influencing part `i`, `inverse(owner.CFrame) * part_i.CFrame *
inverse(rest_i) * rest_owner`, and blends the vertex positions and normals
with the weights. In the rest pose every matrix is identity and the mesh
comes back unchanged. It runs on the CPU, per part, only when asked.

## Choices made

- **Parts as bones, not `Bone` instances.** Scripts and animations drive
  Motor6Ds; bones would duplicate the skeleton. Custom rigs with bones are
  a later plan item.
- **`Part`, not `MeshPart`.** GoBlocks has no MeshPart class yet; scripts
  almost always test `IsA("BasePart")`. Switch when MeshPart lands.
- **Procedural meshes in C++, not mesh files.** Readable and reviewable,
  no asset pipeline needed yet, clearly original.
- **CPU skinning first.** Small meshes (a few thousand vertices per
  rig); a GPU path can follow in the renderer if profiling says so.

## How it is tested

`tests/test_characters.cpp`: part, joint and attachment names and
classes for both presets; every Motor6D puts Part1 where the rest pose
says (`Part0 * C0 * inverse(C1)`); RigType and HipHeight; feet on y = 0;
the whole body inside the documented size limits; skins return the rest mesh unchanged;
weights sum to 1; the pull fades steadily up the edge of an upper arm and an upper leg; a bent elbow keeps the seam closed (matching vertices
of the two parts land on the same point); a rig survives `clone`.

## Open questions

- **Not yet drawn.** `engine/render` needs a `uses engine/characters`
  line and a call to `deform` for parts with a `BodySkin`. That is the
  renderer thread's change.
- **Not yet saved.** Skins live in the engine-data slot, which files do
  not store, so a saved and reopened Jointed rig is drawn as blocks until
  the file format stores skins (or MeshPart meshes).
- **Unverified:** the R15 Motor6D names (Root, Waist, Neck, LeftShoulder,
  LeftElbow, LeftWrist, LeftHip, LeftKnee, LeftAnkle and the Right ones)
  and that they sit in the child part. The probe captured no R15 joints;
  the names follow the `*RigAttachment` names it did capture.
- `Humanoid` in `api/classes.gbapi` defaults to HipHeight 2 and
  UseJumpPower false, but Studio shows 0 and true on a fresh Humanoid.
  The presets set both explicitly; the class default is left for the
  class-defaults audit.
