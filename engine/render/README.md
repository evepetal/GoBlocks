# engine/render: the 3D view

Draws Workspace on the GPU: the five part shapes with their materials,
unions and other solid-modelled parts, the sky, and the stud grid on the
baseplate. Also holds the editor's viewport camera. The editor's Viewport
panel (`editor/viewport.cpp`) feeds it input and shows what it draws.

| File | What it holds |
| --- | --- |
| `scene.hpp/.cpp` | Reads the place into `PartDraw` lists. The only file that touches instances. Start here. |
| `renderer.hpp/.cpp` | The SDL GPU code: pipelines, meshes, draw order. The only file that touches SDL. |
| `camera.hpp/.cpp` | The Studio-style editor camera (plain maths). |
| `materials.hpp/.cpp` | One row per `Enum.Material`: which pattern and how it is tuned. |
| `render_math.hpp` | The few vector and matrix helpers the rest needs. |
| `shaders/` | GLSL, compiled to SPIR-V headers at build time by `cmake/Shaders.cmake`. |

## Rules

- Uses `engine/core`, `engine/geometry` (part shape meshes) and
  `engine/modeling` (union meshes), plus SDL3 in `renderer.*` only
  (`modules.txt`). Everything but `renderer.*` runs without a GPU.
- All art is procedural and original: no texture files.
- Tests: `tests/test_camera.cpp`, `tests/test_scene.cpp`, and
  `tests/test_render.cpp` (draws offscreen and checks pixels; skipped
  without a Vulkan driver).
- How it fits together, and where to make common changes, is in
  `ARCHITECTURE.md` under "The renderer".

## Known costs

- A union's mesh is rebuilt and uploaded again whenever its Size changes, so
  dragging a resize handle on a union rebuilds it every frame. Fine for the
  sizes people build today; revisit if large unions feel slow to resize.
