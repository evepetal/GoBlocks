# 0007: Drawing Jointed bodies with GPU skinning

- **Status:** Done
- **Module:** `engine/render`, with one function added to `engine/characters`
- **Pull request:** the one that adds this note

## What and why

Jointed rigs (note 0005) bend smoothly at their joints: each body part
carries a skin, a rest mesh whose vertices near a joint follow both parts
of that joint. Until now the renderer drew those parts as plain blocks.
This note makes it draw the skins, bent to the rig's current pose, with the
bending done on the GPU (plan: "Skinned mesh rendering for Jointed rigs:
bones, vertex weights and deformation on the GPU").

## How it fits

- **Uses:** `engine/characters` (new `uses` line for `engine/render`):
  `find_body_skin`, the `BodySkin` data and a new `bone_moves`.
- **Used by:** nothing new; the editor and Play draw through `RenderScene`
  and `Renderer` as before.
- **Public interface:**
  - `engine/characters/body_skin.hpp`: `bone_moves(skin, part, rig)`
    returns, per bone, the move from rest to now in the part's own frame.
    `deform` now uses it, so the CPU and GPU paths share one formula.
  - `engine/render/scene.hpp`: `PartDraw` gains `skin` and `bone_moves`;
    `BoneMove` (a 3x4 matrix as 12 floats); `read_skin_pose`;
    `kSkinBoundsPad`.

## How it works

1. **Reading.** `read_part` (`scene.cpp`) sees a skin in a part's
   engine-data slot, keeps a shared pointer to it in `PartDraw::skin`, and
   fills `bone_moves` with `characters::bone_moves`. The rig is the part's
   parent; bones are found by name among its siblings.
2. **Keeping up.** A skinned part's look depends on other parts (its
   bones), whose moves fire no `Changed` on it. So `RenderScene` keeps the
   skinned parts in a set and re-reads their bone moves every `update()`,
   which is a few matrix products per body part. Only when a move changed
   are the draw lists rebuilt. The part's own box does not change, so the
   culling grid is left alone; skinned parts are filed and culled with
   their box grown by `kSkinBoundsPad` (1 stud), because a bent mesh can
   reach a little outside its part.
3. **Uploading.** Each skin's rest mesh is uploaded once, keyed by the
   skin (clones of a rig share one), with four bone indices and four
   weights per vertex (`SkinVertex` in `renderer.cpp`). Every frame the
   bone moves of every skinned instance go into one storage buffer, and
   each instance record carries where its bones start (in the spare
   `extra.w` of `PartInstance`).
4. **Drawing.** Three more pipelines mirror the part ones (opaque,
   transparent, shadow) with `skinned.vert` and `skinned_shadow.vert`.
   Both include `skin.glsl`, which moves a vertex by each of its bones and
   blends the results by the weights, then hands the bent point to the
   same placement and lighting as any part (`part.frag` unchanged). Opaque
   skinned parts sharing a skin are one instanced draw; transparent ones
   are drawn one at a time in the usual back-to-front order, switching
   pipeline when the kind of part changes.

Nothing new runs on another thread; the renderer owns the GPU buffers and
frees a skin's mesh one frame after nothing draws it, as for unions.

## Choices made

- **GPU, not CPU, bending.** The plan asks for it, and it keeps the
  per-frame cost to the bone moves (about 50 per rig) instead of
  re-uploading every vertex of every body each frame. `deform` stays for
  tests and any CPU user (picking, later physics).
- **Bone moves in the part's frame, not world space.** The skinned
  vertex then goes through the part's own transform like any other part,
  so placement, shading, top marks and shadows need no special case, and
  a rig that is not posed sends identity moves.
- **A storage buffer for bones, not a uniform array.** A frame can hold
  any number of rigs; uniform blocks are small and fixed in size.
- **Separate skinned pipelines, not bones on every vertex.** Plain parts
  keep their smaller vertex format and shaders; the skin path is easy to
  find and read on its own.
- **Re-read every skinned part every frame, not hook the bones' signals.**
  A rig's parts are few, the work is small, and there are no
  cross-part connections to keep in step when parts are renamed or
  reparented.

## How it is tested

- `tests/test_render_scene.cpp` (`test_skinned_parts_follow_their_bones`):
  a Jointed rig's body parts carry their skin; bone moves are identity at
  rest; bending the elbow by moving only the forearm and hand updates the
  upper arm's moves; applying those moves the way `skin.glsl` does gives
  the same vertices as `characters::deform`; culling keeps the rig.
- `tests/test_render.cpp`: a Jointed rig with a raised arm, drawn on the
  GPU: the shirt, the raised hand and the empty spot where the hand hung
  all show the expected colours.
- `tests/test_characters.cpp` still covers `deform`, now built on
  `bone_moves`.

## Open questions

None for this step. Known limits, in the README: a skin given to a part
after it is first read is picked up at its next property change, and
files do not store skins yet (note 0005).
