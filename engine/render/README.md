# engine/render: the 3D view

Draws Workspace on the GPU: the five part shapes with their materials,
unions and other solid-modelled parts, MeshParts and parts reshaped by a
SpecialMesh (both through `MeshCache`, like unions), Jointed character bodies bent at
their joints, the sky, the stud grid on the baseplate, and the on-screen
interface laid out by `engine/gui` (drawn last, over everything), and
its BillboardGuis and SurfaceGuis (drawn after the scene, behind parts
unless AlwaysOnTop; the gui shader takes a matrix from GUI pixels to clip
space, `screen_to_clip` and `world_gui_to_clip`; UIGradients ride in the quad buffer after the quads and the fragment shader reads them as a storage buffer). Also holds the editor's viewport camera. The editor's Viewport
panel (`editor/viewport.cpp`) feeds it input and shows what it draws.

| File | What it holds |
| --- | --- |
| `scene.hpp/.cpp` | Reads the place into `PartDraw` lists. With `render_scene.*`, the only files that touch instances. Start here. |
| `render_scene.hpp/.cpp` | Keeps the parts between frames, re-reading only what changed, and culls them to the camera through a spatial grid. |
| `frustum.hpp` | The camera's six view planes and the box test used for culling. |
| `particles.hpp/.cpp` | ParticleEmitter particles: spawning, moving and ageing them, and the quads to draw. No GPU, no instances. |
| `shadows.hpp/.cpp` | Where the sun's shadow map looks: fitted around the camera's view, snapped to texels. |
| `renderer.hpp/.cpp` | The SDL GPU code: pipelines, meshes, draw order. With `post_effects.*`, the only files that touch SDL. |
| `post_effects.hpp/.cpp` | The post-effect passes after the scene: bloom, blur, depth of field, sun rays and colour correction, into the picture the editor shows. Public only because `renderer.hpp` holds it; nothing outside the renderer calls it. |
| `camera.hpp/.cpp` | The Studio-style editor camera (plain maths). |
| `materials.hpp/.cpp` | One row per `Enum.Material`: which pattern and how it is tuned. |
| `render_math.hpp` | The few vector and matrix helpers the rest needs. |
| `shaders/` | GLSL, compiled to SPIR-V headers at build time by `cmake/Shaders.cmake`. |

## Rules

- Its interface is `scene.hpp`, `renderer.hpp`, `camera.hpp`, `render_math.hpp`, `render_scene.hpp`, `frustum.hpp`, `shadows.hpp`, `post_effects.hpp` and `particles.hpp`: the only headers other modules may include (the `public` line in `modules.txt`). Everything else here is private and can change freely.
- Uses `engine/core`, `engine/geometry` (part shape meshes),
  `engine/modeling` (union meshes), `engine/characters` (Jointed body
  skins) and `engine/gui` (the interface's rectangles), plus SDL3 in `renderer.*` and `post_effects.*` only
  (`modules.txt`). Everything else runs without a GPU.
- All art is procedural and original: no texture files.
- Tests: `tests/test_camera.cpp`, `tests/test_scene.cpp`,
  `tests/test_render_scene.cpp` (follows the tree; culling keeps exactly
  what a part-by-part test keeps), `tests/test_particles.cpp` (spawning,
  motion, shapes, quads), and
  `tests/test_render.cpp` (draws offscreen and checks pixels; skipped
  without a Vulkan driver).
- How it fits together, and where to make common changes, is in
  `ARCHITECTURE.md` under "The renderer".

## Lighting, sky and air

`read_lighting` turns Lighting and its Sky and Atmosphere children into a
`SceneLighting` each frame: where the sun and moon are (the formula
measured in Studio, in `engine/core/lighting.hpp`), which of them lights
the parts, fog, exposure and the sky's settings. `shaders/common.glsl`
holds the sky model (`sky_dome`) and the air between the camera and a
part (`apply_air`), shared by `sky.frag` and `part.frag` so far parts fade
into exactly the sky behind them.

The scene is drawn into a half-float image with each pixel's distance in
alpha; `read_post_effects` finds the post effects under Lighting and the
place's camera, and `PostEffectPasses` (`post_effects.hpp`) turns the image
into the 8-bit picture: bloom and blur through chains of half-size images,
depth of field from the stored distance, sun rays toward the sun on
screen, and ColorCorrection last, after bloom. The interface is drawn over
the finished picture, so effects never touch it; world interfaces
(BillboardGui, SurfaceGui) are part of the scene and are drawn into the scene image. Rules and reasons, and
what is guessed: `docs/design/0034-lighting-sky-post-effects.md`.

## Level of detail (RenderFidelity)

Unions far from the camera are drawn with simpler meshes: Full, Medium
(0.25-stud tolerance) and Low (1 stud), picked by distance and
RenderFidelity in `RenderScene::update()` from the point the editor sets
with `set_detail_origin`. The rules and the reasons are in
`docs/design/0001-render-fidelity.md`.

## Skinned bodies (Jointed rigs)

A Jointed body part keeps a skin (`engine/characters/body_skin.hpp`): a
rest mesh whose vertices near a joint are pulled by up to four bones, the
rig's parts. `read_part` keeps the skin and each bone's move from rest to
now (`PartDraw::skin`, `bone_moves`); `RenderScene::update` refreshes the
moves of every skinned part each frame, because the bones are other
parts. The renderer uploads each skin's mesh once and the moves every
frame, and `shaders/skin.glsl` bends each vertex on the GPU. Rules and
reasons: `docs/design/0023-skinned-mesh-rendering.md`.

- A skin set on a part after the render scene first read it is picked up
  at the part's next property change (build_rig sets skins before the rig
  is parented, so this does not happen today).
- Skinned parts are culled with their box grown by `kSkinBoundsPad`
  (1 stud), since a bent body reaches a little outside its parts.

## Particles (ParticleEmitter)

`RenderScene` lists every ParticleEmitter under a part or attachment as an
`EmitterDraw` each update. The editor steps one `ParticleSystem` with them
every frame, in Edit and Play (a paused Play freezes them), and passes the
quads to the renderer. Scripts' `Emit` and `Clear` reach it through
`ScriptVM::ParticleHooks`. Rules, formulas and what is not drawn yet
(textures, flipbooks, Squash, LightInfluence, wind): design note
`docs/design/0020-particle-emitters.md`.

- Particles are sorted among themselves and drawn after transparent
  parts, not interleaved with them.
- Sphere, Cylinder and Disc shapes and the Drag formula are our reading of
  the Creator Hub, not checked against Studio.

## Textured materials (MaterialVariant, SurfaceAppearance)

`scene.cpp` gives a part the maps of the MaterialVariant it uses (found by
`engine/core/material_variants.hpp`, shared with scripts) as a
`SurfaceMaps` of content ids. The renderer loads each image once into one
512 x 512 layer of a texture array (`textures.hpp`) and puts the layer
numbers in the part's instance record, so textured parts still draw in
instanced batches. `part.frag` tiles the maps in studs on the face the
normal points at most. `RenderScene` re-reads every part when anything in
MaterialService changes. Rules and what is left out (Organic tiling,
emissive maps, CustomPhysicalProperties): design note
`docs/design/0035-material-variants-and-surface-appearance.md`.

A MeshPart's SurfaceAppearance gives a `SurfaceMaps` too, with
`studs_per_tile` 0: `part.frag` then reads the mesh's own UVs (kept by the
mesh file readers in `geometry::Mesh::uvs`) and applies `AlphaMode` and
`Color`. ResampleMode Pixelated gets a nearest-texel copy of each map and
a nearest sampler.

- Up to 128 distinct maps; more draw untextured.
- Cut-out areas (AlphaMode Transparency) still cast a full shadow: the
  shadow pass draws no textures.
- The metalness response is tuned by eye, not compared with Studio.

## Known costs

- A union's mesh is rebuilt and uploaded again whenever its Size changes, so
  dragging a resize handle on a union rebuilds it every frame. Fine for the
  sizes people build today; revisit if large unions feel slow to resize.
- A union's Medium and Low meshes are built on the main thread the first
  time the camera moves far enough away, which can cost a few
  milliseconds once for a large union.
- Every skinned part's bone moves are worked out on every update, still
  or not: a few matrix products per body part, so about 15 per rig.

## Design note: culling, instancing and CastShadow

All four steps are done.

1. **A render scene that lives between frames.** `RenderScene` watches the
   Workspace through the instance signals (ChildAdded, ChildRemoved and
   Changed) and keeps one `PartDraw` per part. A part is re-read only when
   one of its properties changes, so a still place costs nothing to keep up
   to date. Picking keeps using the full list.
2. **A spatial grid for frustum culling.** Parts sit in a uniform grid of
   64-stud cells, keyed by cell coordinates in a hash map, so the grid has
   no edges and costs nothing where the place is empty. A part goes in
   every cell its bounding box touches; parts bigger than 8 cells along any
   axis (baseplates) go in a short "large" list that is tested on its own.
   Every occupied cell is still visited once per frame, so culling costs
   about one test per occupied cell rather than per part. If places grow to
   hundreds of thousands of cells, a coarser second level on top of the
   grid is the next step.
   Each frame, whole cells are tested against the camera frustum, and only
   the parts in cells that cross the frustum edge are tested one by one.
   The grid is for drawing only: it does not look at CanQuery or CanTouch,
   so queries and drawing stay independent (plan, "Culling"). A grid rather
   than a BVH because parts move one at a time when they move (dragging,
   physics), and moving a part in a grid is a remove and an insert with no
   rebalancing.
3. **Instanced drawing for everything that shares a shape.** The five part
   shapes are one instanced draw each. Copies of one union share their
   geometry, so `MeshCache` hands them the same mesh (keyed by the geometry
   and the settings that change the mesh), and the renderer draws every
   opaque part with that mesh in one instanced draw. A copy that is resized
   or recoloured gets a mesh of its own. Transparent parts are still drawn
   one at a time, back to front, because blending needs that order.
4. **Sun shadows, with CastShadow per part.** One 2048-texel shadow map
   from the sun covers the camera's view out to 250 studs (`shadows.hpp`):
   the view is wrapped in a sphere, so the map keeps its size as the camera
   turns, and snapped to whole texels, so edges do not crawl as it moves.
   The casters are the render scene culled to the sun's view, which reaches
   500 studs further toward the sun, so parts outside the camera's view
   still cast into it. Parts with CastShadow on cast a full shadow while
   their Transparency is below 0.75 (`kShadowCutoff`) and none above it,
   as Studio does (a cutoff between 0.6 and 0.9, never a faded shadow);
   negate parts never cast. Every part receives shadows. Lighting.GlobalShadows off turns them all off. The shader
   filters nine hardware-compared taps for soft edges and fades shadows
   out over the last fifth of the distance.

Each step is its own pull request, in this order.
