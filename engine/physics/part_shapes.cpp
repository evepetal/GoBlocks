#include "part_shapes.hpp"

#include "limits.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

namespace goblocks::physics {

namespace {

// Parts can be as thin as 0.001 studs. Jolt rounds box and hull corners by
// a "convex radius" that must fit inside the shape, so it shrinks with the
// part instead of using Jolt's fixed default.
float convex_radius_for(JPH::Vec3 half) {
    return std::min(JPH::cDefaultConvexRadius, 0.1f * half.ReduceMin());
}

JPH::RefConst<JPH::Shape> box(JPH::Vec3 half) {
    return new JPH::BoxShape(half, convex_radius_for(half));
}

JPH::RefConst<JPH::Shape> hull(const JPH::Array<JPH::Vec3>& points, JPH::Vec3 half) {
    JPH::ConvexHullShapeSettings settings(points, convex_radius_for(half));
    JPH::ShapeSettings::ShapeResult r = settings.Create();
    // A hull can fail for a degenerate size; a box is a safe stand-in.
    return r.IsValid() ? r.Get() : box(half);
}

int32_t part_type(const Instance& part) {
    if (part.is_a("WedgePart")) return 3;
    if (part.is_a("CornerWedgePart")) return 4;
    if (!part.is_a("Part")) return 1;  // TrussPart, PartOperation, ...: a box
    Value v = part.get("Shape", Access::Engine);
    auto* e = std::get_if<EnumValue>(&v);
    return e ? e->value : 1;  // Enum.PartType: Ball 0, Block 1, Cylinder 2, Wedge 3, CornerWedge 4
}

}  // namespace

PartShape make_part_shape(const Instance& part) {
    Value size_value = part.get("Size", Access::Engine);
    Vector3 size = std::holds_alternative<Vector3>(size_value) ? std::get<Vector3>(size_value) : Vector3{4, 1, 2};
    // Callers check is_simulable first, so the size is finite; clamping keeps
    // Jolt away from zero, negative and absurdly large sizes.
    size = clamp_size(size);
    JPH::Vec3 half(size.x * 0.5f, size.y * 0.5f, size.z * 0.5f);
    float hx = half.GetX(), hy = half.GetY(), hz = half.GetZ();

    switch (part_type(part)) {
        case 0:  // Ball
            return {new JPH::SphereShape(half.ReduceMin())};
        case 2: {  // Cylinder
            float radius = std::min(hy, hz);
            float rounding = std::min(JPH::cDefaultConvexRadius, 0.1f * std::min(radius, hx));
            return {new JPH::CylinderShape(hx, radius, rounding),
                    JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), -0.5f * std::numbers::pi_v<float>)};
        }
        case 3:  // Wedge: bottom face whole, back (+Z) face whole, slope to the bottom front edge
            return {hull({{-hx, -hy, -hz}, {hx, -hy, -hz}, {-hx, -hy, hz}, {hx, -hy, hz},
                          {-hx, hy, hz}, {hx, hy, hz}},
                         half)};
        case 4:  // CornerWedge: bottom face whole, tip above the (+X, -Z) corner
            return {hull({{-hx, -hy, -hz}, {hx, -hy, -hz}, {-hx, -hy, hz}, {hx, -hy, hz},
                          {hx, hy, -hz}},
                         half)};
        default:
            return {box(half)};
    }
}

}  // namespace goblocks::physics
