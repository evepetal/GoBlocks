// Jolt glue for PhysicsWorld: process-wide setup, collision layers, the
// per-part contact rules (CanCollide, friction, elasticity) and conversions
// between GoBlocks and Jolt types. Internal to engine/physics.
#pragma once

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>
#include <utility>

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/SimShapeFilter.h>
#include <Jolt/RegisterTypes.h>

#include "engine/core/collision_groups.hpp"
#include "engine/core/instance.hpp"
#include "engine/core/value.hpp"
#include "materials.hpp"

namespace goblocks::physics::jolt {

// ---------------------------------------------------------------- Jolt setup

#ifdef JPH_ENABLE_ASSERTS
// Jolt's assert hook. Jolt asserts "No jobs available!" when its job free
// list is briefly empty, which happens when the CPU is busy and worker
// threads are slow to hand jobs back; JobSystemThreadPool::AllocateJob then
// sleeps 100 microseconds and tries again. That is a slowdown, not a bug, so
// we let it retry instead of stopping the program (it made the physics test
// fail when other tests ran at the same time). Every other assert is printed
// and still stops in the debugger.
inline bool on_jolt_assert(const char* expression, const char* message, const char* file, JPH::uint line) {
    if (message != nullptr && std::strcmp(message, "No jobs available!") == 0) return false;
    std::fprintf(stderr, "Jolt assert failed at %s:%u: %s %s\n", file, line, expression,
                 message != nullptr ? message : "");
    return true;
}
#endif

// Jolt's allocator, factory and type registry are process-wide. Set them up
// once and leave them for the life of the process: several worlds (an edit
// place and a play session) can share them.
inline void init_jolt_once() {
    static std::once_flag once;
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
#ifdef JPH_ENABLE_ASSERTS
        JPH::AssertFailed = on_jolt_assert;
#endif
    });
}

// Two object layers: anchored assemblies never move, so they never need to
// be tested against each other.
namespace layers {
constexpr JPH::ObjectLayer kStatic = 0;
constexpr JPH::ObjectLayer kMoving = 1;
constexpr JPH::BroadPhaseLayer kBroadStatic(0);
constexpr JPH::BroadPhaseLayer kBroadMoving(1);
}  // namespace layers

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return layer == layers::kStatic ? layers::kBroadStatic : layers::kBroadMoving;
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        return layer == layers::kBroadStatic ? "static" : "moving";
    }
#endif
};

class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broad) const override {
        return layer == layers::kMoving || broad == layers::kBroadMoving;
    }
};

class ObjectVsObject final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        return a == layers::kMoving || b == layers::kMoving;
    }
};

// What a part's collision shape carries for the contact rules below. Jolt
// hands shapes a 64-bit user value; we store a pointer to one of these. The
// body that owns the shape owns the Surface, so it lives exactly as long.
struct Surface {
    PhysicalProperties props;
    bool can_collide = true;
    bool can_touch = true;
    int group = 0;             // collision group id (CollisionGroups)
    Instance* part = nullptr;  // for touch events; never dereferenced off the main thread
};

inline const Surface* surface_of(const JPH::Body& body, const JPH::SubShapeID& id) {
    return reinterpret_cast<const Surface*>(body.GetShape()->GetSubShapeUserData(id));
}

// Two parts that touch, the lower address first, so (a, b) and (b, a) are
// one key.
using PartPair = std::pair<Instance*, Instance*>;
inline PartPair part_pair(Instance* a, Instance* b) { return a < b ? PartPair{a, b} : PartPair{b, a}; }

// The place-wide part of the contact rules: which collision groups
// collide, and Workspace.TouchesUseCollisionGroups. Changed only between
// updates (the world rebuilds bodies after a change), so Jolt's worker
// threads read it without a lock.
struct ContactRules {
    std::array<uint32_t, CollisionGroups::kMax> masks;
    bool touches_use_groups = false;
    // Pairs of parts that a NoCollisionConstraint keeps from colliding.
    // shortcut: they still report touches; unverified against the reference.
    std::set<PartPair> apart;

    ContactRules() { masks.fill(~0u); }
    void set(const CollisionGroups& groups, bool use_groups) {
        masks.fill(~0u);
        for (const CollisionGroup& g : groups.groups()) masks[g.id] = g.mask;
        touches_use_groups = use_groups;
    }

    // Two touching parts push apart when both have CanCollide and their
    // groups collide. They report a touch (Touched, TouchEnded) when both
    // have CanTouch and, if TouchesUseCollisionGroups is on, their groups
    // collide. Needing CanTouch on both is our reading of the docs.
    bool collide(const Surface& a, const Surface& b) const {
        return a.can_collide && b.can_collide && groups_collide(a, b) &&
               (apart.empty() || !apart.count(part_pair(a.part, b.part)));
    }
    bool touch(const Surface& a, const Surface& b) const {
        return a.can_touch && b.can_touch && (!touches_use_groups || groups_collide(a, b));
    }

private:
    bool groups_collide(const Surface& a, const Surface& b) const { return (masks[a.group] >> b.group) & 1u; }
};

// CanCollide is per part, but a welded assembly is one Jolt body, so the
// broad body-vs-body filters cannot see it. This filter runs per shape
// during the simulation and drops contacts between parts that neither
// collide nor touch. Shapes with no Surface (compound wrappers) always pass.
class CanCollideFilter final : public JPH::SimShapeFilter {
public:
    explicit CanCollideFilter(const ContactRules& rules) : rules_(rules) {}
    bool ShouldCollide(const JPH::Body&, const JPH::Shape* shape1, const JPH::SubShapeID&,
                       const JPH::Body&, const JPH::Shape* shape2, const JPH::SubShapeID&) const override {
        auto* a = reinterpret_cast<const Surface*>(shape1->GetUserData());
        auto* b = reinterpret_cast<const Surface*>(shape2->GetUserData());
        return !a || !b || rules_.collide(*a, *b) || rules_.touch(*a, *b);
    }

private:
    const ContactRules& rules_;
};

// Turns contacts that only touch into sensor contacts (reported, nothing
// pushed apart) and counts the touching contacts of each pair of parts.
// Jolt calls it from its worker threads during an update, so everything it
// records is behind `mutex`; the world reads it after the update.
class TouchListener final : public JPH::ContactListener {
public:
    explicit TouchListener(const ContactRules& rules) : rules_(rules) {}

    void OnContactAdded(const JPH::Body& b1, const JPH::Body& b2, const JPH::ContactManifold& m,
                        JPH::ContactSettings& settings) override {
        const Surface* a = surface_of(b1, m.mSubShapeID1);
        const Surface* b = surface_of(b2, m.mSubShapeID2);
        if (!a || !b) return;
        if (!rules_.collide(*a, *b)) settings.mIsSensor = true;
        if (!rules_.touch(*a, *b)) return;
        PartPair key = part_pair(a->part, b->part);
        std::lock_guard lock(mutex);
        contacts[JPH::SubShapeIDPair(b1.GetID(), m.mSubShapeID1, b2.GetID(), m.mSubShapeID2)] = key;
        if (counts[key]++ == 0) began.insert(key);
    }

    // Jolt starts each frame's settings afresh, so the sensor flag is set
    // again for every contact that lasts.
    void OnContactPersisted(const JPH::Body& b1, const JPH::Body& b2, const JPH::ContactManifold& m,
                            JPH::ContactSettings& settings) override {
        const Surface* a = surface_of(b1, m.mSubShapeID1);
        const Surface* b = surface_of(b2, m.mSubShapeID2);
        if (a && b && !rules_.collide(*a, *b)) settings.mIsSensor = true;
    }

    // Also called, during the next update, for contacts of a body that was
    // removed, so the parts' Surfaces may be gone: only the keys are used.
    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override {
        std::lock_guard lock(mutex);
        auto it = contacts.find(pair);
        if (it == contacts.end()) return;
        auto c = counts.find(it->second);
        if (--c->second == 0) counts.erase(c);
        contacts.erase(it);
    }

    struct PairHash {
        size_t operator()(const JPH::SubShapeIDPair& p) const { return p.GetHash(); }
    };
    std::mutex mutex;
    std::unordered_map<JPH::SubShapeIDPair, PartPair, PairHash> contacts;
    std::map<PartPair, int> counts;  // touching contacts per pair
    std::set<PartPair> began;        // pairs whose count rose from zero since last read

private:
    const ContactRules& rules_;
};

// Friction and bounciness of a contact come from the two parts touching,
// not from the bodies, so look the parts up through the sub-shape ids.
inline float combine_friction(const JPH::Body& b1, const JPH::SubShapeID& s1, const JPH::Body& b2,
                       const JPH::SubShapeID& s2) {
    const Surface* a = surface_of(b1, s1);
    const Surface* b = surface_of(b2, s2);
    if (!a || !b) return 0.3f;
    return combine(a->props.friction, a->props.friction_weight, b->props.friction, b->props.friction_weight);
}

inline float combine_elasticity(const JPH::Body& b1, const JPH::SubShapeID& s1, const JPH::Body& b2,
                         const JPH::SubShapeID& s2) {
    const Surface* a = surface_of(b1, s1);
    const Surface* b = surface_of(b2, s2);
    if (!a || !b) return 0.5f;
    return combine(a->props.elasticity, a->props.elasticity_weight, b->props.elasticity,
                   b->props.elasticity_weight);
}

// ---------------------------------------------------------------- conversions

inline JPH::Vec3 to_jolt(const Vector3& v) { return {v.x, v.y, v.z}; }
inline Vector3 from_jolt(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }

inline JPH::Quat rotation_to_jolt(const CFrame& c) {
    const auto& r = c.rot;  // row-major; columns are right, up, back
    JPH::Mat44 m(JPH::Vec4(r[0], r[3], r[6], 0), JPH::Vec4(r[1], r[4], r[7], 0),
                 JPH::Vec4(r[2], r[5], r[8], 0), JPH::Vec4(0, 0, 0, 1));
    JPH::Quat q = m.GetQuaternion();
    // A script can write a zero or skewed rotation; fall back to none
    // rather than hand Jolt a non-unit quaternion.
    float len = q.Length();
    if (!std::isfinite(len) || len < 1e-6f) return JPH::Quat::sIdentity();
    return q / len;
}

inline CFrame cframe_from_jolt(JPH::Vec3Arg pos, JPH::QuatArg rot) {
    JPH::Mat44 m = JPH::Mat44::sRotation(rot);
    CFrame c;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) c.rot[row * 3 + col] = m(row, col);
    c.pos = from_jolt(pos);
    return c;
}

}  // namespace goblocks::physics::jolt
