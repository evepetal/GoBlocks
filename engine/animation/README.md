# engine/animation: animation playback

Plays KeyframeSequence clips on rigs: each `Animator` blends its playing
tracks per joint, by priority and weight, into `Motor6D.Transform`.
Scripts reach it through `engine/script/animation_api.cpp`; physics turns
Transform into part positions. Design: `docs/design/0017-animation-playback.md`.

| File | What it holds |
| --- | --- |
| `animator.hpp/.cpp` | `Animator` (load, play, stop, fades, `step`), `Track`, and `pose_parts` for worlds without physics. Start here. |
| `clip.hpp/.cpp` | `Clip`: a KeyframeSequence as plain data; `load_clip` (from a local file named by `AnimationId`), `sample`, `ease` (PoseEasingStyle curves) and `blend`. |

## Rules

- Its interface is `clip.hpp` and `animator.hpp` (the `public` line in
  `modules.txt`).
- Uses `engine/core`, `engine/geometry` (CFrame maths) and
  `engine/formats` (reading clip files). No Luau and no third-party library.
- Offline: an `AnimationId` is a local file path or `file://` URL; asset ids
  load nothing.
- One thread: an Animator is stepped on the engine's main loop.
- Tests: `tests/test_animation.cpp`.
