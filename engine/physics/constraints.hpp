// Joints that move (design note 0013): HingeConstraint,
// BallSocketConstraint, RodConstraint, RopeConstraint, SpringConstraint,
// PrismaticConstraint and RigidConstraint.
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

enum class JointKind { None, Hinge, BallSocket, Rod, Rope, Spring, Prismatic, Rigid };

// Which of the five the instance is; None for any other class.
JointKind joint_kind(const Instance& inst);

// One joint, made into Jolt constraints for two bodies. The caller adds
// every constraint to the PhysicsSystem and removes them before either
// body goes (Jolt does not do that by itself).
struct BuiltJoint {
    std::vector<JPH::Ref<JPH::Constraint>> constraints;
    // A spring too stiff for a hand-added force uses a soft Jolt
    // constraint instead (note 0013, Choices made); otherwise the caller
    // calls add_spring_force() before every step.
    bool force_spring = false;
    // The joint's two ends, each in its body's centre-of-mass space.
    JPH::Vec3 local0 = JPH::Vec3::sZero(), local1 = JPH::Vec3::sZero();
    // The spring's values, clamped to usable ranges. A change to the
    // instance rebuilds the joint, so they never go stale.
    float stiffness = 0, damping = 0, free_length = 1, max_force = 0;
    // Hinge or slider with limits: Jolt measures from a zero this far
    // (radians or studs) from the attachments' own zero, see build_joint.
    float zero_offset = 0;
    // A servo (ActuatorType Servo): before every step drive_servo() sets
    // the motor's speed toward `target`, in Jolt's measure (radians or
    // studs), at most `speed`, `gain` per unit of distance left.
    bool servo = false;
    float target = 0, speed = 0, gain = 0;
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

// Sets a servo's motor speed for the coming step. Called from the same
// step listener as add_spring_force.
void drive_servo(JointKind kind, BuiltJoint& built);

// The value scripts read as CurrentAngle (degrees), CurrentDistance or
// CurrentLength or CurrentPosition, for a joint that has been built.
double current_value(JointKind kind, const BuiltJoint& built, const JPH::Body& body0, const JPH::Body& body1);

// The property current_value() fills, or nullptr (ball socket, rigid).
const char* current_property(JointKind kind);

}  // namespace goblocks::physics
