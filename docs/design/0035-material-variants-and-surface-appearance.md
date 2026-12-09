# 0035: MaterialVariant, MaterialService and SurfaceAppearance

- **Status:** Accepted
- **Module:** `engine/render`, with small changes in `api/`, `engine/script`, `engine/geometry` and `editor`
- **Pull request:** 133 (this note, MaterialVariant and MaterialService); SurfaceAppearance in the pull request after it

## What and why

Builders give parts their own textures in two ways. A **MaterialVariant**
is a named, tiling material kept in **MaterialService**: a part picks it by
setting `MaterialVariant` to its name, or MaterialService makes it the
place-wide replacement for one base material. A **SurfaceAppearance** is a
child of a MeshPart whose maps follow that mesh's own UV layout. Both carry
up to four images: colour, normal, roughness and metalness. Behaviour
follows the Creator Hub pages for the three classes, the Materials guide and
the PBR textures guide, as summarised in `research/graphics.md` sections 5
and 6 (the pages themselves are blocked from the cloud containers).

## How it fits

- **Uses:** `engine/gui` `ImageCache` to read image files (stb_image, already
  a dependency), `engine/core` for the tree. No new libraries.
- **Used by:** nothing outside the renderer; scripts reach the classes
  through the API database and three MaterialService methods.
- **Public interface:** `scene.hpp` gains `SurfaceMaps` and a
  `PartDraw::surface` pointer. Everything else is private to the renderer.

## How it works

**Classes** (`api/classes.gbapi`, `api/enums.gbapi`). `MaterialService`
(a service in every new place, as in Studio) has `Use2022Materials` and one
`<Material>Name` string per base material, the place-wide override.
`MaterialVariant` has `BaseMaterial`, the four maps, `StudsPerTile` (10,
minimum 10, from the probe) and `MaterialPattern`. `SurfaceAppearance` has
the four maps, `Color`, `AlphaMode` and `ResampleMode`. New enums:
`AlphaMode`, `MaterialPattern`, `ResamplerMode`.

**Finding a part's variant** (`engine/render/surfaces.cpp`). For a part
with `MaterialVariant` set, the first MaterialVariant in MaterialService
(searched in tree order) with that name and the part's `Material` as its
`BaseMaterial`. With `MaterialVariant` empty, the same search for the name
in MaterialService's `<Material>Name` for the part's material. No match
draws the base material, as Studio does for a name it cannot find.

**What a part carries.** `scene.cpp` turns a variant or a SurfaceAppearance
into a `SurfaceMaps`: the four content ids, the mapping (studs per tile, or
the mesh's UVs), the alpha mode and the tint. It holds strings only, so the
scene stays testable without a GPU. The renderer turns each content id into
a layer of one **texture array** (`textures.cpp`): 512 x 512 RGBA layers
with mipmaps, filled the first time an id is drawn. Images of other sizes
are resized when loaded. One array for every map keeps instanced drawing:
the layer numbers ride in the instance record, so parts with textures still
batch by shape.

**Mapping.** A variant tiles in studs, like the procedural patterns: the
part's surface position is flattened onto the face its normal points at
most (`face_uv` in `part.frag`) and divided by `StudsPerTile`. A
SurfaceAppearance uses the mesh's UVs, which mesh files now keep
(`geometry::Mesh::uvs`). Normal maps use a tangent frame worked out in the
fragment shader from screen-space derivatives, so meshes need no stored
tangents. Normal maps are read as OpenGL-style (green up), the convention
the PBR guide asks for.

**Shading.** The colour map, multiplied by the part's `Color` for a variant,
replaces the procedural pattern. Roughness and metalness maps replace the
base material's roughness; metalness tints the highlight with the surface
colour and dims the diffuse light. A variant keeps its base material's
other looks (Neon's glow, Glass's see-through limit). SurfaceAppearance's
`AlphaMode`: Overlay shows the part's `Color` where the map is clear;
Transparency multiplies the part's opacity by the map's alpha; TintMask
tints by `Color` where the alpha is solid; Opaque ignores the alpha.
`ResampleMode` Pixelated samples the nearest texel. In Transparency mode
a solid part (Transparency 0) cuts out texels with alpha below one half,
and a see-through part fades by the alpha, as the PBR guide describes.

**Keeping up to date.** `RenderScene` already re-reads a part when it or a
child changes; a SurfaceAppearance child counts like a SpecialMesh. It also
watches MaterialService: any change there (a variant added, renamed or
edited, an override set) re-reads every part, since edits there are rare.

**Scripts** (`engine/script/material_api.cpp`). `MaterialService:
GetMaterialVariant(material, name)`, `GetBaseMaterialOverride(material)` and
`SetBaseMaterialOverride(material, name)`.

## Choices made

- One texture array, not a texture per map: separate textures would need a
  draw per textured part, losing the instanced batches.
- Fixed 512 x 512 layers: simple and enough for the sizes the guide
  recommends for parts up to about 10 studs; bigger maps lose detail.
- Box mapping in studs for variants rather than per-shape UVs: the shapes
  have no UVs, and the procedural patterns already map this way.
- Derivative tangent frames instead of stored tangents: no mesh format
  change beyond UVs, and no tangent maths in the loaders.

## How it is tested

- `test_render_scene`: variant lookup (by name, by override, by base
  material mismatch), and that editing a variant re-reads the parts using
  it. No GPU needed.
- `test_render` (lavapipe): a part with a red colour-map variant draws red
  over its grey Color; a MeshPart with a SurfaceAppearance draws its map.
- `test_script`: the three MaterialService methods.

## Open questions

- MaterialPattern Organic (randomised tiling to hide repeats) draws as
  Regular for now.
- `CustomPhysicalProperties` on a variant is stored but physics does not
  read it yet.
- Cut-out areas of a SurfaceAppearance in Transparency mode still cast
  a full shadow (the shadow pass reads no textures).
- Emissive maps (`EmissiveMaskContent`, `EmissiveStrength`,
  `EmissiveTint`) are stored, not drawn.
- `Use2022Materials` is stored but changes nothing: GoBlocks has one set of
  its own material looks.
- Flagged as uncertain: whether MaterialVariants outside MaterialService
  (in Workspace) are found; whether Overlay mode also tints by
  SurfaceAppearance.Color; the probe reports `BaseMaterial` as read-only to
  the command bar, but the Properties panel edits it here.
