// PhysicsWorld on Jolt. Reading order: small helpers, then the Impl
// (watching the tree, joints, regrouping parts into bodies, applying
// edits, simulating, writing results back), then the public methods.
// Jolt setup and contact rules live in jolt_glue.hpp, shapes and mass in
// body_builder.cpp.
#include "physics_world.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/PhysicsStepListener.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include "assemblies.hpp"
#include "body_builder.hpp"
#include "constraints.hpp"
#include "engine/geometry/cframe_math.hpp"
#include "jolt_glue.hpp"
#include "limits.hpp"

namespace goblocks::physics {

namespace {

using namespace jolt;

template <class T>
T get_or(const Instance& inst, const char* prop, T fallback) {
    Value v = inst.get(prop, Access::Engine);
    if (auto* x = std::get_if<T>(&v)) return *x;
    return fallback;
}

bool is_identity(const CFrame& c) {
    static const CFrame identity;
    return c.pos.x == 0 && c.pos.y == 0 && c.pos.z == 0 && c.rot == identity.rot;
}

bool is_joint(const Instance& i) { return i.is_a("JointInstance") || i.is_a("WeldConstraint"); }

// Properties that change a part's shape, mass or contact rules: the body
// holding it has to be rebuilt.
bool rebuilds_body(const std::string& prop) {
    static const std::unordered_set<std::string> props = {
        "Size", "Shape", "Anchored", "CanCollide", "CanTouch", "CollisionGroup", "Massless",
        "CustomPhysicalProperties", "Material", "RootPriority", "CollisionFidelity", "MeshId"};
    return props.count(prop) != 0;
}

bool changes_joint(const std::string& prop) {
    return prop == "Part0" || prop == "Part1" || prop == "Enabled" || prop == "C0" || prop == "C1";
}

// Properties of a joint that moves that physics never reads: changing one
// must not rebuild the joint (the Current values are its own writes).
bool joint_looks_only(const std::string& prop) {
    static const std::unordered_set<std::string> props = {
        "Name", "Archivable", "Tags", "Active", "Visible", "Color", "Radius", "Thickness", "Coils",
        "CurrentAngle", "CurrentDistance", "CurrentLength"};
    return props.count(prop) != 0;
}

}  // namespace

// ---------------------------------------------------------------- Impl

struct PhysicsWorld::Impl {
    // One Jolt body: one assembly.
    struct BodyRecord {
        JPH::BodyID id;  // invalid if Jolt refused it (body limit, bad shape)
        Assembly assembly;
        BuiltBody built;
        bool awake_last_step = false;
        bool needs_write = true;  // derived properties not written yet
        // Animation: a Motor6D in this assembly changed its Transform, so
        // the parts' places within the body must be worked out again
        // (posed_offsets). `pose` holds them while any joint is turned.
        bool pose_dirty = true;
        bool posed = false;
        std::vector<CFrame> pose;
        // Joints that move with a Jolt constraint on this body. They must
        // go before the body does (destroy_body).
        std::unordered_set<Instance*> moving_joints;
    };

    // A joint that moves (HingeConstraint and the rest, note 0013): the
    // two bodies it ties and the Jolt constraints doing it. Remade from
    // scratch whenever it is dirty.
    struct MovingJointState {
        JointKind kind = JointKind::None;
        Instance* attachment0 = nullptr;
        Instance* attachment1 = nullptr;
        Instance* part0 = nullptr;  // the attachments' parents when last made
        Instance* part1 = nullptr;
        BodyRecord* body0 = nullptr;  // set while active
        BodyRecord* body1 = nullptr;
        BuiltJoint built;
        bool active = false;
    };

    // Before every 240 Hz step, adds each force spring's pull and sets
    // each servo's speed. Jolt calls it from inside Update, while the main
    // thread waits, so it may read the world's maps; it touches only the
    // joints' own bodies and constraints.
    struct DriveListener : JPH::PhysicsStepListener {
        Impl* impl = nullptr;
        void OnStep(const JPH::PhysicsStepListenerContext& context) override {
            const JPH::BodyLockInterfaceNoLock& lock = context.mPhysicsSystem->GetBodyLockInterfaceNoLock();
            for (Instance* joint : impl->driven) {
                MovingJointState& s = impl->moving_states.at(joint);
                JPH::Body* b0 = lock.TryGetBody(s.body0->id);
                JPH::Body* b1 = lock.TryGetBody(s.body1->id);
                // The joint puts both bodies in one island, so asleep
                // means both are.
                if (!b0 || !b1 || !(b0->IsActive() || b1->IsActive())) continue;
                if (s.built.force_spring) add_spring_force(s.built, *b0, *b1);
                drive_servo(s.kind, s.built);
            }
        }
    };

    struct Watched {
        std::shared_ptr<Instance> keep;  // a part may not vanish while we hold its body
        std::vector<Connection> connections;
        uint64_t order = 0;  // when it was found: keeps grouping stable
    };

    // What a joint last contributed. Recomputed only when it is dirty.
    struct JointState {
        Instance* part0 = nullptr;
        Instance* part1 = nullptr;
        bool active = false;
        CFrame offset;  // part1 in part0's space
    };

    // The write in progress, so its own Changed echo is ignored while any
    // other change a handler makes meanwhile is still seen.
    struct Echo {
        Instance* inst = nullptr;
        const char* prop = nullptr;
        const Value* value = nullptr;
    };

    static constexpr JPH::uint kMaxBodies = 65536;

    explicit Impl(std::shared_ptr<Instance> ws) : workspace(std::move(ws)) {
        init_jolt_once();
        // Scratch memory for each update. Big scenes that outgrow it fall back
        // to malloc instead of failing.
        temp = std::make_unique<JPH::TempAllocatorImplWithMallocFallback>(16 * 1024 * 1024);
        unsigned hw = std::max(1u, std::thread::hardware_concurrency());
        int threads = static_cast<int>(std::min(hw - 1, 4u));
        jobs = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threads);
        // Limits: bodies (one per assembly, so per anchored part too), body
        // mutexes (0 = Jolt's default), body pairs, contact constraints.
        system.Init(kMaxBodies, 0, 65536, 20480, broad_layers, object_vs_broad, object_vs_object);
        system.SetSimShapeFilter(&can_collide_filter);
        system.SetContactListener(&touch_listener);
        update_rules();
        system.SetCombineFriction(combine_friction);
        system.SetCombineRestitution(combine_elasticity);

        // Sleep at the speed Roblox's sleep system uses (0.33 studs/s,
        // see the project research notes) rather than Jolt's metre default.
        JPH::PhysicsSettings settings = system.GetPhysicsSettings();
        settings.mPointVelocitySleepThreshold = 0.33f;
        system.SetPhysicsSettings(settings);
        update_gravity();
        drive_listener.impl = this;
        system.AddStepListener(&drive_listener);
        watch(*workspace);
    }

    ~Impl() {
        running = false;  // nothing left to wake while tearing down
        for (auto& [ptr, record] : bodies) destroy_body(*record);
        for (auto& [inst, w] : watched)
            for (auto& c : w.connections) c.disconnect();
    }

    // ---- watching the tree ----

    bool in_workspace(const Instance* inst) const {
        for (const Instance* a = inst; a; a = a->parent())
            if (a == workspace.get()) return true;
        return false;
    }

    void watch(Instance& inst) {
        if (watched.count(&inst)) return;
        Watched& w = watched[&inst];
        w.keep = inst.shared_from_this();
        w.order = next_order++;
        Instance* self = &inst;
        w.connections.push_back(inst.child_added().connect([this](Instance* child) {
            if (in_workspace(child)) watch(*child);
        }));
        w.connections.push_back(inst.changed().connect([this, self](const std::string& prop) {
            on_changed(*self, prop);
        }));
        if (inst.is_a("BasePart")) {
            part_set.insert(&inst);
            seeds.insert(&inst);
            mark_joints_of(&inst);
        }
        if (is_joint(inst)) dirty_joints.insert(&inst);
        if (joint_kind(inst) != JointKind::None) dirty_moving.insert(&inst);
        if (inst.is_a("NoCollisionConstraint")) dirty_apart.insert(&inst);
        mark_moving_joints_of(&inst);  // an attachment arriving
        for (const auto& child : inst.children()) watch(*child);
    }

    void unwatch(Instance& inst) {
        for (const auto& child : inst.children()) unwatch(*child);
        auto it = watched.find(&inst);
        if (it == watched.end()) return;
        for (auto& c : it->second.connections) c.disconnect();
        if (part_set.erase(&inst)) {
            // Its body's other parts regroup without it.
            // Its body is retired; the body's other parts regroup without it.
            if (auto b = body_of.find(&inst); b != body_of.end()) {
                retired.insert(b->second);
                body_of.erase(b);
            }
            seeds.erase(&inst);
            mark_joints_of(&inst);
            // A pair kept apart forgets the part, so a new part at the
            // same address is not kept apart by mistake.
            for (auto& [c, pair] : apart_of)
                if (pair.first == &inst || pair.second == &inst) dirty_apart.insert(c);
            pending_moves.erase(&inst);
            pending_linear.erase(&inst);
            pending_angular.erase(&inst);
        }
        if (is_joint(inst)) dirty_joints.insert(&inst);  // processed as removed
        if (moving_states.count(&inst)) dirty_moving.insert(&inst);
        if (apart_of.count(&inst)) dirty_apart.insert(&inst);
        mark_moving_joints_of(&inst);  // an attachment leaving
        watched.erase(it);  // last: may release the instance
    }

    // The part needs regrouping: its body is rebuilt at the next sync.
    void mark_stale(Instance* part) { seeds.insert(part); }

    // Joints that name this part must be looked at again.
    void mark_joints_of(Instance* part) {
        auto it = joints_of_part.find(part);
        if (it == joints_of_part.end()) return;
        for (Instance* j : it->second) dirty_joints.insert(j);
    }

    // Joints that move and use this attachment, or an attachment on this
    // part, must be remade.
    void mark_moving_joints_of(Instance* inst) {
        auto it = moving_of.find(inst);
        if (it == moving_of.end()) return;
        for (Instance* j : it->second) dirty_moving.insert(j);
    }

    void on_changed(Instance& inst, const std::string& prop) {
        if (echo.inst == &inst && prop == echo.prop &&
            values_equal(inst.get(prop, Access::Engine), *echo.value))
            return;  // our own write-back
        // An attachment moving or changing parent moves its joints' ends.
        // (A part's changes reach its joints through its body: a rebuilt
        // body remakes them, and a moved one carries them along.)
        if (prop != "Name" && !part_set.count(&inst)) mark_moving_joints_of(&inst);
        if (prop == "Parent") {
            if (!in_workspace(&inst)) unwatch(inst);
            return;
        }
        if (&inst == workspace.get() && prop == "Gravity") {
            update_gravity();
            return;
        }
        if (&inst == workspace.get() && (prop == "CollisionGroups" || prop == "TouchesUseCollisionGroups")) {
            update_rules();
            // Every Surface may carry a different group id now, and new
            // bodies make Jolt filter their contacts afresh.
            for (Instance* p : part_set) mark_stale(p);
            return;
        }
        // Parts first: a moving part reports several changes a frame, and
        // asking a part whether it is a joint walks its class chain twice.
        // (No class is both, so the order does not change the answer.)
        bool is_part = part_set.count(&inst) != 0;
        if (!is_part && is_joint(inst)) {
            if (prop == "Transform") {
                // An animation turned a Motor6D: its parts move within their
                // body. The body itself (shape, mass) keeps the rest pose.
                if (auto s = joint_states.find(&inst); s != joint_states.end())
                    for (Instance* p : {s->second.part0, s->second.part1})
                        if (auto b = body_of.find(p); b != body_of.end()) b->second->pose_dirty = true;
                return;
            }
            if (changes_joint(prop)) {
                weld_offsets.erase(&inst);  // a changed weld recaptures its offset
                dirty_joints.insert(&inst);
            }
            return;
        }
        if (!is_part) {
            if (!joint_looks_only(prop) && moving_states.count(&inst)) dirty_moving.insert(&inst);
            if (changes_joint(prop) && inst.is_a("NoCollisionConstraint")) dirty_apart.insert(&inst);
            return;
        }
        if (prop == "Position" || prop == "Orientation") {
            // Nothing to do: these two always arrive with a CFrame change,
            // which is the one handled below. Every pose the simulation
            // writes reports them, so they return before the lookups.
        } else if (rebuilds_body(prop)) {
            mark_stale(&inst);
        } else if (prop == "AssemblyMass" || prop == "AssemblyRootPart") {
            // Something other than this world changed a value that the
            // simulation no longer rewrites every frame (see
            // write_assembly_properties). Write the true value back at the
            // next sync.
            if (auto b = body_of.find(&inst); b != body_of.end()) b->second->needs_write = true;
        } else if (prop == "CFrame") {
            if (running) {
                pending_moves[&inst] = get_or<CFrame>(inst, "CFrame", {});
            } else {
                // Edit mode: only this part moves, and WeldConstraints
                // touching it take the new offset.
                mark_stale(&inst);
                mark_joints_of(&inst);
            }
        } else if (prop == "AssemblyLinearVelocity") {
            pending_linear[&inst] = get_or<Vector3>(inst, prop.c_str(), {});
        } else if (prop == "AssemblyAngularVelocity") {
            pending_angular[&inst] = get_or<Vector3>(inst, prop.c_str(), {});
        }
    }

    void update_gravity() {
        double g = get_or<double>(*workspace, "Gravity", 196.2);
        if (!std::isfinite(g)) return;  // keep the last usable value
        g = std::clamp(g, -double(kMaxGravity), double(kMaxGravity));
        system.SetGravity(JPH::Vec3(0, -static_cast<float>(g), 0));
        // Gravity changes wake every assembly, as they do in Roblox. Every
        // unanchored body wakes anyway, so no neighbour search is needed
        // (a box query per body is slow in a place with thousands of parts).
        if (!running) return;
        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (auto& [ptr, record] : bodies)
            if (!record->assembly.anchored && !record->id.IsInvalid()) bi.ActivateBody(record->id);
    }

    void update_rules() {
        groups = CollisionGroups::parse(get_or<std::string>(*workspace, "CollisionGroups", ""));
        rules.set(groups, get_or<bool>(*workspace, "TouchesUseCollisionGroups", false));
    }

    // ---- sleep ----
    // Jolt puts resting bodies to sleep by itself, island by island, once
    // every point of a body has moved slower than mPointVelocitySleepThreshold
    // for mTimeBeforeSleep (set in the constructor). It also wakes bodies
    // when an awake body touches them. What it does not do is wake bodies
    // resting against one that is moved by hand, rebuilt or removed, so
    // every such path calls one of these two. Edit mode never wakes
    // anything: bodies there exist only for derived properties.

    // Wakes an assembly and whatever rests against it.
    void wake(BodyRecord& r) {
        if (!running || r.id.IsInvalid()) return;
        JPH::BodyInterface& bi = system.GetBodyInterface();
        if (!r.assembly.anchored) bi.ActivateBody(r.id);
        wake_around(bi.GetTransformedShape(r.id).GetWorldSpaceBounds());
    }

    // Wakes every body overlapping `box`, grown a little so bodies resting
    // exactly on its faces count.
    void wake_around(JPH::AABox box) {
        if (!running) return;
        box.ExpandBy(JPH::Vec3::sReplicate(0.1f));
        system.GetBodyInterface().ActivateBodiesInAABox(box, {}, {});
    }

    // ---- joints ----

    bool usable_part(Instance* p) const { return p && part_set.count(p) && is_simulable(*p); }

    // Brings dirty joints up to date: which parts they link, at what offset,
    // and whether they are active. Parts on either side of a change regroup.
    void process_joints() {
        std::unordered_set<Instance*> work;
        work.swap(dirty_joints);
        for (Instance* joint : work) {
            JointState& state = joint_states[joint];
            bool was_active = state.active;
            for (Instance* p : {state.part0, state.part1}) {
                if (!p) continue;
                if (was_active) seeds.insert(p);
                if (auto it = joints_of_part.find(p); it != joints_of_part.end()) {
                    it->second.erase(joint);
                    if (it->second.empty()) joints_of_part.erase(it);
                }
            }
            if (!watched.count(joint)) {  // left the place
                joint_states.erase(joint);
                weld_offsets.erase(joint);
                continue;
            }
            JointState next;
            next.part0 = ref_target(get_or<InstanceRef>(*joint, "Part0", {}));
            next.part1 = ref_target(get_or<InstanceRef>(*joint, "Part1", {}));
            for (Instance* p : {next.part0, next.part1})
                if (p) joints_of_part[p].insert(joint);
            next.active = get_or<bool>(*joint, "Enabled", true) && next.part0 != next.part1 &&
                          usable_part(next.part0) && usable_part(next.part1);
            if (next.active) {
                if (joint->is_a("JointInstance")) {
                    // Part1 = Part0 * C0 * C1:Inverse()
                    next.offset = geometry::multiply(get_or<CFrame>(*joint, "C0", {}), geometry::inverse(get_or<CFrame>(*joint, "C1", {})));
                } else {
                    // WeldConstraint: the offset the parts have now. In run
                    // mode it is captured once, when the weld becomes active.
                    CFrame now = geometry::multiply(geometry::inverse(get_or<CFrame>(*next.part0, "CFrame", {})),
                                     get_or<CFrame>(*next.part1, "CFrame", {}));
                    next.offset = running ? weld_offsets.try_emplace(joint, now).first->second : now;
                }
                next.active = is_finite(next.offset) && within_world(next.offset.pos);
            }
            if (!next.active) weld_offsets.erase(joint);
            if (next.active) {
                seeds.insert(next.part0);
                seeds.insert(next.part1);
            }
            state = next;
            active_writes.insert(joint);
        }
    }

    // ---- joints that move ----

    // Takes a joint's Jolt constraints out and forgets its bodies. Its
    // state stays, inactive, until process_moving_joints remakes it.
    void drop_moving_joint(Instance* joint) {
        auto it = moving_states.find(joint);
        if (it == moving_states.end()) return;
        MovingJointState& s = it->second;
        for (auto& c : s.built.constraints) system.RemoveConstraint(c.GetPtr());
        s.built = {};
        driven.erase(joint);
        for (BodyRecord* b : {s.body0, s.body1})
            if (b) {
                b->moving_joints.erase(joint);
                wake(*b);  // what hung from it falls
            }
        s.body0 = s.body1 = nullptr;
        s.active = false;
    }

    // The attachment's place in world space, from its body's current pose
    // (in edit mode that is the root part's CFrame). Null if unusable.
    // shortcut: uses the rest pose of an animated assembly; joints on
    // animated limbs would want the posed offset.
    BodyRecord* attachment_end(Instance* attachment, CFrame& world) {
        if (!attachment || !watched.count(attachment) || !attachment->is_a("Attachment")) return nullptr;
        Instance* part = attachment->parent();
        auto b = body_of.find(part);
        if (!usable_part(part) || b == body_of.end() || b->second->id.IsInvalid()) return nullptr;
        BodyRecord& r = *b->second;
        const CFrame local = get_or<CFrame>(*attachment, "CFrame", {});
        if (!is_finite(local)) return nullptr;
        size_t i = std::find(r.assembly.parts.begin(), r.assembly.parts.end(), part) - r.assembly.parts.begin();
        JPH::RVec3 pos;
        JPH::Quat rot;
        system.GetBodyInterface().GetPositionAndRotation(r.id, pos, rot);
        world = geometry::multiply(geometry::multiply(cframe_from_jolt(pos, rot), r.assembly.offsets[i]), local);
        return within_world(world.pos) ? &r : nullptr;
    }

    // Remakes every dirty joint that moves. Runs after regroup(), so the
    // bodies are final. A joint is active when it is Enabled, both
    // attachments sit on usable parts in different bodies, at least one
    // body is not anchored and every value is usable.
    void process_moving_joints() {
        std::unordered_set<Instance*> work;
        work.swap(dirty_moving);
        for (Instance* joint : work) {
            drop_moving_joint(joint);
            auto it = moving_states.find(joint);
            if (it != moving_states.end()) {
                const MovingJointState& old = it->second;
                for (Instance* a : {old.attachment0, old.attachment1, old.part0, old.part1})
                    if (auto m = moving_of.find(a); m != moving_of.end()) {
                        m->second.erase(joint);
                        if (m->second.empty()) moving_of.erase(m);
                    }
            }
            if (!watched.count(joint)) {  // left the place
                if (it != moving_states.end()) moving_states.erase(it);
                continue;
            }
            MovingJointState& s = moving_states[joint];
            s.kind = joint_kind(*joint);
            s.attachment0 = ref_target(get_or<InstanceRef>(*joint, "Attachment0", {}));
            s.attachment1 = ref_target(get_or<InstanceRef>(*joint, "Attachment1", {}));
            s.part0 = s.attachment0 ? s.attachment0->parent() : nullptr;
            s.part1 = s.attachment1 ? s.attachment1->parent() : nullptr;
            for (Instance* a : {s.attachment0, s.attachment1, s.part0, s.part1})
                if (a) moving_of[a].insert(joint);
            moving_writes.insert(joint);
            CFrame at0, at1;
            BodyRecord* r0 = attachment_end(s.attachment0, at0);
            BodyRecord* r1 = attachment_end(s.attachment1, at1);
            if (!get_or<bool>(*joint, "Enabled", true) || !r0 || !r1 || r0 == r1 ||
                (r0->assembly.anchored && r1->assembly.anchored))
                continue;
            const JPH::BodyLockInterfaceNoLock& lock = system.GetBodyLockInterfaceNoLock();
            JPH::Body* b0 = lock.TryGetBody(r0->id);
            JPH::Body* b1 = lock.TryGetBody(r1->id);
            if (!b0 || !b1) continue;
            s.built = build_joint(*joint, s.kind, at0, at1, *b0, *b1);
            if (s.built.constraints.empty()) continue;
            for (auto& c : s.built.constraints) system.AddConstraint(c.GetPtr());
            if (s.built.force_spring || s.built.servo) driven.insert(joint);
            s.body0 = r0;
            s.body1 = r1;
            s.active = true;
            r0->moving_joints.insert(joint);
            r1->moving_joints.insert(joint);
            wake(*r0);
            wake(*r1);
        }
    }

    // Writes a joint's Active and its Current value.
    void write_moving_joint(Instance* joint) {
        auto it = moving_states.find(joint);
        if (it == moving_states.end() || !watched.count(joint)) return;
        const MovingJointState& s = it->second;
        write(*joint, "Active", s.active);
        const char* prop = current_property(s.kind);
        if (!prop || !s.active || !watched.count(joint)) return;
        const JPH::BodyLockInterfaceNoLock& lock = system.GetBodyLockInterfaceNoLock();
        const JPH::Body* b0 = lock.TryGetBody(s.body0->id);
        const JPH::Body* b1 = lock.TryGetBody(s.body1->id);
        if (b0 && b1) write(*joint, prop, current_value(s.kind, s.built, *b0, *b1));
    }

    // Brings NoCollisionConstraints up to date. Jolt keeps contacts it has
    // already found, so both parts of a changed pair are rebuilt.
    void process_apart() {
        if (dirty_apart.empty()) return;
        std::unordered_set<Instance*> work;
        work.swap(dirty_apart);
        for (Instance* c : work) {
            if (auto old = apart_of.find(c); old != apart_of.end()) {
                if (--apart_count[old->second] == 0) apart_count.erase(old->second);
                mark_stale(old->second.first);
                mark_stale(old->second.second);
                apart_of.erase(old);
            }
            if (!watched.count(c) || !get_or<bool>(*c, "Enabled", true)) continue;
            Instance* p0 = ref_target(get_or<InstanceRef>(*c, "Part0", {}));
            Instance* p1 = ref_target(get_or<InstanceRef>(*c, "Part1", {}));
            if (!p0 || !p1 || p0 == p1) continue;
            PartPair pair = part_pair(p0, p1);
            apart_of[c] = pair;
            ++apart_count[pair];
            mark_stale(p0);
            mark_stale(p1);
        }
        rules.apart.clear();
        for (auto& [pair, n] : apart_count) rules.apart.insert(pair);
    }

    // ---- regrouping parts into bodies ----

    // Rebuilds only the bodies a change touched: the seeds, every part that
    // shared a body with them, and every part linked to those by an active
    // joint. Untouched bodies stay as they are, so a change costs time in
    // proportion to the assemblies it affects, not the whole place.
    void regroup() {
        if (seeds.empty() && retired.empty()) return;
        std::vector<Instance*> queue(seeds.begin(), seeds.end());
        seeds.clear();
        std::unordered_set<Instance*> affected;
        std::unordered_set<BodyRecord*> doomed;
        for (BodyRecord* r : retired)
            if (doomed.insert(r).second)
                for (Instance* q : r->assembly.parts) queue.push_back(q);
        retired.clear();
        while (!queue.empty()) {
            Instance* p = queue.back();
            queue.pop_back();
            if (auto b = body_of.find(p); b != body_of.end() && doomed.insert(b->second).second)
                for (Instance* q : b->second->assembly.parts) queue.push_back(q);
            if (affected.count(p) || !usable_part(p)) continue;
            affected.insert(p);
            if (auto js = joints_of_part.find(p); js != joints_of_part.end())
                for (Instance* j : js->second) {
                    const JointState& s = joint_states[j];
                    if (s.active) queue.push_back(s.part0 == p ? s.part1 : s.part0);
                }
        }

        std::vector<Instance*> parts(affected.begin(), affected.end());
        std::sort(parts.begin(), parts.end(),
                  [this](Instance* a, Instance* b) { return watched.at(a).order < watched.at(b).order; });
        std::vector<RigidLink> links;
        std::unordered_set<Instance*> seen_joints;
        for (Instance* p : parts)
            if (auto js = joints_of_part.find(p); js != joints_of_part.end())
                for (Instance* j : js->second) {
                    const JointState& s = joint_states[j];
                    if (s.active && seen_joints.insert(j).second) links.push_back({s.part0, s.part1, s.offset, j});
                }

        JPH::BodyInterface& bi = system.GetBodyInterface();
        std::vector<std::unique_ptr<BodyRecord>> created;
        for (Assembly& a : build_assemblies(parts, links)) {
            // Keep the motion an assembly had before it was rebuilt.
            JPH::Vec3 linear = JPH::Vec3::sZero(), angular = JPH::Vec3::sZero();
            if (auto b = body_of.find(a.root); b != body_of.end() && !b->second->id.IsInvalid() &&
                                               !b->second->assembly.anchored) {
                linear = bi.GetLinearVelocity(b->second->id);
                angular = bi.GetAngularVelocity(b->second->id);
            }
            created.push_back(create_body(std::move(a), linear, angular));
        }
        for (BodyRecord* old : doomed) {
            for (Instance* p : old->assembly.parts) {
                auto b = body_of.find(p);
                if (b != body_of.end() && b->second == old) body_of.erase(b);
            }
            destroy_body(*old);
            bodies.erase(old);
        }
        for (auto& record : created) {
            for (Instance* p : record->assembly.parts) {
                body_of[p] = record.get();
                mark_moving_joints_of(p);  // an inactive joint may hold now
            }
            BodyRecord* key = record.get();
            bodies.emplace(key, std::move(record));
        }
        last_regroup = parts.size();
    }

    void destroy_body(BodyRecord& record) {
        // Jolt keeps a constraint's bodies by pointer, so its joints go
        // first; they are remade on the new bodies by process_moving_joints.
        std::unordered_set<Instance*> held;
        held.swap(record.moving_joints);
        for (Instance* j : held) {
            drop_moving_joint(j);
            dirty_moving.insert(j);
        }
        if (record.id.IsInvalid()) return;
        JPH::BodyInterface& bi = system.GetBodyInterface();
        // What rested on this body must notice it is gone (or rebuilt
        // without collision), so wake its surroundings once it is out.
        JPH::AABox bounds = bi.GetTransformedShape(record.id).GetWorldSpaceBounds();
        bi.RemoveBody(record.id);
        bi.DestroyBody(record.id);
        record.id = JPH::BodyID();
        wake_around(bounds);
    }

    std::unique_ptr<BodyRecord> create_body(Assembly assembly, JPH::Vec3 linear, JPH::Vec3 angular) {
        auto record = std::make_unique<BodyRecord>();
        record->built = build_body(assembly, groups);
        record->assembly = std::move(assembly);
        if (!record->built.shape) {
            report("A part's collision shape could not be built; it will not simulate.");
            return record;
        }
        const Assembly& a = record->assembly;
        CFrame root_cf = get_or<CFrame>(*a.root, "CFrame", {});
        JPH::BodyCreationSettings settings(record->built.shape, to_jolt(root_cf.pos), rotation_to_jolt(root_cf),
                                           a.anchored ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic,
                                           a.anchored ? layers::kStatic : layers::kMoving);
        if (!a.anchored) {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
            settings.mMassPropertiesOverride.mMass = std::max(record->built.mass, 1e-6f);
            settings.mMassPropertiesOverride.mInertia = record->built.inertia;
            settings.mLinearVelocity = linear;
            settings.mAngularVelocity = angular;
            settings.mMaxLinearVelocity = kMaxSpeed;
            settings.mMaxAngularVelocity = kMaxAngularSpeed;
            // Roblox applies no air drag unless asked to.
            settings.mLinearDamping = 0;
            settings.mAngularDamping = 0;
            // Sweep fast bodies along their path instead of jumping them.
            // One 240 Hz step moves a part 2.6 studs at 626 studs/s (the
            // speed after a 1,000 stud fall), so a plain step can put it
            // on the far side of a thin wall or floor without the two
            // ever overlapping. Jolt only sweeps in a step where the body
            // moves more than three quarters of its inner radius, so slow
            // and resting bodies cost what they did before. Only the
            // straight-line motion is swept: a long thin part that spins
            // fast can still pass through things.
            settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
        }
        // Jolt merges contacts with similar normals from different parts
        // of one body into a single contact named after one of them. With
        // several parts that loses which part touched, and a merged
        // contact named after a CanCollide-off part would become a sensor
        // and let the whole body sink. Single parts (unions too: all their
        // hulls share one Surface) keep the cheaper merged contacts.
        settings.mUseManifoldReduction = a.parts.size() == 1;
        settings.mUserData = reinterpret_cast<JPH::uint64>(record.get());
        // Only simulate in run mode; in edit mode bodies exist for queries.
        JPH::EActivation activation =
            running && !a.anchored ? JPH::EActivation::Activate : JPH::EActivation::DontActivate;
        record->id = system.GetBodyInterface().CreateAndAddBody(settings, activation);
        if (record->id.IsInvalid())
            report("Too many separate assemblies (limit " + std::to_string(kMaxBodies) +
                   "); some parts will not simulate.");
        // A new body, anchored ones included, may overlap sleeping ones.
        wake(*record);
        return record;
    }

    // Says something once (per world) on the message signal.
    void report(const std::string& text) {
        if (reported.insert(text).second) messages.fire(text);
    }

    // ---- applying edits ----

    // Moves an assembly so that `part` ends up at `cf` (run-mode writes).
    void move_assembly(Instance* part, const CFrame& cf) {
        auto it = body_of.find(part);
        if (it == body_of.end()) {
            mark_stale(part);  // a frozen part that may be usable again
            return;
        }
        BodyRecord& r = *it->second;
        auto at = std::find(r.assembly.parts.begin(), r.assembly.parts.end(), part);
        CFrame root_cf = geometry::multiply(cf, geometry::inverse(r.assembly.offsets[at - r.assembly.parts.begin()]));
        if (!is_finite(root_cf) || !within_world(root_cf.pos) || r.id.IsInvalid()) {
            mark_stale(part);  // regrouping leaves an unusable part out
            return;
        }
        JPH::BodyInterface& bi = system.GetBodyInterface();
        // Wake what rested against it at the old place, then the assembly
        // and its new neighbours.
        wake_around(bi.GetTransformedShape(r.id).GetWorldSpaceBounds());
        bi.SetPositionAndRotation(r.id, to_jolt(root_cf.pos), rotation_to_jolt(root_cf),
                                  JPH::EActivation::DontActivate);
        wake(r);
        r.needs_write = true;
    }

    void apply_velocity(Instance* part, Vector3 v, bool linear) {
        auto it = body_of.find(part);
        if (it == body_of.end() || it->second->assembly.anchored || it->second->id.IsInvalid()) return;
        if (!is_finite(v)) return;  // ignore NaN and infinity
        v = clamp_length(v, linear ? kMaxSpeed : kMaxAngularSpeed);
        JPH::BodyInterface& bi = system.GetBodyInterface();
        if (linear) bi.SetLinearVelocity(it->second->id, to_jolt(v));
        else bi.SetAngularVelocity(it->second->id, to_jolt(v));
        wake(*it->second);
        it->second->needs_write = true;
    }

    // Everything changed since the last call becomes real: joints, bodies,
    // moves and velocities, then derived properties are written. Changes
    // that handlers make during those writes wait for the next call.
    void apply_pending() {
        if (applying) return;  // a Changed handler called back into the world
        ApplyingScope scope(applying);
        process_apart();
        process_joints();
        regroup();
        auto moves = std::move(pending_moves);
        auto linear = std::move(pending_linear);
        auto angular = std::move(pending_angular);
        pending_moves.clear();
        pending_linear.clear();
        pending_angular.clear();
        for (auto& [part, cf] : moves) move_assembly(part, cf);
        // A move to an unusable CFrame marks the part stale; take it out of
        // its body now, before the simulation writes a pose over the value.
        regroup();
        for (auto& [part, v] : linear) apply_velocity(part, v, true);
        for (auto& [part, v] : angular) apply_velocity(part, v, false);
        process_moving_joints();
        write_pending();
    }

    // ---- writing results back to instances ----

    // Writes with engine access. Only the echo of this exact write is
    // ignored by on_changed; anything a handler changes meanwhile counts.
    void write(Instance& inst, const char* prop, const Value& v) {
        Echo saved = echo;
        echo = {&inst, prop, &v};
        try {
            inst.set(prop, v, Access::Engine);
        } catch (...) {
            echo = saved;
            throw;
        }
        echo = saved;
    }

    // A part may have left the place (or its body been replaced) while a
    // handler ran; only write to parts this body still owns.
    bool owns(const BodyRecord& r, Instance* part) const {
        auto it = body_of.find(part);
        return it != body_of.end() && it->second == &r && watched.count(part);
    }

    void write_pending() {
        std::vector<Instance*> joints(active_writes.begin(), active_writes.end());
        active_writes.clear();
        for (Instance* j : joints) {
            auto s = joint_states.find(j);
            if (s != joint_states.end() && watched.count(j)) write(*j, "Active", s->second.active);
        }
        std::vector<Instance*> moving(moving_writes.begin(), moving_writes.end());
        moving_writes.clear();
        for (Instance* j : moving) write_moving_joint(j);
        std::vector<BodyRecord*> records;
        for (auto& [ptr, record] : bodies)
            if (record->needs_write) records.push_back(ptr);
        for (BodyRecord* r : records) {
            if (!bodies.count(r)) continue;
            r->needs_write = false;
            write_assembly_properties(*r, /*with_cframes=*/running, /*with_built_values=*/true);
        }
    }

    // Each part's place in the root's space with every Motor6D.Transform
    // applied: the walk out from the root that built the assembly, done
    // again with C0 * Transform * inverse(C1) for each Motor6D link.
    // shortcut: the collision shape, mass and inertia keep the rest pose;
    // rebuild the shape when animated limbs need to collide where they are.
    void update_pose(BodyRecord& r) {
        r.pose_dirty = false;
        const Assembly& a = r.assembly;
        std::vector<CFrame> out = a.offsets;
        bool turned = false;
        for (size_t i = 1; i < a.parts.size(); ++i) {
            const Placement& p = a.placed_by[i];
            CFrame step = geometry::multiply(geometry::inverse(a.offsets[p.from]), a.offsets[i]);
            if (p.joint && watched.count(p.joint) && p.joint->is_a("Motor6D")) {
                const CFrame t = get_or<CFrame>(*p.joint, "Transform", {});
                if (!is_identity(t)) {
                    turned = true;
                    CFrame m = geometry::multiply(geometry::multiply(get_or<CFrame>(*p.joint, "C0", {}), t),
                                                  geometry::inverse(get_or<CFrame>(*p.joint, "C1", {})));
                    step = p.forward ? m : geometry::inverse(m);
                }
            }
            out[i] = geometry::multiply(out[p.from], step);
        }
        r.posed = turned;
        r.pose = turned ? std::move(out) : std::vector<CFrame>{};
    }

    // `with_built_values` also writes what only changes when the body is
    // built: each part's Mass, CenterOfMass and CurrentPhysicalProperties,
    // and the assembly's mass and root part. The simulation passes false:
    // those values were written when the body was built (a new body starts
    // with needs_write set), writing an unchanged value fires no event, and
    // every write costs a property lookup and a compare for every moving
    // part every frame.
    void write_assembly_properties(BodyRecord& r, bool with_cframes, bool with_built_values) {
        if (r.id.IsInvalid()) return;
        JPH::BodyInterface& bi = system.GetBodyInterface();
        JPH::RVec3 pos;
        JPH::Quat rot;
        bi.GetPositionAndRotation(r.id, pos, rot);
        CFrame root_cf = cframe_from_jolt(pos, rot);
        Vector3 linear{}, angular{};
        if (!r.assembly.anchored) {
            linear = from_jolt(bi.GetLinearVelocity(r.id));
            angular = from_jolt(bi.GetAngularVelocity(r.id));
        }
        Vector3 com_world = geometry::to_world(root_cf, from_jolt(r.built.centre_of_mass));
        if (with_cframes && r.pose_dirty) update_pose(r);
        const std::vector<CFrame>& offsets = r.posed ? r.pose : r.assembly.offsets;
        // Each write runs Changed handlers, which may move parts out of this
        // body or out of the place, so ownership is checked between writes.
        const std::vector<Instance*>& parts = r.assembly.parts;
        for (size_t i = 0; i < parts.size(); ++i) {
            Instance* part = parts[i];
            if (!owns(r, part)) continue;
            if (with_built_values) {
                const PartReport& rep = r.built.reports[i];
                write(*part, "Mass", rep.mass);
                write(*part, "CenterOfMass", rep.centre);
                write(*part, "CurrentPhysicalProperties", std::optional<PhysicalProperties>(rep.props));
            }
            if (!owns(r, part)) continue;
            if (with_cframes) write(*part, "CFrame", geometry::multiply(root_cf, offsets[i]));
            if (!owns(r, part)) continue;
            write(*part, "AssemblyLinearVelocity", linear);
            write(*part, "AssemblyAngularVelocity", angular);
            if (with_built_values) write(*part, "AssemblyMass", static_cast<double>(r.built.mass));
            write(*part, "AssemblyCenterOfMass", com_world);
            if (with_built_values) write(*part, "AssemblyRootPart", InstanceRef{r.assembly.root});
        }
    }

    // ---- simulating ----

    // How many pieces to cut each 1/240 s step into so that no spinning body
    // turns its far end further than the body is thick in one piece. The
    // linear sweep (LinearCast) only follows a body's centre, so a long thin
    // bar spinning fast would otherwise swing across a thin post between two
    // steps without ever overlapping it. A body's tips move
    // |omega| * radius * dt in a step; its thickness is the shape's inner
    // radius. Most frames nothing spins that fast and this returns 1.
    int spin_pieces() {
        JPH::BodyInterface& bi = system.GetBodyInterface();
        float worst = 1;
        for (auto& [ptr, record] : bodies) {
            if (record->assembly.anchored || record->id.IsInvalid() || !bi.IsActive(record->id)) continue;
            const float omega = bi.GetAngularVelocity(record->id).Length();
            JPH::RefConst<JPH::Shape> shape = bi.GetShape(record->id);
            const float reach = shape->GetLocalBounds().GetExtent().Length();
            const float thickness = std::max(shape->GetInnerRadius(), kMinPartSize);
            worst = std::max(worst, static_cast<float>(omega * reach / kStepsPerSecond / thickness));
        }
        return std::clamp(static_cast<int>(std::ceil(worst)), 1, kMaxSpinPieces);
    }

    void simulate(double dt) {
        accumulator += dt;
        // The small epsilon stops 1/60 s from rounding down to 3.999 steps.
        int steps = static_cast<int>(accumulator * kStepsPerSecond + 1e-6);
        if (steps <= 0) return;
        if (steps > kMaxStepsPerFrame) {
            steps = kMaxStepsPerFrame;
            accumulator = 0;  // drop the backlog instead of spiralling
        } else {
            accumulator -= steps / kStepsPerSecond;
        }
        // One Update with N collision steps is N fixed 1/240 s steps.
        const int pieces = spin_pieces();
        if (pieces == 1) {
            system.Update(static_cast<float>(steps / kStepsPerSecond), steps, temp.get(), jobs.get());
        } else {
            // Same elapsed time, in smaller steps (only while something spins this fast).
            for (int i = 0; i < steps * pieces; ++i)
                system.Update(static_cast<float>(1.0 / (kStepsPerSecond * pieces)), 1, temp.get(), jobs.get());
        }

        JPH::BodyInterface& bi = system.GetBodyInterface();
        std::vector<BodyRecord*> records;
        for (auto& [ptr, record] : bodies)
            if ((!record->assembly.anchored || record->pose_dirty) && !record->id.IsInvalid()) records.push_back(ptr);
        // Bodies are only created or destroyed in apply_pending, which a
        // handler cannot re-enter, so these pointers stay valid.
        ApplyingScope scope(applying);
        for (BodyRecord* r : records) {
            bool awake = bi.IsActive(r->id);
            // A body that fell asleep this step still needs its last pose written.
            // An animated joint moves parts even in a resting or anchored body.
            if (awake || r->awake_last_step || r->pose_dirty) write_assembly_properties(*r, true, false);
            r->awake_last_step = awake;
        }
        // Current values of joints whose bodies moved. Handlers cannot
        // remake joints here (apply_pending waits), so the states hold.
        std::vector<Instance*> moved;
        for (auto& [joint, s] : moving_states)
            if (s.active && current_property(s.kind) &&
                (s.body0->awake_last_step || s.body1->awake_last_step))
                moved.push_back(joint);
        for (Instance* j : moved) write_moving_joint(j);
    }

    // ---- touch events ----

    // Compares the pairs of parts touching now with those touching after
    // the last frame, and fires Touched for new pairs and TouchEnded for
    // pairs gone. Comparing whole frames hides a body being rebuilt (Jolt
    // reports its contacts removed and added again). Runs on the main
    // thread after the update, so handlers may change anything.
    void fire_touches() {
        std::set<PartPair> now, began;
        {
            std::lock_guard lock(touch_listener.mutex);
            for (const auto& [pair, count] : touch_listener.counts) now.insert(pair);
            began.swap(touch_listener.began);
        }
        std::vector<PartPair> starts, ends;
        for (const PartPair& p : began)
            if (!touching.count(p)) {
                starts.push_back(p);
                if (!now.count(p)) ends.push_back(p);  // began and ended within the frame
            }
        for (const PartPair& p : touching)
            if (!now.count(p)) ends.push_back(p);
        touching = std::move(now);
        // A handler may remove parts, so each fire checks both are still
        // here. shortcut: parts that left the place fire nothing, not even
        // TouchEnded on the part that stayed; unverified against Roblox.
        auto fire = [this](Signal<Instance*, Instance*>& signal, const PartPair& p) {
            if (part_set.count(p.first) && part_set.count(p.second)) signal.fire(p.first, p.second);
            if (part_set.count(p.first) && part_set.count(p.second)) signal.fire(p.second, p.first);
        };
        for (const PartPair& p : starts) fire(touched, p);
        for (const PartPair& p : ends) fire(touch_ended, p);
    }

    // ---- state ----
    std::shared_ptr<Instance> workspace;
    bool running = false;
    // True while the world writes to instances, so Changed handlers that
    // call back into it wait for the next apply_pending instead of
    // re-entering. Set only through ApplyingScope.
    bool applying = false;
    // Sets `applying` for one block and clears it on the way out, also when
    // a property write throws (a script's Changed handler can error). With
    // a plain `applying = false` at the end, one error would leave the flag
    // stuck; in edit mode nothing else resets it, so Mass and the other
    // derived properties would silently stop updating for good
    // (test_handler_error_does_not_stop_the_world).
    struct ApplyingScope {
        bool& flag;
        explicit ApplyingScope(bool& f) : flag(f) { flag = true; }
        ~ApplyingScope() { flag = false; }
        ApplyingScope(const ApplyingScope&) = delete;
        ApplyingScope& operator=(const ApplyingScope&) = delete;
    };
    Echo echo;
    double accumulator = 0;
    uint64_t next_order = 0;
    size_t last_regroup = 0;

    std::unordered_map<Instance*, Watched> watched;
    std::unordered_set<Instance*> part_set;  // watched BaseParts
    std::unordered_map<Instance*, JointState> joint_states;
    std::unordered_map<Instance*, std::unordered_set<Instance*>> joints_of_part;  // part -> joints naming it
    std::unordered_set<Instance*> dirty_joints;
    std::unordered_set<Instance*> active_writes;  // joints whose Active to write
    std::unordered_set<Instance*> seeds;          // parts to regroup
    std::unordered_set<BodyRecord*> retired;      // bodies that lost a part to unwatch
    std::unordered_map<BodyRecord*, std::unique_ptr<BodyRecord>> bodies;
    std::unordered_map<Instance*, BodyRecord*> body_of;  // part -> its body
    std::unordered_map<Instance*, CFrame> weld_offsets;  // WeldConstraint offsets captured in run mode
    std::unordered_map<Instance*, MovingJointState> moving_states;  // joints that move, by instance
    // Attachment, or the part holding it, -> joints that move using it.
    std::unordered_map<Instance*, std::unordered_set<Instance*>> moving_of;
    std::unordered_set<Instance*> dirty_moving;   // joints that move, to remake
    std::unordered_set<Instance*> moving_writes;  // joints that move, whose Active to write
    std::unordered_set<Instance*> driven;  // force springs and servos, run by DriveListener
    // NoCollisionConstraint -> the pair it keeps apart (while it does), and
    // how many keep each pair apart; rules.apart holds the pairs.
    std::unordered_map<Instance*, PartPair> apart_of;
    std::map<PartPair, int> apart_count;
    std::unordered_set<Instance*> dirty_apart;
    std::unordered_map<Instance*, CFrame> pending_moves;
    std::unordered_map<Instance*, Vector3> pending_linear;
    std::unordered_map<Instance*, Vector3> pending_angular;
    std::unordered_set<std::string> reported;

    CollisionGroups groups;
    ContactRules rules;
    std::set<PartPair> touching;  // pairs reported by the last fire_touches

    Signal<double> pre_simulation;
    Signal<Instance*, Instance*> touched;
    Signal<Instance*, Instance*> touch_ended;
    Signal<double> post_simulation;
    Signal<const std::string&> messages;

    BroadPhaseLayers broad_layers;
    ObjectVsBroadPhase object_vs_broad;
    ObjectVsObject object_vs_object;
    CanCollideFilter can_collide_filter{rules};
    TouchListener touch_listener{rules};
    DriveListener drive_listener;
    std::unique_ptr<JPH::TempAllocatorImplWithMallocFallback> temp;
    std::unique_ptr<JPH::JobSystemThreadPool> jobs;
    JPH::PhysicsSystem system;
};

// ---------------------------------------------------------------- public

PhysicsWorld::PhysicsWorld(std::shared_ptr<Instance> workspace)
    : impl_(std::make_unique<Impl>(std::move(workspace))) {}

PhysicsWorld::~PhysicsWorld() = default;

void PhysicsWorld::set_running(bool running) {
    if (impl_->running == running) return;
    impl_->running = running;
    impl_->accumulator = 0;
    impl_->weld_offsets.clear();
    impl_->pending_moves.clear();
    // Rebuild everything: run mode snaps Welds into place and captures
    // WeldConstraint offsets; edit mode puts bodies to sleep.
    for (auto& [joint, state] : impl_->joint_states) impl_->dirty_joints.insert(joint);
    for (Instance* p : impl_->part_set) impl_->seeds.insert(p);
    impl_->apply_pending();
}

bool PhysicsWorld::running() const { return impl_->running; }

void PhysicsWorld::sync() { impl_->apply_pending(); }

void PhysicsWorld::step(double dt) {
    if (!impl_->running) {
        impl_->apply_pending();
        return;
    }
    impl_->pre_simulation.fire(dt);
    impl_->apply_pending();
    impl_->simulate(dt);
    impl_->fire_touches();
    impl_->post_simulation.fire(dt);
}

Signal<double>& PhysicsWorld::pre_simulation() { return impl_->pre_simulation; }
Signal<double>& PhysicsWorld::post_simulation() { return impl_->post_simulation; }
Signal<const std::string&>& PhysicsWorld::messages() { return impl_->messages; }
Signal<Instance*, Instance*>& PhysicsWorld::touched() { return impl_->touched; }
Signal<Instance*, Instance*>& PhysicsWorld::touch_ended() { return impl_->touch_ended; }

size_t PhysicsWorld::body_count() const { return impl_->bodies.size(); }

size_t PhysicsWorld::last_regroup_size() const { return impl_->last_regroup; }

bool PhysicsWorld::is_awake(Instance& part) {
    impl_->apply_pending();
    auto it = impl_->body_of.find(&part);
    return it != impl_->body_of.end() && !it->second->id.IsInvalid() &&
           impl_->system.GetBodyInterface().IsActive(it->second->id);
}

std::vector<Instance*> PhysicsWorld::awake_parts() {
    impl_->apply_pending();
    std::vector<Instance*> out;
    JPH::BodyInterface& bi = impl_->system.GetBodyInterface();
    for (auto& [ptr, record] : impl_->bodies)
        if (!record->id.IsInvalid() && bi.IsActive(record->id))
            out.insert(out.end(), record->assembly.parts.begin(), record->assembly.parts.end());
    return out;
}

void PhysicsWorld::wake(Instance& part) {
    impl_->apply_pending();
    auto it = impl_->body_of.find(&part);
    if (it != impl_->body_of.end()) impl_->wake(*it->second);
}

bool PhysicsWorld::is_simulated(Instance& part) {
    impl_->apply_pending();
    auto it = impl_->body_of.find(&part);
    return it != impl_->body_of.end() && !it->second->id.IsInvalid();
}

}  // namespace goblocks::physics
