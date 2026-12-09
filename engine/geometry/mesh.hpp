// The triangle mesh every part is drawn from: plain CPU data that the
// renderer uploads and solid modelling produces. Knows nothing about GPUs or
// about how it was made.
#pragma once

#include <cstdint>
#include <vector>

#include "../core/value.hpp"

namespace goblocks::geometry {

// One vertex per triangle corner that differs in position, normal or colour,
// so hard edges simply have separate vertices. Coordinates are studs in the
// part's own frame (centre of its bounding box at the origin). Triangles wind
// counter-clockwise seen from outside.
struct Mesh {
    std::vector<Vector3> positions;
    std::vector<Vector3> normals;   // unit length, one per position
    std::vector<Color3> colors;     // one per position
    std::vector<uint32_t> indices;  // three per triangle

    size_t triangle_count() const { return indices.size() / 3; }
    size_t vertex_count() const { return positions.size(); }
};

}  // namespace goblocks::geometry
