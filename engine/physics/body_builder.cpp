#include "body_builder.hpp"

#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include "materials.hpp"
#include "part_shapes.hpp"

namespace goblocks::physics {

namespace {

bool get_bool(const Instance& i, const char* prop, bool fallback) {
    Value v = i.get(prop, Access::Engine);
    auto* b = std::get_if<bool>(&v);
    return b ? *b : fallback;
}

// Mass properties of one part, in the assembly root's space.
struct PartMass {
    float mass = 0;
    JPH::Vec3 centre;    // centre of mass in root space
    JPH::Mat44 inertia;  // about the part's own centre, root-space axes
};

}  // namespace

BuiltBody build_body(const Assembly& assembly, const CollisionGroups& groups) {
    BuiltBody out;
    const size_t n = assembly.parts.size();
    // Massless is ignored when every part is massless, so the assembly
    // still has a mass (the root is only massless in that case).
    bool honour_massless = !get_bool(*assembly.root, "Massless", false);

    JPH::StaticCompoundShapeSettings compound;
    std::vector<PartMass> masses(n);
    for (size_t i = 0; i < n; ++i) {
        Instance& part = *assembly.parts[i];
        PartShape ps = make_part_shape(part);
        auto surface = std::make_unique<jolt::Surface>();
        surface->props = effective_properties(part);
        surface->can_collide = get_bool(part, "CanCollide", true);
        surface->can_touch = get_bool(part, "CanTouch", true);
        Value group = part.get("CollisionGroup", Access::Engine);
        if (auto* name = std::get_if<std::string>(&group)) surface->group = groups.id_of(*name);
        surface->part = &part;
        // Shapes are made fresh per part, so the user value is ours alone.
        // Contact rules look the Surface up on the leaf shape that touched,
        // so a union's compound of hulls tags each hull too.
        auto tag = reinterpret_cast<JPH::uint64>(surface.get());
        const_cast<JPH::Shape*>(ps.shape.GetPtr())->SetUserData(tag);
        if (ps.shape->GetType() == JPH::EShapeType::Compound)
            for (const auto& sub : static_cast<const JPH::CompoundShape*>(ps.shape.GetPtr())->GetSubShapes())
                const_cast<JPH::Shape*>(sub.mShape.GetPtr())->SetUserData(tag);

        const CFrame& off = assembly.offsets[i];
        JPH::Vec3 pos = jolt::to_jolt(off.pos);
        JPH::Quat rot = (jolt::rotation_to_jolt(off) * ps.rotation).Normalized();

        float part_mass = surface->props.density * ps.shape->GetVolume();
        JPH::Vec3 local_centre = ps.shape->GetCenterOfMass();
        out.reports.push_back({part_mass, jolt::from_jolt(ps.rotation * local_centre), surface->props});

        JPH::MassProperties mp = ps.shape->GetMassProperties();
        bool massless = honour_massless && get_bool(part, "Massless", false);
        mp.ScaleToMass(massless ? 0.0f : part_mass);
        JPH::Mat44 r = JPH::Mat44::sRotation(rot);
        masses[i] = {mp.mMass, pos + rot * local_centre, r.Multiply3x3(mp.mInertia).Multiply3x3RightTransposed(r)};

        compound.AddShape(pos, rot, ps.shape);
        out.surfaces.push_back(std::move(surface));
    }

    // Total mass, centre of mass, and inertia about that centre (the
    // parallel axis theorem moves each part's inertia there).
    float total = 0;
    JPH::Vec3 weighted = JPH::Vec3::sZero();
    for (const PartMass& m : masses) {
        total += m.mass;
        weighted += m.mass * m.centre;
    }
    JPH::Vec3 com = total > 0 ? weighted / total : masses[0].centre;
    JPH::Mat44 inertia = JPH::Mat44::sZero();
    for (const PartMass& m : masses) {
        JPH::Vec3 d = m.centre - com;
        JPH::Mat44 shift = JPH::Mat44::sScale(d.LengthSq()) - JPH::Mat44::sOuterProduct(d, d);
        inertia = inertia + m.inertia + shift * m.mass;
    }
    inertia.SetColumn4(3, JPH::Vec4(0, 0, 0, 1));
    out.mass = total;
    out.centre_of_mass = com;
    out.inertia = inertia;

    // Jolt wants two or more shapes in a compound; one part is a single
    // shape moved into place instead.
    JPH::ShapeSettings::ShapeResult inner;
    if (n == 1) {
        const auto& sub = compound.mSubShapes[0];
        inner = JPH::RotatedTranslatedShapeSettings(sub.mPosition, sub.mRotation, sub.mShapePtr).Create();
    } else {
        inner = compound.Create();
    }
    if (!inner.IsValid()) return out;
    // Jolt puts a body's centre of mass where uniform density would; move
    // it to ours, which accounts for each part's density and Massless.
    JPH::ShapeSettings::ShapeResult shape =
        JPH::OffsetCenterOfMassShapeSettings(com - inner.Get()->GetCenterOfMass(), inner.Get()).Create();
    if (shape.IsValid()) out.shape = shape.Get();
    return out;
}

}  // namespace goblocks::physics
