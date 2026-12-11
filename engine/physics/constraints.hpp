// Joints that move (design note 0013): HingeConstraint,
// BallSocketConstraint, RodConstraint, RopeConstraint and SpringConstraint.
// Each ties two separate bodies with Jolt constraints instead of merging
// them into one body as a weld does. This file only turns one joint's
// properties into Jolt objects and works out the spring's force; when they
// are made, kept and dropped is physics_world.cpp's job.
#pragma once

#include <vector>

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Constraints/Constraint.h>

#include "engine/core/instance.hpp"

namespace goblocks::physics {

enum class JointKind { None, Hinge, BallSocket, Rod, Rope, Spring };

// Which of the five the instance is; None for any other class.
JointKind joint_kind(const Instance& inst);

// One joint, made into Jolt constraints for two bodies. The caller adds
// every constraint to the PhysicsSystem and removes them before either
// body goes (Jolt does not do that by itself).
struct BuiltJoint {
    std::vector<JPH::Ref<JPH::Constraint>> constraints;
    // A spring too stiff for a hand-added force uses a soft Jolt
    // constraint instead (note 0013, Choices made); otherwise the caller
    // adds spring_force() before every step.
    bool force_spring = false;
    // The joint's two ends, each in its body's centre-of-mass space.
    JPH::Vec3 local0 = JPH::Vec3::sZero(), local1 = JPH::Vec3::sZero();
    // The spring's values, clamped to usable ranges. A change to the
    // instance rebuilds the joint, so they never go stale.
    float stiffness = 0, damping = 0, free_length = 1, max_force = 0;
    // Hinge with limits: Jolt measures from a zero turned this far
    // (radians) from the attachments' own zero, see build_joint.
    float angle_offset = 0;
};

// `at0` and `at1` are the two attachments in world space. `body0` and
// `body1` must be the bodies holding them, at their current poses. The
// result is empty if a value is not usable (not finite).
BuiltJoint build_joint(const Instance& joint, JointKind kind, const CFrame& at0, const CFrame& at1,
                       JPH::Body& body0, JPH::Body& body1);

// Adds the spring's pull (or push) to both bodies for the coming step.
// Called from a Jolt step listener, so it reads no instance and touches
// only the two bodies it is given.
void add_spring_force(const BuiltJoint& built, JPH::Body& body0, JPH::Body& body1);

// The value scripts read as CurrentAngle (degrees), CurrentDistance or
// CurrentLength, for a joint that has been built.
double current_value(JointKind kind, const BuiltJoint& built, const JPH::Body& body0, const JPH::Body& body1);

// The property current_value() fills, or nullptr (ball socket).
const char* current_property(JointKind kind);

}  // namespace goblocks::physics
