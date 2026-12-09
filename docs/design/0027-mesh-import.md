# 0027: MeshPart, SpecialMesh and OBJ / glTF import

- **Status:** Accepted
- **Module:** `engine/geometry` (mesh files), with small changes in `engine/render`, `engine/physics`, `editor` and `api/`
- **Pull request:** opened with this note

## What and why

People bring in models made in other 3D tools. The Import button on the
Home tab reads an OBJ or glTF file (`.obj`, `.gltf`, `.glb`) and puts it
in the place as a `MeshPart`. Places also use `SpecialMesh`, a child that
changes how its parent part is drawn (a file mesh, or a stretched brick,
ball, cylinder or wedge). Behaviour follows the Creator Hub pages for
MeshPart, SpecialMesh, FileMesh and the 3D importer
(`research/gaps/mesh-and-image-import.md`).

## How it fits

- **Uses:** `engine/core` for the value types, and cgltf (MIT, one header)
  for glTF, only inside `engine/geometry/mesh_file.cpp`. The OBJ reader is
  our own code.
- **Used by:** `engine/render` (drawing), `engine/physics` (collision
  hulls), `editor` (the Import button).
- **Public interface:** `engine/geometry/mesh_file.hpp`:
  `load_mesh_file(path, &error)` reads one file, and `find_mesh_file(content)`
  is the cached lookup the renderer and physics use for a `MeshId`.

## How it works

- **Mesh files** (`mesh_file.cpp`). A file becomes one `geometry::Mesh`
  centred on its bounding box, plus the box's size. One file unit is one
  stud, as the importer's default "Studs" unit. Axes are kept as the file
  has them (both formats are Y up). glTF: every triangle primitive of
  every node in the default scene, with its node transform applied, its
  `COLOR_0` and its material's base colour as vertex colours. Missing
  normals are computed per face. OBJ: `v` (with optional vertex colours),
  `vn` and `f` (polygons are fanned into triangles, negative indices
  allowed); everything else is ignored.
- **Content ids.** Like ImageLabel images (`engine/gui/images.hpp`), only
  local files load: a path or a `file://` URL. `rbxassetid://` and web ids
  load nothing, so an imported Roblox MeshPart is drawn as its box.
  `find_mesh_file` reads a file once and remembers failures; it is guarded
  by a mutex because physics may build shapes off the main thread.
- **MeshPart** draws its mesh stretched to fill `Size` (so resizing works
  like Studio). `MeshSize` is the mesh's own size, set on import.
- **SpecialMesh** (on any BasePart): `FileMesh` draws the file mesh at its
  own size times `Scale`; `Brick`, `Sphere`, `Cylinder`, `Wedge` and
  `CornerWedge` draw that shape at the part's `Size` times `Scale`; `Head`
  draws an upright cylinder, `Torso` and the old ramp types a brick. All
  are moved by `Offset`. It only changes drawing, never collision.
- **Drawing** goes through the renderer's existing own-mesh path (the one
  unions use): `MeshCache` builds a mesh in studs per part and shares it
  between copies with the same file and settings. RenderScene re-reads a
  part when a SpecialMesh under it is added, removed or changed.
- **Collision** (`engine/physics/part_shapes.cpp`): `CollisionFidelity`
  `Box` is a box of `Size`; every other value is the convex hull of the
  mesh stretched to `Size`. Without a loaded mesh it is a box.
- **Import button**: a file dialog for `.obj`, `.gltf` and `.glb`; the
  file becomes a MeshPart named after it, sized to the mesh, placed where
  the view looks, as one undo step. A mesh over 20,000 triangles (the
  documented limit) still imports, with a warning in Output.

## Choices made

- cgltf instead of our own glTF reader: glTF needs a JSON parser, base64
  buffers, `.glb` chunks and typed accessors, and cgltf already checks
  malformed files. It is one MIT header, fetched at configure time with
  its hash checked, like stb.
- No new module: mesh files are geometry, and `engine/geometry` already
  owns `Mesh`.
- `MeshId` holds the absolute path chosen in the dialog. Paths relative to
  the place file would travel better, but places do not know their own
  folder yet.
- No level of detail for MeshParts yet: `RenderFidelity` is stored but
  every mesh draws at full detail.

## How it is tested

- `tests/test_geometry.cpp`: OBJ faces, normals, colours and negative
  indices; a small `.gltf` with an embedded buffer and node transform; a
  `.glb`; bad files give an error, not a crash.
- `tests/test_scene.cpp`: a MeshPart and a SpecialMesh get their own mesh at
  the right size.
- `tests/test_physics.cpp`: a MeshPart's hull follows the mesh.
- `editor_headless` (self test): Import makes a MeshPart, undo removes it.

## Open questions

- Textures (`TextureID`, `TextureId`) and `DoubleSided` are stored but not
  drawn yet: parts are drawn without textures today.
- glTF faces +Z; Studio's importer may turn models to face -Z ("World
  Forward = Front"). We keep the file's axes until that is confirmed.
- What `CollisionFidelity = Default` does for meshes is undocumented; it
  is a hull here.
- FBX import is left out (no permissively licensed reader small enough).
