# 0017: Particle emitters

- **Status:** Accepted
- **Module:** `engine/core` (value types), `engine/render` (simulation and drawing), small hooks in `engine/script` and `editor`
- **Pull request:** the pull requests that claim the plan task "ParticleEmitter"

## What and why

A ParticleEmitter streams small camera-facing sprites out of the part
or attachment it sits in: smoke, sparks, fire, magic. Places and models
use them everywhere, and scripts call `Emit(count)` for bursts. The
Creator Hub's ParticleEmitter class page is the behaviour reference;
the defaults come from the Studio probe
(`studio-probes/results/class-defaults.md`).

## How it fits

- **Uses:** `engine/core` only, for the class and three new value types.
  Drawing stays in `engine/render`, with no new `uses` line.
- **Used by:** the editor's viewport (steps and draws particles in Edit
  and Play), `engine/script` (`Emit` and `Clear`).
- **Public interface:**
  - `engine/core/value.hpp`: `NumberRange`, `NumberSequence`,
    `ColorSequence` (with their keypoints) become property values. They
    already existed as script-only types in `engine/script/types`; they
    move to core so properties, files and the Properties panel can hold
    them.
  - `engine/render/particles.hpp` (new, public): `ParticleSystem`, which
    keeps every live particle, steps them and lists the quads to draw. It
    reads plain `EmitterDraw` settings, never instances.
  - `engine/render/render_scene.hpp`: `RenderScene::emitters()`, the
    emitters in Workspace as `EmitterDraw`s, kept between frames like parts.

## How it works

1. **Step 1, values and class (core, formats, script, editor).** The three
   types join `Value`. Files store them as Roblox XML writes them
   (`time value envelope` per keypoint; `time r g b 0` for colours), so the
   Roblox importer and the native XML form share one parser
   (`formats/value_text`). Keypoints read from a file must be two or more,
   in time order, from 0 to 1, or the value is kept raw. A `.gbapi`
   default for a sequence is one constant value. The Properties panel edits
   a range as two numbers and a constant sequence as one number or one
   colour; a sequence that changes over time shows its keypoint count.
2. **Step 2, simulation (`engine/render/particles.cpp`, no GPU).**
   `RenderScene` follows every ParticleEmitter under Workspace and, each
   update, fills an `EmitterDraw`: its settings plus where it emits from
   (the parent part's CFrame and Size, or an attachment's world point)
   and the parent's velocity. `ParticleSystem::step(dt)` spawns
   `Rate * dt` particles per enabled emitter (the fraction carries to the
   next frame), places each on the shape (Box, Sphere, Cylinder, Disc;
   Volume or Surface; ShapeInOut, ShapePartial), aims it along
   EmissionDirection spread by SpreadAngle, and gives it a Speed,
   Lifetime, Rotation and RotSpeed picked from their ranges. Each step adds
   Acceleration, slows by Drag (`v *= 2^(-Drag * dt)`, our reading of the docs'
   "loses half its speed" wording; unverified) and moves it; `LockedToPart` particles move with the
   part instead. TimeScale scales the step. Size, Transparency and Color
   are read from their sequences at age / lifetime, with each keypoint's
   envelope picked once per particle. A particle dies at its lifetime.
   One emitter keeps at most `kMaxParticlesPerEmitter` (4,096) alive.
3. **Step 3, drawing (`renderer.cpp`, `shaders/particle.*`).** The live
   particles become instanced quads, sorted back to front, drawn after
   the transparent parts with depth test on and depth write off. Blending
   is premultiplied, so LightEmission fades from normal blending (0) to
   adding light (1) in one pipeline: the shader outputs `rgb * a` and
   `a * (1 - LightEmission)`. Orientation picks how the quad faces
   (camera, camera with world up, along or across its velocity); ZOffset
   moves it toward the camera. The sprite is GoBlocks' own soft round
   dot, drawn in the shader. Brightness scales the colour.
4. **Scripts.** `Emit(count = 16)` and `Clear()` go through a hook on the
   script VM that the editor connects to its `ParticleSystem`, so
   `engine/script` does not depend on `engine/render`.

Particles run in Edit as in Studio, so emitters can be tuned without
pressing Play. They are visual only: no collisions, no physics, no
replication.

## Choices made

- Simulate on the CPU, not in a compute shader: a few thousand particles
  cost well under a millisecond, the code is plain C++ anyone can read and
  test without a GPU, and SDL GPU compute adds a second path to keep up.
- One blended pipeline with premultiplied alpha instead of separate
  normal and additive pipelines: LightEmission is a blend between the two,
  which one pipeline does exactly.
- Particles are sorted among themselves only, not with transparent parts:
  sorting both together needs one merged list. Revisit if mixed scenes
  look wrong.
- Studio's default Texture is one of its own images, which GoBlocks cannot
  ship, so the default is empty and draws the built-in dot.

## How it is tested

- `test_contract_files`: every ParticleEmitter property, including the new
  types, round-trips through both native formats.
- `tests/luau/instances.luau`: the types convert between Luau and
  properties.
- `test_particles` (no GPU): spawn counts follow Rate, particles die at
  their lifetime, Acceleration and Drag move them as the formulas say,
  sequences are read at the right age, shapes place particles inside the
  part, `Emit` and `Clear` work.
- `test_render`: an emitter draws visible pixels over the sky.

## Open questions

- Textures (`Texture` files), Flipbooks, Squash, LightInfluence,
  WindAffectsDrag and VelocityInheritance are stored and saved but not yet
  drawn; each is a follow-up.
- Number and colour sequences can be passed to RemoteEvents and stored as
  attributes in the reference engine; GoBlocks does not carry them there
  yet.
