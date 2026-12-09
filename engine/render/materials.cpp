// The material table. Values are Enum.Material numbers (api/enums.gbapi);
// the looks are GoBlocks' own, tuned by eye.
#include "materials.hpp"

#include <iterator>

namespace goblocks::render {

namespace {

using P = Pattern;
//                                         pattern        scale contrast rough spec  emit  alpha
const MaterialEntry kTable[] = {
    {256, "Plastic", {P::Plain, 2.0f, 0.04f, 0.55f, 0.35f, 0, 1}},
    {272, "SmoothPlastic", {P::Smooth, 1.0f, 0.00f, 0.45f, 0.40f, 0, 1}},
    {288, "Neon", {P::Glow, 1.0f, 0.00f, 1.00f, 0.00f, 1, 1}},
    {512, "Wood", {P::WoodGrain, 3.0f, 0.22f, 0.75f, 0.15f, 0, 1}},
    {528, "WoodPlanks", {P::Planks, 4.0f, 0.25f, 0.75f, 0.15f, 0, 1}},
    {784, "Marble", {P::Veins, 6.0f, 0.25f, 0.30f, 0.55f, 0, 1}},
    {788, "Basalt", {P::Speckle, 3.0f, 0.30f, 0.85f, 0.10f, 0, 1}},
    {800, "Slate", {P::Speckle, 6.0f, 0.22f, 0.80f, 0.15f, 0, 1}},
    {804, "CrackedLava", {P::LavaCracks, 5.0f, 0.60f, 0.90f, 0.10f, 0, 1}},
    {816, "Concrete", {P::Speckle, 1.5f, 0.15f, 0.90f, 0.08f, 0, 1}},
    {820, "Limestone", {P::Speckle, 4.0f, 0.12f, 0.85f, 0.10f, 0, 1}},
    {832, "Granite", {P::Speckle, 0.8f, 0.30f, 0.60f, 0.30f, 0, 1}},
    {836, "Pavement", {P::Bricks, 4.0f, 0.15f, 0.90f, 0.08f, 0, 1}},
    {848, "Brick", {P::Bricks, 2.0f, 0.30f, 0.90f, 0.08f, 0, 1}},
    {864, "Pebble", {P::Cells, 1.0f, 0.30f, 0.80f, 0.15f, 0, 1}},
    {880, "Cobblestone", {P::Cells, 2.5f, 0.40f, 0.85f, 0.10f, 0, 1}},
    {896, "Rock", {P::Speckle, 5.0f, 0.35f, 0.90f, 0.08f, 0, 1}},
    {912, "Sandstone", {P::Speckle, 4.0f, 0.18f, 0.90f, 0.06f, 0, 1}},
    {1040, "CorrodedMetal", {P::Rust, 3.0f, 0.40f, 0.65f, 0.35f, 0, 1}},
    {1056, "DiamondPlate", {P::Treads, 1.0f, 0.25f, 0.35f, 0.70f, 0, 1}},
    {1072, "Foil", {P::Brushed, 1.0f, 0.15f, 0.20f, 0.90f, 0, 1}},
    {1088, "Metal", {P::Brushed, 2.0f, 0.10f, 0.35f, 0.75f, 0, 1}},
    {1280, "Grass", {P::Blades, 0.5f, 0.25f, 0.95f, 0.05f, 0, 1}},
    {1284, "LeafyGrass", {P::Blades, 1.0f, 0.35f, 0.95f, 0.05f, 0, 1}},
    {1296, "Sand", {P::Speckle, 0.3f, 0.12f, 0.95f, 0.05f, 0, 1}},
    {1312, "Fabric", {P::Weave, 0.5f, 0.20f, 1.00f, 0.02f, 0, 1}},
    {1328, "Snow", {P::Speckle, 1.0f, 0.06f, 0.70f, 0.25f, 0, 1}},
    {1344, "Mud", {P::Speckle, 3.0f, 0.25f, 0.70f, 0.20f, 0, 1}},
    {1360, "Ground", {P::Speckle, 2.0f, 0.25f, 0.95f, 0.05f, 0, 1}},
    {1376, "Asphalt", {P::Speckle, 0.4f, 0.20f, 0.95f, 0.05f, 0, 1}},
    {1392, "Salt", {P::Speckle, 0.6f, 0.10f, 0.60f, 0.30f, 0, 1}},
    {1536, "Ice", {P::Smooth, 1.0f, 0.00f, 0.10f, 0.90f, 0, 1}},
    {1552, "Glacier", {P::Veins, 8.0f, 0.12f, 0.15f, 0.80f, 0, 1}},
    {1568, "Glass", {P::Smooth, 1.0f, 0.00f, 0.05f, 1.00f, 0, 1}},
    {1584, "ForceField", {P::Shield, 2.0f, 0.50f, 1.00f, 0.00f, 0.8f, 0.6f}},
    // Air and Water are terrain materials; on a part Studio draws them like
    // plastic, so they get the default look.
    {1792, "Air", {}},
    {2048, "Water", {}},
    {2304, "Cardboard", {P::Speckle, 0.6f, 0.10f, 0.95f, 0.04f, 0, 1}},
    {2305, "Carpet", {P::Weave, 0.25f, 0.15f, 1.00f, 0.00f, 0, 1}},
    {2306, "CeramicTiles", {P::Tiles, 2.0f, 0.25f, 0.25f, 0.70f, 0, 1}},
    {2307, "ClayRoofTiles", {P::Bricks, 2.5f, 0.30f, 0.80f, 0.15f, 0, 1}},
    {2308, "RoofShingles", {P::Bricks, 1.5f, 0.25f, 0.95f, 0.05f, 0, 1}},
    {2309, "Leather", {P::Cells, 0.25f, 0.12f, 0.60f, 0.30f, 0, 1}},
    {2310, "Plaster", {P::Speckle, 2.0f, 0.08f, 0.95f, 0.05f, 0, 1}},
    {2311, "Rubber", {P::Plain, 1.0f, 0.03f, 0.90f, 0.10f, 0, 1}},
};

}  // namespace

const MaterialLook& material_look(int32_t value) {
    for (const MaterialEntry& e : kTable)
        if (e.value == value) return e.look;
    return kTable[0].look;
}

const MaterialEntry* material_table(int* count) {
    *count = int(std::size(kTable));
    return kTable;
}

}  // namespace goblocks::render
