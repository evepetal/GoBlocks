# 0031: Animation playback

- **Status:** Accepted
- **Module:** `engine/animation` (new), with small changes in `engine/script` and `engine/physics`
- **Pull request:** to be linked

## What and why

Scripts play character animations through `Animator:LoadAnimation`, which
returns an `AnimationTrack` they `Play`, `Stop`, re-weight and listen to.
The Animate script (the next plan item) is built on this, so walking,
jumping and idling all wait for it. Behaviour follows the Creator Hub
pages for Animator, AnimationTrack, KeyframeSequence, Keyframe, Pose and
KeyframeMarker; class defaults and enum values come from the Studio probe.

## How it fits

- **Uses:** `engine/core`; `engine/geometry` (CFrame maths);
  `engine/formats` (reading clip files).
- **Used by:** `engine/script` (the Luau side, `animation_api.cpp`).
  `engine/physics` does not include it: it only reads `Motor6D.Transform`.
- **Public interface:** `clip.hpp` (`Clip`, `clip_from_sequence`,
  `load_clip`, `sample`, `ease`, `blend`) and `animator.hpp` (`Track`,
  `Animator`, `pose_parts`).

## How it works

1. **Clips.** `clip_from_sequence` reads a KeyframeSequence once into a
   `Clip`: per joint (named by the Pose, which is the Motor6D's Part1), a
   time-sorted list of keys with their easing; markers; named keyframes.
   `Animation.AnimationId` is a local file path or `file://` URL of a model
   or place file holding a KeyframeSequence. Asset ids need Roblox's
   servers, so they load nothing: Output warns once per id and the track
   plays nothing. The script side caches clips by id for the VM's life.
2. **Tracks.** `Animator::load` makes an `AnimationTrack` instance (never
   parented, never saved). Its script-visible values are its properties;
   `Track` holds what scripts cannot see: the clip, the weight fade and the
   speed. `Looped`, `Priority` and `TimePosition` are read back from the
   instance each step, so scripts can set them.
3. **Each frame**, `step_animators` (called by RunService between
   PreAnimation and PreSimulation) runs `Animator::step` for every Animator
   a script used: advance time and weight, then per joint take the tracks
   that move it, highest priority first (Core lowest). Tracks of one
   priority blend by weight; together they take their summed weight (at
   most 1) of what lower priorities left. A total below 1 leaves part of
   the rest pose. The result goes into `Motor6D.Transform`. Joints no track
   moves any more go back to identity. Events (Stopped, Ended, DidLoop,
   KeyframeReached, markers, AnimationPlayed from Play) fire after every
   joint is written, so a handler sees a finished pose.
4. **Moving parts.** On the server, physics turns Transform into part
   positions: a Transform change marks the joint's body, and when the body
   writes its parts back it re-walks the root-out path that built the
   assembly (`Assembly::placed_by`) with `C0 * Transform * inverse(C1)` on
   Motor6D links. This works for anchored and sleeping bodies too. The
   collision shape keeps the rest pose. The client world has no physics
   yet, so there `pose_parts` sets each Part1 from its Part0 directly.
5. Rigs from `build_rig` now have `Humanoid > Animator`. The old
   `Humanoid:LoadAnimation` and `AnimationController:LoadAnimation` add an
   Animator when there is none.

## Choices made

- Track state as instance properties, not getters: reflection has no
  computed properties, and this keeps `track.TimePosition = 2` working with
  no extra code. The cost is a Changed event per playing track per frame.
- Physics applies Transform rather than the animator writing CFrames: a
  CFrame write on a simulated limb would move its whole assembly.
- A new module rather than more of `engine/characters`: animation works on
  any Motor6D rig (AnimationController), not only Humanoid characters.

## How it is tested

`tests/test_animation.cpp` (clips, easing, blending, priorities, fades,
events, looping, `pose_parts`, loading files), `test_motor_transform` in
`tests/test_physics.cpp`, and `test_animation_api` in
`tests/test_script.cpp` (the Luau side end to end).

## Open questions

All UNVERIFIED against Studio, chosen to be sensible:
- Legacy PoseEasingStyles (Cubic, Elastic, Bounce) run In and Out the
  other way round from CubicV2, as reported; the curves are our own.
- A Pose with Weight 0 only holds the tree together and is not a key.
- A clip that does not loop holds its last pose and fades out over 0.1 s.
- `Play` on a track that is already playing keeps its time; on a stopped
  one it starts from 0.
- Clips played by the client are not replicated to the server, so other
  views do not see them. Pose.Weight above 0 and Bone instances are
  ignored. Track limit per Animator: 256 (our number).
