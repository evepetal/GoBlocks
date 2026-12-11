// Joints that move: one instance to Jolt constraints. See constraints.hpp
// and docs/design/0013-joints-that-move.md.
#include "constraints.hpp"

#include <algorithm>
#include <cmath>

#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include "engine/geometry/cframe_math.hpp"
#include "jolt_glue.hpp"
#include "limits.hpp"
#include "physics_world.hpp"

namespace goblocks::physics {

namespace {

using jolt::to_jolt;

constexpr float kDegrees = 3.14159265358979f / 180.0f;

// A float property, or NaN when it is missing, so the caller's finite
// check catches both.
float number(const Instance& inst, const char* prop) {
    Value v = inst.get(prop, Access::Engine);
    if (auto* d = std::get_if<double>(&v)) return static_cast<float>(*d);
    return NAN;
}

bool flag(const Instance& inst, const char* prop) {
    Value v = inst.get(prop, Access::Engine);
    auto* b = std::get_if<bool>(&v);
    return b && *b;
}

// An angle in degrees, clamped to the range the reference allows.
float angle(const Instance& inst, const char* prop, float lo = -180, float hi = 180) {
    return std::clamp(number(inst, prop), lo, hi);
}

// A length clamped to [lo, kMaxCoordinate]. NaN stays NaN.
float length(const Instance& inst, const char* prop, float lo = 0) {
    float v = number(inst, prop);
    return std::isnan(v) ? v : std::clamp(v, lo, kMaxCoordinate);
}

JPH::Vec3 axis(const CFrame& c, Vector3 local) { return to_jolt(geometry::rotate(c, local)); }
JPH::RVec3 point(const CFrame& c) { return JPH::RVec3(to_jolt(c.pos)); }

// A distance constraint between the two attachments' points.
JPH::Ref<JPH::Constraint> distance(const CFrame& at0, const CFrame& at1, float lo, float hi, JPH::Body& b0,
                                   JPH::Body& b1) {
    JPH::DistanceConstraintSettings s;
    s.mPoint1 = point(at0);
    s.mPoint2 = point(at1);
    s.mMinDistance = lo;
    s.mMaxDistance = hi;
    return s.Create(b0, b1);
}

JPH::Ref<JPH::Constraint> hinge(const Instance& j, const CFrame& at0, const CFrame& at1, JPH::Body& b0,
                                JPH::Body& b1, float& offset) {
    JPH::HingeConstraintSettings s;
    s.mPoint1 = point(at0);
    s.mPoint2 = point(at1);
    s.mHingeAxis1 = axis(at0, {1, 0, 0});
    s.mHingeAxis2 = axis(at1, {1, 0, 0});
    s.mNormalAxis1 = axis(at0, {0, 1, 0});
    s.mNormalAxis2 = axis(at1, {0, 1, 0});
    if (flag(j, "LimitsEnabled")) {
        float lo = angle(j, "LowerAngle"), hi = angle(j, "UpperAngle");
        if (std::isnan(lo) || std::isnan(hi)) return nullptr;
        hi = std::max(lo, hi);
        // Jolt wants its lower limit at or below 0 and its upper at or
        // above. Turning body 1's zero direction back by the middle of the
        // range puts Jolt's zero there: LowerAngle 20, UpperAngle 70
        // becomes -25..25 and every angle Jolt reports is 45 too small.
        const float mid = (lo + hi) / 2 * kDegrees;
        const JPH::Vec3 n = s.mNormalAxis2, k = s.mHingeAxis2;
        s.mNormalAxis2 = (n * std::cos(-mid) + k.Cross(n) * std::sin(-mid)).Normalized();
        s.mLimitsMin = lo * kDegrees - mid;
        s.mLimitsMax = hi * kDegrees - mid;
        offset = mid;
    }
    return s.Create(b0, b1);
}

JPH::Ref<JPH::Constraint> ball_socket(const Instance& j, const CFrame& at0, const CFrame& at1, JPH::Body& b0,
                                      JPH::Body& b1) {
    const bool cone = flag(j, "LimitsEnabled"), twist = flag(j, "TwistLimitsEnabled");
    const float friction = length(j, "MaxFrictionTorque");
    if (std::isnan(friction)) return nullptr;
    if (!cone && !twist && friction == 0) {
        JPH::PointConstraintSettings s;
        s.mPoint1 = point(at0);
        s.mPoint2 = point(at1);
        return s.Create(b0, b1);
    }
    // The cone's middle is each attachment's X direction.
    JPH::SwingTwistConstraintSettings s;
    s.mPosition1 = point(at0);
    s.mPosition2 = point(at1);
    s.mTwistAxis1 = axis(at0, {1, 0, 0});
    s.mTwistAxis2 = axis(at1, {1, 0, 0});
    s.mPlaneAxis1 = axis(at0, {0, 1, 0});
    s.mPlaneAxis2 = axis(at1, {0, 1, 0});
    const float swing = cone ? angle(j, "UpperAngle", 0, 180) * kDegrees : JPH::JPH_PI;
    float lo = twist ? angle(j, "TwistLowerAngle") : -180, hi = twist ? angle(j, "TwistUpperAngle") : 180;
    if (std::isnan(swing) || std::isnan(lo) || std::isnan(hi)) return nullptr;
    s.mNormalHalfConeAngle = s.mPlaneHalfConeAngle = swing;
    s.mTwistMinAngle = lo * kDegrees;
    s.mTwistMaxAngle = std::max(lo, hi) * kDegrees;
    s.mMaxFrictionTorque = friction;
    return s.Create(b0, b1);
}

float inverse_mass(const JPH::Body& b) {
    return b.IsDynamic() ? b.GetMotionProperties()->GetInverseMass() : 0.0f;
}

// The point `local` (centre-of-mass space) of `b`, in world space.
JPH::RVec3 world_point(const JPH::Body& b, JPH::Vec3 local) { return b.GetCenterOfMassTransform() * local; }

}  // namespace

JointKind joint_kind(const Instance& inst) {
    if (!inst.is_a("Constraint")) return JointKind::None;
    if (inst.is_a("HingeConstraint")) return JointKind::Hinge;
    if (inst.is_a("BallSocketConstraint")) return JointKind::BallSocket;
    if (inst.is_a("RodConstraint")) return JointKind::Rod;
    if (inst.is_a("RopeConstraint")) return JointKind::Rope;
    if (inst.is_a("SpringConstraint")) return JointKind::Spring;
    return JointKind::None;
}

const char* current_property(JointKind kind) {
    switch (kind) {
    case JointKind::Hinge: return "CurrentAngle";
    case JointKind::Rod:
    case JointKind::Rope: return "CurrentDistance";
    case JointKind::Spring: return "CurrentLength";
    default: return nullptr;
    }
}

BuiltJoint build_joint(const Instance& j, JointKind kind, const CFrame& at0, const CFrame& at1, JPH::Body& b0,
                       JPH::Body& b1) {
    BuiltJoint out;
    out.local0 = JPH::Vec3(b0.GetInverseCenterOfMassTransform() * point(at0));
    out.local1 = JPH::Vec3(b1.GetInverseCenterOfMassTransform() * point(at1));
    JPH::Ref<JPH::Constraint> c;
    switch (kind) {
    case JointKind::Hinge: c = hinge(j, at0, at1, b0, b1, out.angle_offset); break;
    case JointKind::BallSocket: c = ball_socket(j, at0, at1, b0, b1); break;
    case JointKind::Rod: {
        // The probe found Length clamped to 0.2 or more on a rod.
        const float len = length(j, "Length", 0.2f);
        if (!std::isnan(len)) c = distance(at0, at1, len, len, b0, b1);
        break;
    }
    case JointKind::Rope: {
        // Slack until taut. shortcut: the winch is stored and ignored until step 3.
        const float len = length(j, "Length");
        if (!std::isnan(len)) c = distance(at0, at1, 0, len, b0, b1);
        break;
    }
    case JointKind::Spring: {
        out.stiffness = length(j, "Stiffness");
        out.damping = length(j, "Damping");
        out.free_length = length(j, "FreeLength", 0.1f);
        const float max_force = number(j, "MaxForce");  // infinity is the default
        out.max_force = std::isnan(max_force) ? NAN : std::max(max_force, 0.0f);
        const bool limits = flag(j, "LimitsEnabled");
        float lo = limits ? length(j, "MinLength") : 0;
        float hi = limits ? length(j, "MaxLength", 0.1f) : 2 * kMaxCoordinate;
        if (std::isnan(out.stiffness) || std::isnan(out.damping) || std::isnan(out.free_length) ||
            std::isnan(out.max_force) || std::isnan(lo) || std::isnan(hi))
            return {};
        // Stiffness x step^2 / mass, where mass is what the spring moves
        // (the two bodies' reduced mass). Past 0.25 a hand-added force
        // can blow up at 240 steps a second (measured in note 0013).
        const float dt = 1.0f / static_cast<float>(PhysicsWorld::kStepsPerSecond);
        const float ratio = out.stiffness * dt * dt * (inverse_mass(b0) + inverse_mass(b1));
        // shortcut: the soft constraint ignores MaxForce; fine while stiff
        // springs are rare, cap it by hand if a place needs both.
        if (ratio > 0.25f) {
            JPH::DistanceConstraintSettings s;
            s.mPoint1 = point(at0);
            s.mPoint2 = point(at1);
            s.mMinDistance = s.mMaxDistance = out.free_length;
            s.mLimitsSpringSettings.mMode = JPH::ESpringMode::StiffnessAndDamping;
            s.mLimitsSpringSettings.mStiffness = out.stiffness;
            s.mLimitsSpringSettings.mDamping = out.damping;
            out.constraints.push_back(s.Create(b0, b1));
            if (limits) out.constraints.push_back(distance(at0, at1, lo, std::max(lo, hi), b0, b1));
        } else {
            out.force_spring = true;
            // Even without limits this distance constraint stays, with
            // ends nothing reaches: it puts both bodies in one Jolt island,
            // so they sleep and wake together.
            out.constraints.push_back(distance(at0, at1, lo, std::max(lo, hi), b0, b1));
        }
        return out;
    }
    case JointKind::None: break;
    }
    if (c) out.constraints.push_back(c);
    return out;
}

void add_spring_force(const BuiltJoint& built, JPH::Body& b0, JPH::Body& b1) {
    const JPH::RVec3 p0 = world_point(b0, built.local0), p1 = world_point(b1, built.local1);
    const JPH::Vec3 gap(p1 - p0);
    const float len = gap.Length();
    if (len < 1e-6f) return;  // no direction to push along
    const JPH::Vec3 dir = gap / len;
    auto velocity_at = [](const JPH::Body& b, JPH::RVec3 p) {
        return b.IsDynamic() ? b.GetPointVelocity(p) : JPH::Vec3::sZero();
    };
    const float lengthening = (velocity_at(b1, p1) - velocity_at(b0, p0)).Dot(dir);
    // Positive pulls the ends together; negative pushes them apart.
    float f = built.stiffness * (len - built.free_length) + built.damping * lengthening;
    f = std::clamp(f, -built.max_force, built.max_force);
    if (b0.IsDynamic()) b0.AddForce(dir * f, p0);
    if (b1.IsDynamic()) b1.AddForce(-dir * f, p1);
}

double current_value(JointKind kind, const BuiltJoint& built, const JPH::Body& b0, const JPH::Body& b1) {
    if (kind == JointKind::Hinge && !built.constraints.empty()) {
        auto* h = static_cast<const JPH::HingeConstraint*>(built.constraints[0].GetPtr());
        float a = (h->GetCurrentAngle() + built.angle_offset) / kDegrees;
        if (a > 180) a -= 360;
        if (a < -180) a += 360;
        return a;
    }
    return JPH::Vec3(world_point(b1, built.local1) - world_point(b0, built.local0)).Length();
}

}  // namespace goblocks::physics
