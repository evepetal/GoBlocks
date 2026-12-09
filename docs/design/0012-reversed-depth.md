# 0012: Reversed depth for the camera

- **Status:** Done
- **Module:** `engine/render`
- **Pull request:** the one that adds this note

## What and why

Far surfaces that sit close together flickered through each other: a
wall in front of a wall, a part resting on the baseplate seen from far
off. The camera's near plane is 0.5 studs and its far plane 10,000, and
the depth buffer could not tell two faces a stud apart from 1,000 studs
away. Reversing which end of the depth range the far plane sits at fixes
this without moving either plane.

## How it fits

- **Uses:** nothing new.
- **Used by:** `editor/` and the tests, through `EditorCamera::projection`.
- **Public interface:** no new names. `perspective()` in `render_math.hpp`
  keeps its signature but now returns a matrix with the near plane at
  depth 1 and the far plane at depth 0. Code that only uses a projected
  point's x and y (the transform handles, the GPU test's pixel lookups)
  sees no difference. `Frustum::from` accepts either kind of matrix.

## How it works

- After the divide, depth is about `near / distance`. Nearly everything
  in view therefore lands in a sliver of the 0..1 range beside the far
  plane's value. With the far plane at 1, that sliver is where a float
  has the fewest values (steps of 6e-8 just under 1). With the far plane
  at 0 it is where a float has the most.
- `perspective()` (`render_math.hpp`) builds the reversed matrix:
  `depth = near * (far - d) / (d * (far - near))` for a point `d` studs
  in front of the camera.
- `renderer.cpp` goes with it for the main pass: depth is cleared to 0,
  parts and skinned parts keep the greater depth (`COMPAREOP_GREATER`),
  and the grid uses `GREATER_OR_EQUAL`. No shader changes: none of them
  reads depth.
- The sun's shadow map is left alone. Its view is orthographic, so its
  depth is already spread evenly, and its bias and sampler compare are
  written for ordinary depth.
- `Frustum::from` reads the two depth planes as "depth at least 0" and
  "depth at most 1". Those are the same two planes for a reversed and an
  ordinary matrix (only which one is called near changes), so culling
  works for the camera and for the sun's view with the same code.

## Choices made

- **Move the near plane out instead.** A near plane of 5 studs would give
  ten times the precision, but parts close to the camera would be cut
  open, and Studio's near plane is 0.5.
- **A far plane at infinity.** Possible with reversed depth and slightly
  simpler, but culling uses the far plane today to drop distant parts.
- **A logarithmic depth written in the fragment shader.** Works in any
  format but turns off early depth tests and touches every shader.
- **Reverse the shadow map too.** No gain for an orthographic view, and
  it would mean retuning the shadow bias.

## How it is tested

- `tests/test_camera.cpp`, `test_depth_is_reversed`: depth is 1 at the
  near plane, 0 at the far plane, falls with distance, and matches the
  formula above at eight distances.
- `tests/test_camera.cpp`, `test_depth_tells_far_surfaces_apart`: works
  depth out as the GPU does (float matrix, float position, divide, store
  as float) for two points 0.01 studs apart at 10 to 9,000 studs, from
  cameras up to 2,000 studs from the origin. Reversed depth orders every
  pair correctly; the old matrix, kept in the test, does not.
- `tests/test_render_scene.cpp`, `test_frustum` and the culling tests:
  unchanged, and they pass with the reversed matrix (boxes across the
  near plane, past the far plane, and the part-by-part comparison).
- `tests/test_render.cpp` draws on the GPU and checks pixels. It is the
  test that would catch a compare or clear value left the old way round.

## Open questions

None. On a GPU without a 32-bit float depth format the renderer falls
back to 24-bit depth, where reversed depth is neither better nor worse
than ordinary depth.
