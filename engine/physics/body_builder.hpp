// Turns one assembly into what a Jolt body needs: a collision shape, mass,
// centre of mass and inertia. Internal to engine/physics.
//
// Mass and inertia are worked out here instead of by Jolt, because Jolt
// assumes one density per body and knows nothing about Massless.
#pragma once

#include <memory>
#include <vector>

#include "assemblies.hpp"
#include "jolt_glue.hpp"

namespace goblocks::physics {

// What the world writes back to one part once its body exists.
struct PartReport {
    double mass = 0;               // BasePart.Mass (ignores Massless)
    Vector3 centre;                // BasePart.CenterOfMass, part space
    PhysicalProperties props;      // BasePart.CurrentPhysicalProperties
};

struct BuiltBody {
    JPH::RefConst<JPH::Shape> shape;  // null if Jolt refused the shape
    float mass = 0;
    JPH::Vec3 centre_of_mass = JPH::Vec3::sZero();  // root space
    JPH::Mat44 inertia = JPH::Mat44::sIdentity();   // about the centre of mass
    // The shapes point at these (see Surface); keep them as long as the shape.
    std::vector<std::unique_ptr<jolt::Surface>> surfaces;
    std::vector<PartReport> reports;  // same order as assembly.parts
};

// Every part in `assembly` must pass is_simulable. `groups` turns each
// part's CollisionGroup name into the id its Surface carries.
BuiltBody build_body(const Assembly& assembly, const CollisionGroups& groups);

}  // namespace goblocks::physics
