#include "part_shapes.hpp"

#include "limits.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include "engine/geometry/mesh_file.hpp"
#include "engine/modeling/operation_data.hpp"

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

// The hull of a cloud of points, such as one convex piece of a union. Jolt
// allows at most 256 corners per hull, and a piece with a curved face
// (a cylinder or ball cut into a union) can have more, so the hull is
// retried with a looser tolerance, which merges nearby corners, until it
// fits. Null when the points are degenerate (flat or a single point).
JPH::RefConst<JPH::Shape> hull_of(const std::vector<Vector3>& points) {
    if (points.size() < 4) return nullptr;
    JPH::Array<JPH::Vec3> pts;
    JPH::AABox bounds;
    for (Vector3 p : points) {
        pts.push_back(JPH::Vec3(p.x, p.y, p.z));
        bounds.Encapsulate(pts.back());
    }
    JPH::Vec3 half = bounds.GetExtent();
    if (half.ReduceMin() <= 0) return nullptr;
    JPH::ConvexHullShapeSettings settings(pts, convex_radius_for(half));
    float extent = half.ReduceMax();
    for (float tolerance : {1e-3f, 0.005f * extent, 0.02f * extent, 0.05f * extent}) {
        settings.mHullTolerance = tolerance;
        settings.ClearCachedResult();
        JPH::ShapeSettings::ShapeResult r = settings.Create();
        if (r.IsValid()) return r.Get();
    }
    return nullptr;
}

// CollisionFidelity values, from api/enums.gbapi.
enum Fidelity { Default = 0, Hull = 1, Box = 2, PreciseConvexDecomposition = 3, Tunable = 4 };

// A union, intersection or negated part, by its CollisionFidelity:
//   Box       a box of Size
//   Hull      the hull of the whole solid
//   Default, PreciseConvexDecomposition (and Tunable, which the docs do
//             not describe yet, treated as Default)
//             the solid's convex pieces, coarser for Default
// Null means "use a box of Size": no geometry, or Jolt refused it.
JPH::RefConst<JPH::Shape> operation_shape(const Instance& part, Vector3 size) {
    auto data = modeling::operation_data(part);
    if (!data) return nullptr;
    Value v = part.get("CollisionFidelity", Access::Engine);
    auto* e = std::get_if<EnumValue>(&v);
    int fidelity = e ? e->value : Default;
    if (fidelity == Box) return nullptr;

    // The stored geometry is at the size the union was made; follow any
    // resize since, as drawing does.
    auto ratio = [](float now, float then) { return then != 0 ? now / then : 1.0f; };
    Vector3 scale{ratio(size.x, data->original_size.x), ratio(size.y, data->original_size.y),
                  ratio(size.z, data->original_size.z)};
    auto scaled = [&](std::vector<Vector3> pts) {
        for (Vector3& p : pts) p = {p.x * scale.x, p.y * scale.y, p.z * scale.z};
        return pts;
    };

    if (fidelity == Hull) return hull_of(scaled(data->solid().points()));
    const modeling::OperationData::Pieces& pieces = data->collision_pieces(fidelity == PreciseConvexDecomposition);
    JPH::StaticCompoundShapeSettings compound;
    JPH::RefConst<JPH::Shape> only;
    for (const auto& piece : pieces) {
        std::vector<Vector3> pts = scaled(piece);
        JPH::RefConst<JPH::Shape> h = hull_of(pts);
        JPH::Vec3 at = JPH::Vec3::sZero();
        if (!h) {
            // Jolt refused the hull. A flat sliver can go, but anything with
            // depth becomes a box of its bounds, so no hole opens up.
            JPH::AABox bounds;
            for (Vector3 p : pts) bounds.Encapsulate(JPH::Vec3(p.x, p.y, p.z));
            if (pts.empty() || bounds.GetExtent().ReduceMin() <= 1e-3f) continue;
            h = box(bounds.GetExtent());
            at = bounds.GetCenter();
        }
        compound.AddShape(at, JPH::Quat::sIdentity(), h);
        only = h;
    }
    // Jolt wants two or more shapes in a compound. A single hull is used
    // as it is; a single box stand-in is moved to where its piece was.
    if (compound.mSubShapes.size() == 1 && compound.mSubShapes[0].mPosition == JPH::Vec3::sZero()) return only;
    if (compound.mSubShapes.size() == 1) {
        const auto& sub = compound.mSubShapes[0];
        JPH::ShapeSettings::ShapeResult r =
            JPH::RotatedTranslatedShapeSettings(sub.mPosition, sub.mRotation, sub.mShapePtr).Create();
        return r.IsValid() ? r.Get() : nullptr;
    }
    if (compound.mSubShapes.empty()) return nullptr;
    JPH::ShapeSettings::ShapeResult r = compound.Create();
    return r.IsValid() ? r.Get() : nullptr;
}

// A MeshPart: a box of Size for CollisionFidelity Box, otherwise the
// convex hull of its mesh stretched to Size (docs/design/0027-mesh-import.md;
// what Default does for meshes is undocumented, so it is a hull too).
// Null means "use a box of Size": no mesh file, or Jolt refused the hull.
// shortcut: PreciseConvexDecomposition is a single hull too; split meshes
// into convex pieces like unions (collision_pieces) when a test place needs it.
JPH::RefConst<JPH::Shape> mesh_part_shape(const Instance& part, Vector3 size) {
    Value v = part.get("CollisionFidelity", Access::Engine);
    auto* e = std::get_if<EnumValue>(&v);
    if (e && e->value == Box) return nullptr;
    Value id = part.get("MeshId", Access::Engine);
    auto* content = std::get_if<std::string>(&id);
    auto file = content ? geometry::find_mesh_file(*content) : nullptr;
    if (!file) return nullptr;
    auto ratio = [](float want, float have) { return have > 0 ? want / have : 1.0f; };
    const Vector3 s{ratio(size.x, file->size.x), ratio(size.y, file->size.y), ratio(size.z, file->size.z)};
    std::vector<Vector3> points;
    points.reserve(file->mesh.positions.size());
    for (Vector3 p : file->mesh.positions) points.push_back({p.x * s.x, p.y * s.y, p.z * s.z});
    return hull_of(points);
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

    if (part.is_a("PartOperation")) {
        JPH::RefConst<JPH::Shape> shape = operation_shape(part, size);
        return {shape ? shape : box(half)};
    }
    if (part.is_a("MeshPart")) {
        JPH::RefConst<JPH::Shape> shape = mesh_part_shape(part, size);
        return {shape ? shape : box(half)};
    }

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
