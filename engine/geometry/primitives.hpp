// Meshes for the built-in part shapes. Plain parts are drawn from these,
// and solid modelling uses the same shapes as its inputs so a part looks the
// same before and after it is unioned.
#pragma once

#include <vector>

#include "mesh.hpp"

namespace goblocks::geometry {

// The shapes a part can have. Ball..CornerWedge match Enum.PartType numbers;
// TrussPart, WedgePart and CornerWedgePart map onto Block, Wedge and
// CornerWedge.
enum class PartShape { Ball = 0, Block = 1, Cylinder = 2, Wedge = 3, CornerWedge = 4 };

// Shape rules (shared with the renderer, keep them in step):
//   Block        fills Size; flat faces.
//   Ball         sphere whose diameter is the smallest axis of Size,
//                32 segments by 16 rings, poles on Y, smooth normals.
//   Cylinder     runs along X for Size.X; diameter min(Size.Y, Size.Z);
//                32 segments, smooth side, flat caps.
//   Wedge        full height at the back (+Z), sloping down to the bottom
//                front edge (-Z): the slope faces forward and up.
//   CornerWedge  square pyramid on the whole bottom face with its tip at
//                (+X, +Y, -Z), the top right front corner.
inline constexpr int kRoundSegments = 32;
inline constexpr int kBallRings = 16;

Mesh make_part_mesh(PartShape shape, Vector3 size, Color3 color = {1, 1, 1});

// The corner points of the shape. Every shape is convex, so their convex hull
// is the exact closed solid that solid modelling starts from.
std::vector<Vector3> part_hull_points(PartShape shape, Vector3 size);

}  // namespace goblocks::geometry
