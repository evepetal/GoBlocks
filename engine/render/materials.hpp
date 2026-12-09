// How each Enum.Material looks: a procedural surface pattern and its
// lighting response.
//
// GoBlocks draws materials with patterns computed in the part shader
// (shaders/part.frag) instead of image textures. That keeps every bit of the
// art original, needs no texture files, and stays sharp at any distance.
// This table only picks a pattern and tunes it; the part's Color property
// always provides the base colour, as in Studio.
#pragma once

#include <cstdint>

namespace goblocks::render {

// Pattern numbers are shared with part.frag; keep the two in step.
enum class Pattern : int {
    Plain = 0,        // near-flat colour with a faint grain (Plastic)
    Smooth = 1,       // perfectly flat (SmoothPlastic, Glass, Ice)
    Glow = 2,         // lit from inside (Neon)
    WoodGrain = 3,    // growth rings along the part's long axis
    Planks = 4,       // boards with seams and staggered ends
    Veins = 5,        // soft veins through stone (Marble)
    Speckle = 6,      // noisy mineral surfaces (Granite, Concrete, Sand…)
    Bricks = 7,       // running-bond brick courses with mortar
    Cells = 8,        // rounded stones packed together (Cobblestone, Pebble)
    Treads = 9,       // raised diamond treads (DiamondPlate)
    Brushed = 10,     // fine directional scratches (Metal, Foil)
    Blades = 11,      // dense two-tone speckle (Grass)
    Weave = 12,       // crossed threads (Fabric)
    Shield = 13,      // translucent shimmering field (ForceField)
    LavaCracks = 14,  // dark rock with glowing seams (CrackedLava)
    Rust = 15,        // brushed metal with corrosion blotches
    Tiles = 16,       // square tiles with grout lines (CeramicTiles)
};

struct MaterialLook {
    Pattern pattern = Pattern::Plain;
    float scale = 4;         // studs per pattern tile
    float contrast = 0.1f;   // how far the pattern darkens or lightens the colour (0..1)
    float roughness = 0.6f;  // 0 = mirror-like highlight, 1 = fully matte
    float specular = 0.3f;   // highlight strength
    float emissive = 0;      // 0..1, how much of the colour ignores lighting
    float min_alpha = 1;     // upper bound on opacity, below 1 for see-through looks
};

// Looks up an Enum.Material value. Unknown values fall back to Plastic, so
// a place from a newer Studio still draws.
const MaterialLook& material_look(int32_t material_enum_value);

// Every material the table knows, for tests and a future material picker.
struct MaterialEntry {
    int32_t value;
    const char* name;
    MaterialLook look;
};
const MaterialEntry* material_table(int* count);

}  // namespace goblocks::render
