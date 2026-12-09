// PhysicsWorld: rigid-body simulation of the parts under one Workspace,
// built on Jolt Physics. It watches the instance tree the same way undo
// history does, so nothing that edits a place has to tell it anything:
// change a part and the world notices.
//
// Each assembly (parts joined by Weld or WeldConstraint) is one Jolt body.
// Anchored assemblies are static bodies. The world keeps the derived
// properties scripts read up to date: Mass, CenterOfMass,
// CurrentPhysicalProperties, AssemblyMass, AssemblyCenterOfMass,
// AssemblyRootPart, and each joint's Active.
//
// Jolt never appears in this header, so code that uses the world does not
// need Jolt's headers or build flags.
#pragma once

#include <memory>
#include <vector>

#include "engine/core/instance.hpp"

namespace goblocks::physics {

class PhysicsWorld {
public:
    // Simulation runs at a fixed 240 steps per second, as Roblox's does by
    // default. A slow frame runs at most this many steps and then lets the
    // world fall behind rather than trying to catch up forever.
    static constexpr double kStepsPerSecond = 240.0;
    static constexpr int kMaxStepsPerFrame = 8;

    // `workspace` is the Workspace instance; only parts under it simulate.
    explicit PhysicsWorld(std::shared_ptr<Instance> workspace);
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    // Edit mode (the default) keeps bodies and derived properties current
    // but never moves anything. Moving a part moves only that part, and a
    // WeldConstraint keeps whatever offset its parts have now, as in Studio.
    //
    // Run mode simulates. Writing a part's CFrame moves its whole assembly
    // with it, and each WeldConstraint keeps the offset its parts had when
    // it became active.
    void set_running(bool running);
    bool running() const;

    // One frame's worth of physics, in the order the task scheduler uses:
    //   PreSimulation(dt) -> apply pending changes -> simulate -> write
    //   part CFrames and velocities back -> PostSimulation(dt).
    // In edit mode this only applies pending changes (no signals fire).
    // Animation (PreAnimation) runs before this and Heartbeat after it;
    // the caller owns that ordering.
    void step(double dt);

    // Applies pending tree and property changes now (rebuilds bodies,
    // refreshes derived properties) without simulating. step() calls it.
    // Changes that Changed handlers make while derived properties are being
    // written are queued for the next call.
    void sync();

    // RunService.PreSimulation and PostSimulation hang off these. Set
    // velocities in PreSimulation; read positions in PostSimulation.
    Signal<double>& pre_simulation();
    Signal<double>& post_simulation();

    // BasePart.Touched and TouchEnded hang off these: each fires once for
    // each side of a pair as (part, other part), after the frame's
    // simulation and before PostSimulation. Only simulated contact counts:
    // moving a part by hand fires nothing until the next step, and two
    // anchored parts never touch. CanTouch, CollisionGroup and
    // Workspace.TouchesUseCollisionGroups decide which pairs report (see
    // ContactRules in jolt_glue.hpp and design note 0018).
    Signal<Instance*, Instance*>& touched();
    Signal<Instance*, Instance*>& touch_ended();

    // Problems worth showing in Output, each said once: a shape Jolt
    // refused, or the body limit being reached.
    Signal<const std::string&>& messages();

    // ---- Inspection (tests, debug overlays) ----
    size_t body_count() const;
    // True when the part's assembly is being simulated right now (not
    // anchored, not asleep). Pending changes are applied first.
    bool is_awake(Instance& part);
    // Every part whose assembly is awake, for the "Awake parts" overlay.
    std::vector<Instance*> awake_parts();

    // Wakes the part's assembly and anything resting against it, for
    // scripts and the editor. Does nothing in edit mode. The world wakes
    // assemblies itself on every change that needs it (a velocity write, a
    // move, a body rebuilt or removed); inside physics_world.cpp those
    // paths share Impl::wake and Impl::wake_around.
    void wake(Instance& part);
    // True when the part has a body. Parts with a non-finite or far-away
    // CFrame, or a non-finite Size, have none: they stay frozen where they
    // are until their values are usable again.
    bool is_simulated(Instance& part);
    // How many parts the last regroup rebuilt; a single edit should touch
    // only its own assembly, not the whole place.
    size_t last_regroup_size() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace goblocks::physics
