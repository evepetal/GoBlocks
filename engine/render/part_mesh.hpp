// Triangle meshes for the five Part shapes (Enum.PartType): Block, Ball,
// Cylinder, Wedge and CornerWedge.
//
// Each shape is built once as a unit mesh that fills the box -0.5..0.5 on
// every axis. The renderer scales it by the part's render size (see
// part_render_size) in the vertex shader, so one mesh serves every part of
// that shape. Pure C++: no GPU code, so tests can check the geometry.
#pragma once

#include <cstdint>
#include <vector>

#include "render_math.hpp"

namespace goblocks::render {

// Values match Enum.PartType, so a part's Shape property maps straight in.
// WedgePart and CornerWedgePart are separate classes in the API; scene.cpp
// maps them to Wedge and CornerWedge.
enum class PartShape : int { Ball = 0, Block = 1, Cylinder = 2, Wedge = 3, CornerWedge = 4 };
constexpr int kPartShapeCount = 5;

struct MeshVertex {
    Vec3 position;  // in the unit box
    Vec3 normal;    // in unit-box space; the shader corrects for scaling
};

struct Mesh {
    std::vector<MeshVertex> vertices;
    std::vector<uint16_t> indices;  // triangles, counter-clockwise seen from outside
};

Mesh build_part_mesh(PartShape shape);

// The box a part's mesh is drawn in, given its Size property. Blocks and
// wedges fill their Size. A Ball is a sphere as wide as the smallest axis,
// and a Cylinder runs along X with a round end as wide as the smaller of Y
// and Z; this matches how Studio draws those shapes when Size is uneven.
Vec3 part_render_size(PartShape shape, Vec3 size);

}  // namespace goblocks::render
