// Collision shapes for single parts, in Jolt form. Internal to
// engine/physics: only physics_world.cpp includes this.
#pragma once

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>

#include "engine/core/instance.hpp"

namespace goblocks::physics {

// A part's collision shape in the part's own space (origin at the part's
// CFrame), plus the extra rotation it needs there. Jolt's cylinder runs
// along Y while a part's runs along X, so a cylinder comes back with a
// quarter turn; every other shape comes back with the identity rotation.
struct PartShape {
    JPH::RefConst<JPH::Shape> shape;
    JPH::Quat rotation = JPH::Quat::sIdentity();
};

// Shapes follow the agreed part-shape rules (see the solid-modelling notes):
//   Block, TrussPart, anything unknown: a box of Size
//   Ball: sphere, diameter = smallest Size axis
//   Cylinder: along X, length Size.X, diameter = min(Size.Y, Size.Z)
//   WedgePart / Part.Shape Wedge: full height at +Z, sloping down to the
//     bottom front edge at -Z
//   CornerWedgePart / Shape CornerWedge: pyramid with its tip at (+X,+Y,-Z)
//   PartOperation (unions, intersections, negated parts): by
//     CollisionFidelity, from the operation's geometry (part_shapes.cpp,
//     operation_shape). Default and Precise give a compound of convex
//     hulls; every leaf of it needs the part's Surface (body_builder).
PartShape make_part_shape(const Instance& part);

}  // namespace goblocks::physics
