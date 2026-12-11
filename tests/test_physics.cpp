// Tests for rigid-body physics (engine/physics).
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <numbers>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "../engine/geometry/cframe_math.hpp"
#include "../engine/physics/assemblies.hpp"
#include "../engine/physics/limits.hpp"
#include "../engine/physics/materials.hpp"
#include "../engine/physics/physics_world.hpp"
#include "../engine/modeling/solid_modeling.hpp"
#include "../engine/core/collision_groups.hpp"

using namespace goblocks;
using physics::PhysicsWorld;

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                    \
        }                                                                  \
    } while (0)
#define CHECK_NEAR(a, b, tol)                                                          \
    do {                                                                               \
        double a_ = (a), b_ = (b);                                                     \
        if (!(std::fabs(a_ - b_) <= (tol))) {                                          \
            std::fprintf(stderr, "FAIL %s:%d: %s = %g, expected %g\n", __FILE__, __LINE__, #a, a_, b_); \
            ++failures;                                                                \
        }                                                                              \
    } while (0)

static std::shared_ptr<Instance> make(const char* cls, Instance* parent = nullptr) {
    auto i = Instance::create(cls, Access::Engine);
    if (parent) i->set_parent(parent);
    return i;
}

static std::shared_ptr<Instance> part(Instance* parent, Vector3 pos, Vector3 size, const char* cls = "Part") {
    auto p = make(cls);
    CFrame cf;
    cf.pos = pos;
    p->set("CFrame", cf);
    p->set("Size", size);
    if (parent) p->set_parent(parent);
    return p;
}

static Vector3 position(const std::shared_ptr<Instance>& p) { return std::get<CFrame>(p->get("CFrame")).pos; }
static double number(const std::shared_ptr<Instance>& p, const char* prop) { return std::get<double>(p->get(prop)); }
static bool is_finite_y(const std::shared_ptr<Instance>& p) { return std::isfinite(std::get<CFrame>(p->get("CFrame")).pos.y); }
static Vector3 vec(const std::shared_ptr<Instance>& p, const char* prop) { return std::get<Vector3>(p->get(prop)); }

static void run(PhysicsWorld& world, double seconds) {
    for (int i = 0, n = static_cast<int>(std::lround(seconds * 60)); i < n; ++i) world.step(1.0 / 60);
}

// Material defaults and the weighted contact average.
static void test_materials() {
    PhysicalProperties plastic = physics::material_properties(256);
    CHECK_NEAR(plastic.density, 0.7, 1e-6);
    CHECK_NEAR(physics::material_properties(1088).density, 7.85, 1e-6);  // Metal
    CHECK_NEAR(physics::material_properties(999999).density, 0.7, 1e-6);  // unknown: Plastic
    CHECK_NEAR(physics::combine(0.2f, 1, 0.6f, 3), 0.5, 1e-6);
    CHECK_NEAR(physics::combine(0.2f, 0, 0.6f, 0), 0.4, 1e-6);

    auto p = make("Part");
    p->set("Material", EnumValue{"Material", 1088});
    CHECK_NEAR(physics::effective_properties(*p).density, 7.85, 1e-6);
    p->set("CustomPhysicalProperties", std::optional<PhysicalProperties>(PhysicalProperties{2, 0.1f, 0.9f, 1, 1}));
    CHECK_NEAR(physics::effective_properties(*p).density, 2, 1e-6);
    // Out-of-range values are clamped as PhysicalProperties.new would.
    p->set("CustomPhysicalProperties", std::optional<PhysicalProperties>(PhysicalProperties{0, 5, 3, 1, 1}));
    PhysicalProperties c = physics::effective_properties(*p);
    CHECK(c.density > 0 && c.friction == 2 && c.elasticity == 1);
}

// Root choice and offsets, without Jolt.
static void test_assemblies() {
    auto small = part(nullptr, {0, 0, 0}, {1, 1, 1});
    auto big = part(nullptr, {5, 0, 0}, {8, 1, 8});
    auto loose = part(nullptr, {0, 9, 0}, {1, 1, 1});
    CHECK(physics::choose_root({small.get(), big.get()}) == big.get());
    small->set("RootPriority", int64_t{1});
    CHECK(physics::choose_root({small.get(), big.get()}) == small.get());
    big->set("Massless", true);
    small->set("RootPriority", int64_t{0});
    CHECK(physics::choose_root({small.get(), big.get()}) == small.get());
    small->set("Anchored", true);
    CHECK(physics::choose_root({big.get(), small.get()}) == small.get());

    CFrame offset;
    offset.pos = {5, 0, 0};
    auto list = physics::build_assemblies({small.get(), big.get(), loose.get()},
                                          {{small.get(), big.get(), offset}});
    CHECK(list.size() == 2);
    CHECK(list[0].root == small.get() && list[0].anchored && list[0].parts.size() == 2);
    CHECK(list[0].parts[1] == big.get() && list[0].offsets[1].pos.x == 5);
    CHECK(list[1].parts.size() == 1 && list[1].root == loose.get() && !list[1].anchored);
}

// Derived mass properties are filled in without simulating.
static void test_mass_properties() {
    auto ws = make("Workspace");
    auto block = part(ws.get(), {0, 10, 0}, {4, 1, 2});
    auto ball = part(ws.get(), {10, 10, 0}, {2, 3, 4});
    ball->set("Shape", EnumValue{"PartType", 0});
    auto wedge = part(ws.get(), {20, 10, 0}, {2, 2, 2}, "WedgePart");
    PhysicsWorld world(ws);
    world.sync();
    CHECK(world.body_count() == 3);
    CHECK_NEAR(number(block, "Mass"), 0.7 * 8, 1e-3);
    CHECK_NEAR(number(ball, "Mass"), 0.7 * 4.0 / 3.0 * std::numbers::pi, 1e-2);  // diameter 2: smallest axis
    CHECK_NEAR(number(wedge, "Mass"), 0.7 * 4, 1e-3);                 // half of a 2x2x2 box
    CHECK_NEAR(number(block, "AssemblyMass"), 5.6, 1e-3);
    // A wedge is heavier at the back and the bottom.
    Vector3 com = vec(wedge, "CenterOfMass");
    CHECK(com.z > 0.1 && com.y < -0.1);
    CHECK(std::get<InstanceRef>(block->get("AssemblyRootPart")).get() == block.get());

    block->set("CustomPhysicalProperties", std::optional<PhysicalProperties>(PhysicalProperties{2, 0.3f, 0.5f, 1, 1}));
    world.sync();
    CHECK_NEAR(number(block, "Mass"), 16, 1e-3);
}

static void test_free_fall_and_edit_mode() {
    auto ws = make("Workspace");
    auto p = part(ws.get(), {0, 500, 0}, {2, 2, 2});
    PhysicsWorld world(ws);
    run(world, 1.0);  // edit mode: nothing moves
    CHECK_NEAR(position(p).y, 500, 1e-6);
    CHECK(!world.is_awake(*p));

    world.set_running(true);
    run(world, 1.0);
    // y = 500 - g t^2 / 2 with g = 196.2; fixed steps add a small error.
    CHECK_NEAR(position(p).y, 500 - 98.1, 1.0);
    CHECK_NEAR(vec(p, "AssemblyLinearVelocity").y, -196.2, 1.0);

    // Workspace.Gravity is read live.
    ws->set("Gravity", 0.0);
    p->set("AssemblyLinearVelocity", Vector3{10, 0, 0});
    double y = position(p).y;
    run(world, 1.0);
    CHECK_NEAR(position(p).x, 10, 0.2);
    CHECK_NEAR(position(p).y, y, 1e-3);
}

static void test_anchored_and_can_collide() {
    auto ws = make("Workspace");
    auto floor = part(ws.get(), {0, 0, 0}, {64, 2, 64});
    floor->set("Anchored", true);
    auto box = part(ws.get(), {0, 5, 0}, {2, 2, 2});
    auto ghost = part(ws.get(), {10, 5, 0}, {2, 2, 2});
    ghost->set("CanCollide", false);
    PhysicsWorld world(ws);
    world.set_running(true);
    run(world, 2.0);
    CHECK_NEAR(position(floor).y, 0, 1e-6);
    CHECK_NEAR(position(box).y, 2, 0.1);    // resting on top: floor top 1 + half height 1
    CHECK(position(ghost).y < -20);         // fell straight through
    CHECK(!world.is_awake(*floor));

    // Unanchoring a resting part's support makes them fall together.
    floor->set("Anchored", false);
    run(world, 0.5);
    CHECK(position(floor).y < -5 && position(box).y < -3);
}

static void test_weld_constraint() {
    auto ws = make("Workspace");
    auto a = part(ws.get(), {0, 100, 0}, {2, 2, 2});
    auto b = part(ws.get(), {3, 100, 0}, {2, 2, 2});
    b->set("Massless", true);
    auto weld = make("WeldConstraint", ws.get());
    weld->set("Part0", InstanceRef(a));
    weld->set("Part1", InstanceRef(b));
    PhysicsWorld world(ws);
    world.sync();
    CHECK(world.body_count() == 1);
    CHECK(std::get<bool>(weld->get("Active")));
    CHECK_NEAR(number(a, "AssemblyMass"), 0.7 * 8, 1e-3);  // b is massless
    CHECK_NEAR(number(b, "Mass"), 0.7 * 8, 1e-3);          // but still reports its own mass
    CHECK_NEAR(vec(b, "AssemblyCenterOfMass").x, 0, 1e-3);

    b->set("Massless", false);
    world.sync();
    CHECK_NEAR(number(a, "AssemblyMass"), 11.2, 1e-3);
    CHECK_NEAR(vec(a, "AssemblyCenterOfMass").x, 1.5, 1e-3);

    world.set_running(true);
    run(world, 0.5);
    CHECK(position(a).y < 90);
    CHECK_NEAR(position(b).x - position(a).x, 3, 1e-3);
    CHECK_NEAR(position(b).y, position(a).y, 1e-3);

    // Run mode: moving one welded part carries the other along.
    CFrame to;
    to.pos = {50, 200, 0};
    a->set("CFrame", to);
    world.sync();
    CHECK_NEAR(position(b).x, 53, 1e-3);
    CHECK_NEAR(position(b).y, 200, 1e-3);

    // Disabling the weld splits the assembly.
    weld->set("Enabled", false);
    world.sync();
    CHECK(world.body_count() == 2);
    CHECK(!std::get<bool>(weld->get("Active")));
}

static void test_weld_snaps_and_anchors() {
    auto ws = make("Workspace");
    auto anchor = part(ws.get(), {0, 50, 0}, {2, 2, 2});
    anchor->set("Anchored", true);
    auto hanging = part(ws.get(), {40, 0, 0}, {2, 2, 2});
    auto weld = make("Weld", ws.get());
    CFrame c0;
    c0.pos = {0, -3, 0};
    weld->set("C0", c0);
    weld->set("Part0", InstanceRef(anchor));
    weld->set("Part1", InstanceRef(hanging));
    PhysicsWorld world(ws);
    world.set_running(true);
    // Part1 = Part0 * C0 * C1:Inverse(): snapped under the anchored part.
    CHECK_NEAR(position(hanging).x, 0, 1e-4);
    CHECK_NEAR(position(hanging).y, 47, 1e-4);
    run(world, 1.0);
    CHECK_NEAR(position(hanging).y, 47, 1e-4);  // held up by an anchored assembly
    CHECK(std::get<InstanceRef>(hanging->get("AssemblyRootPart")).get() == anchor.get());

    // Removing the anchor from the place frees the hanging part.
    anchor->set_parent(nullptr);
    run(world, 0.5);
    CHECK(position(hanging).y < 40);
    CHECK(!std::get<bool>(weld->get("Active")));
}

// PreSimulation sees the old positions, PostSimulation the new ones.
static void test_frame_order() {
    auto ws = make("Workspace");
    auto p = part(ws.get(), {0, 100, 0}, {2, 2, 2});
    PhysicsWorld world(ws);
    world.set_running(true);
    std::vector<std::string> log;
    double before = 0, after = 0;
    world.pre_simulation().connect([&](double) {
        log.push_back("pre");
        before = position(p).y;
    });
    world.post_simulation().connect([&](double) {
        log.push_back("post");
        after = position(p).y;
    });
    world.step(1.0 / 60);
    CHECK((log == std::vector<std::string>{"pre", "post"}));
    CHECK(before == 100 && after < 100);

    // A velocity set in PreSimulation applies in the same frame.
    world.pre_simulation().connect([&](double) { p->set("AssemblyLinearVelocity", Vector3{0, 60, 0}); });
    double y = position(p).y;
    world.step(1.0 / 60);
    CHECK(position(p).y > y);
}

// Edits made from a Changed handler while the world writes results back
// must still reach the world (a kill-plane script, a trigger that anchors).
static void test_handler_edits_during_write_back() {
    auto ws = make("Workspace");
    auto faller = part(ws.get(), {0, 100, 0}, {2, 2, 2});
    auto other = part(ws.get(), {10, 100, 0}, {2, 2, 2});
    PhysicsWorld world(ws);
    world.set_running(true);
    faller->changed().connect([&](const std::string& prop) {
        if (prop != "CFrame" || !faller->parent()) return;
        if (position(faller).y < 80) {
            faller->set_parent(nullptr);  // kill plane
            other->set("Anchored", true);
        }
    });
    run(world, 1.0);
    CHECK(!faller->parent());
    CHECK(world.body_count() == 1);
    CHECK(!world.is_simulated(*faller));
    double frozen = position(faller).y;
    double anchored_at = position(other).y;
    run(world, 0.5);
    CHECK(position(faller).y == frozen);      // no longer simulated
    CHECK(position(other).y == anchored_at);  // anchored from the handler: stopped
    CHECK(!world.is_awake(*other));
}

// A Changed handler that throws while the world writes derived properties
// (a script error, say) must not leave the world stuck. In edit mode no
// simulation step follows to reset anything, so the next edit must still
// update Mass.
static void test_handler_error_does_not_stop_the_world() {
    auto ws = make("Workspace");
    auto p = part(ws.get(), {0, 100, 0}, {2, 2, 2});
    PhysicsWorld world(ws);
    world.sync();
    double small = number(p, "Mass");
    bool throw_once = true;
    auto connection = p->changed().connect([&](const std::string& prop) {
        if (prop == "Mass" && throw_once) {
            throw_once = false;
            throw std::runtime_error("handler error");
        }
    });
    p->set("Size", Vector3{4, 4, 4});
    bool threw = false;
    try { world.sync(); } catch (const std::runtime_error&) { threw = true; }
    CHECK(threw);
    p->set("Size", Vector3{2, 2, 2});
    world.sync();
    CHECK_NEAR(number(p, "Mass"), small, 1e-3);
}

// What a simulated part reports each frame, and what stays right without
// being reported. The simulation writes only what can change from frame to
// frame; an assembly's mass and root part are written when its body is
// built. They must still be right while it moves, follow a rebuild during
// play, and come back if something else overwrites them.
static void test_write_back() {
    auto ws = make("Workspace");
    auto floor = part(ws.get(), {0, 0, 0}, {64, 2, 64});
    floor->set("Anchored", true);
    auto a = part(ws.get(), {0, 100, 0}, {2, 2, 2});
    auto b = part(ws.get(), {2, 100, 0}, {2, 2, 2});
    auto weld = make("WeldConstraint", ws.get());
    weld->set("Part0", InstanceRef(a));
    weld->set("Part1", InstanceRef(b));
    auto resting = part(ws.get(), {20, 2, 0}, {2, 2, 2});  // on the floor: falls asleep
    PhysicsWorld world(ws);
    world.set_running(true);
    run(world, 0.25);

    // One frame of a falling, welded part: its pose (CFrame and the
    // Position that goes with it), its velocity and where its assembly's
    // centre of mass is. Nothing else, and each once.
    std::vector<std::string> log;
    auto connection = b->changed().connect([&](const std::string& prop) { log.push_back(prop); });
    world.step(1.0 / 60);
    CHECK((log == std::vector<std::string>{"CFrame", "Position", "AssemblyLinearVelocity", "AssemblyCenterOfMass"}));
    for (const auto& p : {a, b}) {
        CHECK_NEAR(number(p, "AssemblyMass"), 2 * 0.7 * 8, 1e-3);
        CHECK(std::get<InstanceRef>(p->get("AssemblyRootPart")).get() == a.get());
    }

    // A rebuild during play reports the new mass on every part of the
    // assembly, in the frame it happens.
    log.clear();
    a->set("Size", Vector3{2, 4, 2});
    world.step(1.0 / 60);
    CHECK(std::count(log.begin(), log.end(), "AssemblyMass") == 1);
    CHECK_NEAR(number(a, "AssemblyMass"), 0.7 * 16 + 0.7 * 8, 1e-3);
    CHECK_NEAR(number(b, "AssemblyMass"), 0.7 * 16 + 0.7 * 8, 1e-3);
    log.clear();
    world.step(1.0 / 60);
    CHECK(std::count(log.begin(), log.end(), "AssemblyMass") == 0);  // unchanged: not reported again

    // Engine code can write these read-only values. The true ones come
    // back at the next frame, for a moving assembly and for a sleeping one.
    b->set("AssemblyMass", 1.0, Access::Engine);
    b->set("AssemblyRootPart", InstanceRef(b), Access::Engine);
    world.step(1.0 / 60);
    CHECK_NEAR(number(b, "AssemblyMass"), 0.7 * 16 + 0.7 * 8, 1e-3);
    CHECK(std::get<InstanceRef>(b->get("AssemblyRootPart")).get() == a.get());

    run(world, 3.0);
    CHECK(!world.is_awake(*resting));
    resting->set("AssemblyMass", 1.0, Access::Engine);
    world.step(1.0 / 60);
    CHECK_NEAR(number(resting, "AssemblyMass"), 0.7 * 8, 1e-3);
    CHECK(!world.is_awake(*resting));  // putting the value back does not wake it
}

// NaN, infinity and huge values from scripts never reach Jolt.
static void test_bad_values() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    auto ws = make("Workspace");
    auto good = part(ws.get(), {0, 100, 0}, {2, 2, 2});
    auto a = part(ws.get(), {10, 100, 0}, {2, 2, 2});
    auto b = part(ws.get(), {20, 100, 0}, {2, 2, 2});
    auto c = part(ws.get(), {30, 100, 0}, {2, 2, 2});
    auto welded = part(ws.get(), {40, 100, 0}, {2, 2, 2});
    auto weld = make("Weld", ws.get());
    weld->set("Part0", InstanceRef(good));
    weld->set("Part1", InstanceRef(welded));
    CFrame bad_c1;
    bad_c1.pos = {nan, 0, 0};
    weld->set("C1", bad_c1);
    PhysicsWorld world(ws);
    world.set_running(true);
    CHECK(!std::get<bool>(weld->get("Active")));

    CFrame far;
    far.pos = {1e30f, 0, 0};
    a->set("CFrame", far);
    b->set("Size", Vector3{-5, inf, 1e30f});
    c->set("Size", Vector3{nan, 1, 1});
    good->set("AssemblyLinearVelocity", Vector3{nan, inf, 0});
    ws->set("Gravity", static_cast<double>(nan));
    run(world, 0.5);
    CHECK(!world.is_simulated(*a));
    CHECK(!world.is_simulated(*b));
    CHECK(!world.is_simulated(*c));
    CHECK(position(b).y == 100);  // frozen where it was
    CHECK(world.is_simulated(*good));
    CHECK(position(good).y < 100 && is_finite_y(good));  // gravity kept its last good value

    CFrame nan_cf;
    nan_cf.pos = {nan, 0, 0};
    good->set("CFrame", nan_cf);
    run(world, 0.1);
    CHECK(!world.is_simulated(*good));

    // Usable values bring a part back.
    b->set("Size", Vector3{2, 2, 2});
    run(world, 0.1);
    CHECK(world.is_simulated(*b));
    // Huge but finite velocities are capped, not passed through.
    b->set("AssemblyLinearVelocity", Vector3{1e30f, 0, 0});
    world.step(1.0 / 60);
    CHECK(vec(b, "AssemblyLinearVelocity").x <= physics::kMaxSpeed + 1);
}

// One edit regroups only its own assembly, not every part in the place.
static void test_edits_stay_local() {
    auto ws = make("Workspace");
    std::vector<std::shared_ptr<Instance>> parts;
    for (int i = 0; i < 2000; ++i) {
        auto p = part(ws.get(), {float(i % 50) * 3, 0, float(i / 50) * 3}, {2, 2, 2});
        p->set("Anchored", true);
        parts.push_back(p);
    }
    PhysicsWorld world(ws);
    world.sync();
    CHECK(world.body_count() == 2000);
    CFrame moved;
    moved.pos = {500, 0, 0};
    parts[1234]->set("CFrame", moved);
    world.sync();
    CHECK(world.last_regroup_size() == 1);
    world.set_running(true);
    part(ws.get(), {0, 50, 0}, {1, 1, 1});
    world.step(1.0 / 60);
    CHECK(world.last_regroup_size() == 1);
    CHECK(world.body_count() == 2001);
}

// Roblox parts fall faster than Jolt's default 500 studs/s cap.
static void test_fast_falls() {
    auto ws = make("Workspace");
    auto p = part(ws.get(), {0, 5000, 0}, {2, 2, 2});
    PhysicsWorld world(ws);
    world.set_running(true);
    run(world, 4.0);
    CHECK(vec(p, "AssemblyLinearVelocity").y < -700);
}

// Fast parts hit thin walls and floors instead of stepping over them. One
// 240 Hz step moves a part further than it is wide once it is fast enough,
// so without a sweep along its path it lands on the far side untouched.
//
// Each case is checked against the closed form for a bounce, not only for
// "did it stay on the right side": a part that meets a fixed surface at
// speed v leaves at e * v (e is the contact's elasticity), so where it is
// at any later time is known. The sweep stops a part at the surface for
// the rest of that step, so the answer may be late by about a step.
static void test_fast_parts_do_not_tunnel() {
    const float e = 0.5f;
    auto set_elasticity = [&](const std::shared_ptr<Instance>& p) {
        p->set("CustomPhysicalProperties", std::optional<PhysicalProperties>(PhysicalProperties{0.7f, 0.3f, e, 1, 1}));
    };
    // Runs whole 60 Hz frames and returns the time that really passed.
    auto run_frames = [](PhysicsWorld& world, double seconds) {
        int frames = static_cast<int>(std::ceil(seconds * 60));
        for (int i = 0; i < frames; ++i) world.step(1.0 / 60);
        return frames / 60.0;
    };

    // A part fired at an anchored wall, with gravity off.
    for (float size : {0.5f, 1.0f, 2.0f}) {
        for (float thickness : {0.2f, 1.0f, 2.0f}) {
            for (float speed : {100.0f, 300.0f, 1000.0f, 3000.0f, physics::kMaxSpeed}) {
                auto ws = make("Workspace");
                ws->set("Gravity", 0.0);
                auto wall = part(ws.get(), {50, 0, 0}, {thickness, 40, 40});
                wall->set("Anchored", true);
                auto shot = part(ws.get(), {0, 0, 0}, {size, size, size});
                set_elasticity(wall);
                set_elasticity(shot);
                PhysicsWorld world(ws);
                world.set_running(true);
                shot->set("AssemblyLinearVelocity", Vector3{speed, 0, 0});
                double t = run_frames(world, 50.0 / speed + 0.25);

                double face = 50 - thickness / 2 - size / 2;  // the shot's centre when they touch
                double hit_time = face / speed;
                double expected = face - e * speed * (t - hit_time);
                double step_travel = speed / 240.0;
                CHECK(position(shot).x < face + 0.05);  // never past the wall's near face
                CHECK_NEAR(position(shot).x, expected, 1.5 * step_travel + 0.25);
                CHECK_NEAR(vec(shot, "AssemblyLinearVelocity").x, -e * speed, 0.01 * speed);
            }
        }
    }

    // A cube dropped from high up onto a floor one stud thick. It lands at
    // v = sqrt(2 g h) and leaves at e * v, so the first bounce tops out
    // e v / g seconds later, e^2 h above where the cube rests. Checking at
    // the top makes the answer insensitive to the step it lost on landing.
    for (float height : {200.0f, 1000.0f, 5000.0f}) {
        auto ws = make("Workspace");
        auto floor = part(ws.get(), {0, -0.5f, 0}, {512, 1, 512});  // top face at y = 0
        floor->set("Anchored", true);
        auto cube = part(ws.get(), {0, height + 1, 0}, {2, 2, 2});  // resting height is y = 1
        set_elasticity(floor);
        set_elasticity(cube);
        PhysicsWorld world(ws);
        world.set_running(true);
        const double g = 196.2;
        double fall_time = std::sqrt(2 * height / g);
        double rise_time = e * std::sqrt(2 * g * height) / g;
        run_frames(world, fall_time + rise_time);
        CHECK_NEAR(position(cube).y, 1 + e * e * height, 0.01 * e * e * height + 0.5);
    }

    // A fast part into a thin free plate, both unanchored: the plate takes
    // the hit. Momentum is kept, and they separate at e times the closing
    // speed (Newton's law of restitution). Hitting the plate's centre
    // leaves no spin to account for.
    {
        auto ws = make("Workspace");
        ws->set("Gravity", 0.0);
        auto plate = part(ws.get(), {50, 0, 0}, {0.2f, 8, 8});
        auto shot = part(ws.get(), {0, 0, 0}, {1, 1, 1});
        set_elasticity(plate);
        set_elasticity(shot);
        PhysicsWorld world(ws);
        world.set_running(true);
        shot->set("AssemblyLinearVelocity", Vector3{1000, 0, 0});
        run(world, 0.5);
        double m_shot = number(shot, "Mass"), m_plate = number(plate, "Mass");
        double v_shot = vec(shot, "AssemblyLinearVelocity").x, v_plate = vec(plate, "AssemblyLinearVelocity").x;
        CHECK(position(shot).x < position(plate).x);
        CHECK_NEAR(m_shot * v_shot + m_plate * v_plate, m_shot * 1000, m_shot * 1000 * 1e-3);
        CHECK_NEAR(v_plate - v_shot, e * 1000, 5);
    }

    // The sweep honours CanCollide: a wall that does not collide is still
    // flown through, and the part is exactly where its speed puts it.
    {
        auto ws = make("Workspace");
        ws->set("Gravity", 0.0);
        auto ghost_wall = part(ws.get(), {50, 0, 0}, {1, 40, 40});
        ghost_wall->set("Anchored", true);
        ghost_wall->set("CanCollide", false);
        auto shot = part(ws.get(), {0, 0, 0}, {1, 1, 1});
        PhysicsWorld world(ws);
        world.set_running(true);
        shot->set("AssemblyLinearVelocity", Vector3{1000, 0, 0});
        run(world, 0.5);
        CHECK_NEAR(position(shot).x, 500, 0.5);
    }
}

// A long thin part spinning fast moves its tips further in one step than a
// post is thick, and the straight-line sweep does not see rotation. The bar
// spins about Y through the origin; a thin post stands 3 studs from the
// centre, 30 degrees round from the bar. The bar's body is 0.4 thick, so it
// meets the post at about 24 degrees. One 240 Hz step at 150 rad/s turns it
// 36 degrees, past the post, with no overlap at either end of the step.
static void test_spinning_bars_do_not_tunnel() {
    const float kPi = 3.14159265f, post_angle = 30 * kPi / 180;
    for (float spin : {150.0f, 200.0f}) {
        auto ws = make("Workspace");
        ws->set("Gravity", 0.0);
        // A positive spin about Y turns +X toward -Z.
        auto post = part(ws.get(), {3 * std::cos(post_angle), 0, -3 * std::sin(post_angle)}, {0.2f, 40, 0.2f});
        post->set("Anchored", true);
        auto bar = part(ws.get(), {0, 0, 0}, {10, 0.4f, 0.4f});
        PhysicsWorld world(ws);
        world.set_running(true);
        bar->set("AssemblyAngularVelocity", Vector3{0, spin, 0});
        world.step(1.0 / 240);  // exactly one fixed step
        const CFrame c = std::get<CFrame>(bar->get("CFrame"));
        const float turned = std::atan2(-c.rot[6], c.rot[0]) * 180 / kPi;  // the bar's heading
        CHECK(turned < 31.0f);  // stopped at the post (about 24), not carried past it
    }
}

// Sleep: an assembly at rest stops simulating, and anything that changes
// what it rests on, or pushes it, wakes it again (the project research notes,
// "Physics sleep and throttling").
static void test_sleep_and_wake() {
    auto ws = make("Workspace");
    auto floor = part(ws.get(), {0, 0, 0}, {64, 2, 64});
    floor->set("Anchored", true);
    auto a = part(ws.get(), {0, 2, 0}, {2, 2, 2});
    auto b = part(ws.get(), {10, 2, 0}, {2, 2, 2});
    auto c = part(ws.get(), {-10, 2, 0}, {2, 2, 2});
    auto top = part(ws.get(), {-10, 4, 0}, {2, 2, 2});  // stacked on c
    PhysicsWorld world(ws);
    world.set_running(true);
    run(world, 3.0);
    CHECK(!world.is_awake(*a) && !world.is_awake(*b) && !world.is_awake(*c) && !world.is_awake(*top));
    CHECK(world.awake_parts().empty());

    // A velocity write wakes the assembly.
    b->set("AssemblyLinearVelocity", Vector3{0, 20, 0});
    world.step(1.0 / 60);
    CHECK(world.is_awake(*b));
    CHECK(world.awake_parts().size() == 1 && world.awake_parts()[0] == b.get());
    CHECK(!world.is_awake(*a));

    // The wake function on its own.
    world.wake(*a);
    CHECK(world.is_awake(*a));

    // Removing what a sleeping part rests on lets it fall.
    run(world, 3.0);
    CHECK(!world.is_awake(*top));
    c->set_parent(nullptr);
    run(world, 0.5);
    CHECK(position(top).y < 2.5);

    // So does making its support stop colliding.
    run(world, 3.0);
    CHECK(!world.is_awake(*a));
    floor->set("CanCollide", false);
    run(world, 0.5);
    CHECK(position(a).y < 0);
}

// A union's collision follows its CollisionFidelity. The union is a block
// with a notch cut across its top; a cube dropped over the notch falls into
// it when the union collides as convex pieces (Default, Precise), and lands
// on top when it collides as one hull or a box.
static double drop_into_notch(int fidelity) {
    auto ws = make("Workspace");
    auto floor = part(ws.get(), {0, 0, 0}, {64, 2, 64});
    floor->set("Anchored", true);
    auto base = part(nullptr, {0, 3, 0}, {6, 4, 4});     // y from 1 to 5
    base->set("Anchored", true);
    auto notch = part(nullptr, {0, 4, 0}, {2, 2, 6});    // x from -1 to 1, y from 3 to 5
    auto negated = modeling::negate(*notch).result;
    auto u = modeling::union_parts({base.get(), negated.get()}).result;
    CHECK(u != nullptr);
    if (!u) return 0;
    u->set("CollisionFidelity", EnumValue{"CollisionFidelity", fidelity});
    u->set_parent(ws.get());
    auto cube = part(ws.get(), {0, 9, 0}, {1, 1, 1});
    PhysicsWorld world(ws);
    world.set_running(true);
    run(world, 2.0);
    return position(cube).y;
}

static void test_union_collision_fidelity() {
    CHECK_NEAR(drop_into_notch(0), 3.5, 0.1);  // Default: rests on the notch floor (y = 3)
    CHECK_NEAR(drop_into_notch(3), 3.5, 0.1);  // PreciseConvexDecomposition
    CHECK_NEAR(drop_into_notch(1), 5.5, 0.1);  // Hull: the notch is covered over
    CHECK_NEAR(drop_into_notch(2), 5.5, 0.1);  // Box

    // Mass comes from the pieces, so the notch weighs nothing.
    auto ws = make("Workspace");
    auto base = part(nullptr, {0, 3, 0}, {6, 4, 4});
    auto notch = part(nullptr, {0, 4, 0}, {2, 2, 6});
    auto negated = modeling::negate(*notch).result;
    auto u = modeling::union_parts({base.get(), negated.get()}).result;
    u->set_parent(ws.get());
    auto block = part(ws.get(), {20, 3, 0}, {6, 4, 4});
    PhysicsWorld world(ws);
    world.sync();
    double ratio = number(u, "Mass") / number(block, "Mass");
    CHECK_NEAR(ratio, (96.0 - 16.0) / 96.0, 0.01);

    // Changing CollisionFidelity on a union already in the world rebuilds
    // it: as a Box it weighs as much as the plain block.
    u->set("CollisionFidelity", EnumValue{"CollisionFidelity", 2});
    world.sync();
    CHECK_NEAR(number(u, "Mass") / number(block, "Mass"), 1.0, 0.01);

    // A union with a curved part (more corners than one Jolt hull allows)
    // still gets a shape and falls onto the floor.
    auto ws2 = make("Workspace");
    auto floor = part(ws2.get(), {0, 0, 0}, {64, 2, 64});
    floor->set("Anchored", true);
    auto ball = part(nullptr, {0, 6, 0}, {4, 4, 4});
    ball->set("Shape", EnumValue{"PartType", 0});
    auto rod = part(nullptr, {3, 6, 0}, {6, 1, 1});
    auto rounded = modeling::union_parts({ball.get(), rod.get()}).result;
    rounded->set("CollisionFidelity", EnumValue{"CollisionFidelity", 3});
    rounded->set_parent(ws2.get());
    PhysicsWorld world2(ws2);
    world2.set_running(true);
    CHECK(world2.is_simulated(*rounded));
    run(world2, 3.0);
    CHECK(position(rounded).y > 1 && position(rounded).y < 4);
}

// Hollow unions collide as hollow. A cube dropped over a cup (a block with
// a pocket cut down into it from the top) comes to rest on the pocket's
// floor, and a cube dropped over a frame lying flat (a block with a hole
// right through it) falls through to the floor below. Both used to stay
// on top: every cut round a hollow looked no better than no cut, so the
// union was left as one solid piece.
static double drop_onto_hollow(Vector3 body_size, Vector3 hole_size, float hole_y, int fidelity) {
    auto ws = make("Workspace");
    auto floor = part(ws.get(), {0, 0, 0}, {64, 2, 64});
    floor->set("Anchored", true);
    auto body = part(nullptr, {0, 6, 0}, body_size);
    body->set("Anchored", true);
    auto hole = part(nullptr, {0, hole_y, 0}, hole_size);
    auto negated = modeling::negate(*hole).result;
    auto u = modeling::union_parts({body.get(), negated.get()}).result;
    CHECK(u != nullptr);
    if (!u) return 0;
    u->set("CollisionFidelity", EnumValue{"CollisionFidelity", fidelity});
    u->set_parent(ws.get());
    auto cube = part(ws.get(), {0, 12, 0}, {1, 1, 1});
    PhysicsWorld world(ws);
    world.set_running(true);
    run(world, 3.0);
    return position(cube).y;
}

static void test_hollow_union_collision() {
    // The cup: y from 4 to 8, with a pocket 4 wide from y = 5 up.
    const Vector3 cup{6, 4, 6}, pocket{4, 4, 4};
    CHECK_NEAR(drop_onto_hollow(cup, pocket, 7, 0), 5.5, 0.1);  // Default: on the pocket's floor
    CHECK_NEAR(drop_onto_hollow(cup, pocket, 7, 3), 5.5, 0.1);  // PreciseConvexDecomposition
    CHECK_NEAR(drop_onto_hollow(cup, pocket, 7, 1), 8.5, 0.1);  // Hull: covered over
    // The frame: a slab from y = 5.5 to 6.5 with a hole 4 wide through it.
    const Vector3 slab{6, 1, 6}, through{4, 2, 4};
    CHECK_NEAR(drop_onto_hollow(slab, through, 6, 0), 1.5, 0.1);  // Default: through, onto the floor (top at y = 1)
    CHECK_NEAR(drop_onto_hollow(slab, through, 6, 3), 1.5, 0.1);  // PreciseConvexDecomposition
    CHECK_NEAR(drop_onto_hollow(slab, through, 6, 1), 7.0, 0.1);  // Hull: lands on the slab
}

// A MeshPart collides as the hull of its mesh stretched to Size, or as its
// box with CollisionFidelity Box. The mesh is a corner tetrahedron, whose
// hull fills a sixth of its box, so its mass shows which shape it got.
static void test_mesh_part_collision() {
    const std::string obj = (std::filesystem::temp_directory_path() / "goblocks_physics_tet.obj").string();
    std::ofstream(obj) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    auto ws = make("Workspace");
    auto mesh = part(ws.get(), {0, 10, 0}, {4, 4, 4}, "MeshPart");
    mesh->set("MeshId", obj, Access::Engine);
    mesh->set("CollisionFidelity", EnumValue{"CollisionFidelity", 0});  // Default: a hull
    auto block = part(ws.get(), {20, 10, 0}, {4, 4, 4});
    auto boxed = part(ws.get(), {40, 10, 0}, {4, 4, 4}, "MeshPart");  // a new MeshPart collides as a Box
    boxed->set("MeshId", obj, Access::Engine);
    auto missing = part(ws.get(), {60, 10, 0}, {4, 4, 4}, "MeshPart");  // no file: a box
    missing->set("MeshId", std::string("rbxassetid://1"), Access::Engine);
    PhysicsWorld world(ws);
    world.sync();
    // Jolt rounds hull corners a little, so allow a few percent.
    CHECK_NEAR(number(mesh, "Mass") / number(block, "Mass"), 1.0 / 6, 0.02);
    CHECK_NEAR(number(boxed, "Mass") / number(block, "Mass"), 1.0, 0.01);
    CHECK_NEAR(number(missing, "Mass") / number(block, "Mass"), 1.0, 0.01);
}

// Records touch events as "part>other" names, in order.
struct TouchLog {
    std::vector<std::string> began, ended;
    explicit TouchLog(PhysicsWorld& world) {
        world.touched().connect([this](Instance* a, Instance* b) { began.push_back(a->name() + ">" + b->name()); });
        world.touch_ended().connect([this](Instance* a, Instance* b) { ended.push_back(a->name() + ">" + b->name()); });
    }
    static size_t count(const std::vector<std::string>& v, const std::string& s) {
        return static_cast<size_t>(std::count(v.begin(), v.end(), s));
    }
};

static std::shared_ptr<Instance> named(std::shared_ptr<Instance> p, const char* name) {
    p->set("Name", std::string(name));
    return p;
}

// Touched fires once for each side when a part lands, TouchEnded when it
// leaves; resting and sleeping fire nothing more.
static void test_touched_and_touch_ended() {
    auto ws = make("Workspace");
    auto floor = named(part(ws.get(), {0, 0, 0}, {64, 2, 64}), "Floor");
    floor->set("Anchored", true);
    auto box = named(part(ws.get(), {0, 3, 0}, {2, 2, 2}), "Box");
    PhysicsWorld world(ws);
    world.set_running(true);
    TouchLog log(world);
    run(world, 2.0);
    // It may bounce a few times; each landing is a touch, on both sides.
    size_t landings = TouchLog::count(log.began, "Box>Floor");
    CHECK(landings >= 1 && TouchLog::count(log.began, "Floor>Box") == landings);
    CHECK(TouchLog::count(log.ended, "Box>Floor") == landings - 1);

    // Resting fires nothing more, and neither does a rebuilt body (here:
    // a changed Material), which Jolt sees as contacts removed and added.
    const size_t began = log.began.size(), ended = log.ended.size();
    box->set("Material", EnumValue{"Material", 1088});
    run(world, 1.0);
    CHECK(log.began.size() == began && log.ended.size() == ended);

    // Thrown upward, it leaves the floor.
    box->set("AssemblyLinearVelocity", Vector3{0, 60, 0});
    run(world, 0.3);
    CHECK(TouchLog::count(log.ended, "Box>Floor") == landings && TouchLog::count(log.ended, "Floor>Box") == landings);

    // Two anchored parts never touch, even overlapping.
    auto a = named(part(ws.get(), {20, 0, 0}, {2, 2, 2}), "A");
    auto b = named(part(ws.get(), {20, 1, 0}, {2, 2, 2}), "B");
    a->set("Anchored", true);
    b->set("Anchored", true);
    run(world, 0.5);
    CHECK(TouchLog::count(log.began, "A>B") == 0);
}

// CanTouch off on either part: no events. CanCollide off: falls through,
// and still touches.
static void test_can_touch_and_can_collide() {
    auto ws = make("Workspace");
    auto floor = named(part(ws.get(), {0, 0, 0}, {64, 2, 64}), "Floor");
    floor->set("Anchored", true);
    auto quiet = named(part(ws.get(), {-10, 3, 0}, {2, 2, 2}), "Quiet");
    quiet->set("CanTouch", false);
    auto ghost = named(part(ws.get(), {10, 3, 0}, {2, 2, 2}), "Ghost");
    ghost->set("CanCollide", false);
    PhysicsWorld world(ws);
    world.set_running(true);
    TouchLog log(world);
    run(world, 2.0);
    CHECK_NEAR(position(quiet).y, 2, 0.1);  // still collides
    CHECK(TouchLog::count(log.began, "Quiet>Floor") == 0 && TouchLog::count(log.began, "Floor>Quiet") == 0);
    CHECK(position(ghost).y < -20);  // fell through
    CHECK(TouchLog::count(log.began, "Ghost>Floor") == 1 && TouchLog::count(log.ended, "Ghost>Floor") == 1);
}

// A welded assembly whose CanCollide-off part rests beside a colliding one
// stays on the floor (Jolt must not merge their contacts into one sensor
// contact), and the touch names the part that touched.
static void test_mixed_assembly_touches() {
    auto ws = make("Workspace");
    auto floor = named(part(ws.get(), {0, 0, 0}, {64, 2, 64}), "Floor");
    floor->set("Anchored", true);
    auto solid = named(part(ws.get(), {0, 2, 0}, {2, 2, 2}), "Solid");
    auto ghost = named(part(ws.get(), {2, 2, 0}, {2, 2, 2}), "Ghost");
    ghost->set("CanCollide", false);
    auto weld = make("WeldConstraint", solid.get());
    weld->set("Part0", InstanceRef{solid});
    weld->set("Part1", InstanceRef{ghost});
    PhysicsWorld world(ws);
    world.set_running(true);
    TouchLog log(world);
    run(world, 2.0);
    CHECK_NEAR(position(solid).y, 2, 0.1);
    CHECK(TouchLog::count(log.began, "Solid>Floor") >= 1 && TouchLog::count(log.began, "Ghost>Floor") >= 1);
}

// Groups that do not collide pass through each other. Their touches still
// fire unless Workspace.TouchesUseCollisionGroups is on.
static void test_collision_groups() {
    for (bool use_groups : {false, true}) {
        auto ws = make("Workspace");
        CollisionGroups groups;
        groups.add("Floors");
        groups.add("Ghosts");
        groups.set_collidable("Floors", "Ghosts", false);
        ws->set("CollisionGroups", groups.format(), Access::Engine);
        ws->set("TouchesUseCollisionGroups", use_groups, Access::Engine);
        auto floor = named(part(ws.get(), {0, 0, 0}, {64, 2, 64}), "Floor");
        floor->set("Anchored", true);
        floor->set("CollisionGroup", std::string("Floors"));
        auto ghost = named(part(ws.get(), {10, 3, 0}, {2, 2, 2}), "Ghost");
        ghost->set("CollisionGroup", std::string("Ghosts"));
        auto box = named(part(ws.get(), {-10, 3, 0}, {2, 2, 2}), "Box");
        box->set("CollisionGroup", std::string("Unregistered"));  // acts as Default
        PhysicsWorld world(ws);
        world.set_running(true);
        TouchLog log(world);
        run(world, 2.0);
        CHECK(position(ghost).y < -20);
        CHECK_NEAR(position(box).y, 2, 0.1);
        CHECK(TouchLog::count(log.began, "Ghost>Floor") == (use_groups ? 0u : 1u));

        // Changing the table at run time takes effect: a new ghost lands.
        groups.set_collidable("Floors", "Ghosts", true);
        ws->set("CollisionGroups", groups.format(), Access::Engine);
        auto ghost2 = named(part(ws.get(), {20, 3, 0}, {2, 2, 2}), "Ghost2");
        ghost2->set("CollisionGroup", std::string("Ghosts"));
        run(world, 2.0);
        CHECK_NEAR(position(ghost2).y, 2, 0.1);
        CHECK(TouchLog::count(log.began, "Ghost2>Floor") >= 1);
    }
}

// Motor6D.Transform (written by animation) moves Part1 within its body in
// Play, also when the body is anchored or resting, and identity puts it back.
static void test_motor_transform() {
    auto ws = make("Workspace");
    auto torso = part(ws.get(), {0, 10, 0}, {2, 2, 1});
    torso->set("Anchored", true);
    auto arm = part(ws.get(), {0, 0, 0}, {1, 2, 1});
    auto hand = part(ws.get(), {0, 0, 0}, {1, 1, 1});
    auto shoulder = make("Motor6D", torso.get());
    shoulder->set("Part0", InstanceRef(torso));
    shoulder->set("Part1", InstanceRef(arm));
    CFrame c0;
    c0.pos = {1.5f, 0, 0};
    shoulder->set("C0", c0);
    // The wrist is named from the hand's side, so the walk out from the
    // root goes through it backwards.
    auto wrist = make("Motor6D", hand.get());
    wrist->set("Part0", InstanceRef(hand));
    wrist->set("Part1", InstanceRef(arm));
    CFrame c1;
    c1.pos = {0, 1.5f, 0};
    wrist->set("C0", c1);
    PhysicsWorld world(ws);
    world.set_running(true);
    run(world, 1.0 / 60);
    CHECK_NEAR(position(arm).x, 1.5, 1e-4);
    CHECK_NEAR(position(arm).y, 10, 1e-4);
    CHECK_NEAR(position(hand).y, 8.5, 1e-4);

    CFrame lift;
    lift.pos = {0, 2, 0};
    shoulder->set("Transform", lift);
    run(world, 1.0 / 60);
    CHECK_NEAR(position(arm).y, 12, 1e-4);
    CHECK_NEAR(position(hand).y, 10.5, 1e-4);  // follows the arm it hangs from
    CHECK_NEAR(position(torso).y, 10, 1e-4);

    CFrame push;
    push.pos = {0, 0, 1};
    wrist->set("Transform", push);  // Arm = Hand * C0 * T: the hand moves the other way
    run(world, 1.0 / 60);
    CHECK_NEAR(position(hand).z, -1, 1e-4);

    shoulder->set("Transform", CFrame{});
    wrist->set("Transform", CFrame{});
    run(world, 1.0 / 60);
    CHECK_NEAR(position(arm).y, 10, 1e-4);
    CHECK_NEAR(position(hand).z, 0, 1e-4);
}

// ---- joints that move (design note 0013) ----

static std::shared_ptr<Instance> attachment(const std::shared_ptr<Instance>& part, Vector3 local = {}) {
    auto a = make("Attachment", part.get());
    CFrame cf;
    cf.pos = local;
    a->set("CFrame", cf);
    return a;
}

static std::shared_ptr<Instance> joint(const char* cls, Instance* parent, const std::shared_ptr<Instance>& a0,
                                       const std::shared_ptr<Instance>& a1) {
    auto j = make(cls);
    j->set("Attachment0", InstanceRef{a0.get()});
    j->set("Attachment1", InstanceRef{a1.get()});
    j->set_parent(parent);
    return j;
}

static CFrame turned_about_x(Vector3 pos, double radians) {
    CFrame cf;
    cf.pos = pos;
    float c = static_cast<float>(std::cos(radians)), s = static_cast<float>(std::sin(radians));
    cf.rot = {1, 0, 0, 0, c, -s, 0, s, c};
    return cf;
}

// Steps at 240 Hz for `seconds` and returns the mean time between the
// moments `value()` goes from above `middle` to below it.
template <class F>
static double period(PhysicsWorld& world, double seconds, double middle, F value) {
    std::vector<double> crossings;
    double last = value();
    for (int i = 1; i <= static_cast<int>(seconds * 240); ++i) {
        world.step(1.0 / 240);
        double now = value();
        if (last > middle && now <= middle) crossings.push_back(i / 240.0 - (now - middle) / (now - last) / 240.0);
        last = now;
    }
    if (crossings.size() < 2) return 0;
    return (crossings.back() - crossings.front()) / (crossings.size() - 1);
}

// Textbook periods from note 0013, held to 1%.
static void test_rod_and_hinge_pendulums() {
    const double g = 196.2, pi = std::numbers::pi, swing = 5 * pi / 180;
    {
        // Ball on a 10 stud rod: 2 pi sqrt(L/g) (1 + theta^2/16).
        auto ws = make("Workspace");
        auto pivot = part(ws.get(), {0, 50, 0}, {1, 1, 1});
        pivot->set("Anchored", true);
        auto ball = part(ws.get(), {0, 0, 0}, {1, 1, 1});
        ball->set("Shape", EnumValue{"PartType", 0});
        ball->set("CFrame", turned_about_x({0, static_cast<float>(50 - 10 * std::cos(swing)),
                                            static_cast<float>(10 * std::sin(swing))}, 0));
        auto rod = joint("RodConstraint", ws.get(), attachment(pivot), attachment(ball));
        rod->set("Length", 10.0);
        PhysicsWorld world(ws);
        world.sync();
        CHECK(std::get<bool>(rod->get("Active")));
        CHECK_NEAR(position(ball).z, 10 * std::sin(swing), 1e-4);  // edit mode moves nothing
        world.set_running(true);
        double t = period(world, 6, 0, [&] { return position(ball).z; });
        CHECK_NEAR(t, 2 * pi * std::sqrt(10 / g) * (1 + swing * swing / 16), 0.014);
        CHECK_NEAR(number(rod, "CurrentDistance"), 10, 0.01);
    }
    {
        // Bar 12 long and 1 thick hinged at its top end, turning about X:
        // 2 pi sqrt(I / (m g L/2)), I = m (L^2 + t^2)/12 + m (L/2)^2.
        auto ws = make("Workspace");
        auto base = part(ws.get(), {0, 50, 0}, {1, 1, 1});
        base->set("Anchored", true);
        base->set("CanCollide", false);
        auto bar = part(ws.get(), {}, {1, 12, 1});
        CFrame at = turned_about_x({0, 50, 0}, swing);
        at.pos = geometry::to_world(at, {0, -6, 0});
        bar->set("CFrame", at);
        auto hinge = joint("HingeConstraint", ws.get(), attachment(base), attachment(bar, {0, 6, 0}));
        PhysicsWorld world(ws);
        world.set_running(true);
        CHECK_NEAR(number(hinge, "CurrentAngle"), 5, 0.01);
        double t = period(world, 6, 0, [&] { return position(bar).z; });
        CHECK_NEAR(t, 2 * pi * std::sqrt((145.0 / 12 + 36) / (g * 6)), 0.013);
    }
}

// A mass on a spring, with gravity off: period 2 pi sqrt(m/k), the swing
// kept without damping and shrinking by e^(-cT/2m) a cycle with it.
static void test_spring() {
    for (double damping : {0.0, 20.0}) {
        auto ws = make("Workspace");
        ws->set("Gravity", 0.0);
        auto top = part(ws.get(), {0, 50, 0}, {1, 1, 1});
        top->set("Anchored", true);
        auto block = part(ws.get(), {0, 43, 0}, {2, 2, 2});
        block->set("CustomPhysicalProperties", std::optional<PhysicalProperties>(PhysicalProperties{2.5f, 0.3f, 0.5f, 1, 1}));
        auto spring = joint("SpringConstraint", ws.get(), attachment(top), attachment(block));
        spring->set("Stiffness", 500.0);
        spring->set("Damping", damping);
        spring->set("FreeLength", 5.0);
        PhysicsWorld world(ws);
        world.set_running(true);
        const double m = number(block, "AssemblyMass"), k = 500, pi = std::numbers::pi;
        CHECK_NEAR(m, 20, 1e-3);
        CHECK_NEAR(number(spring, "CurrentLength"), 7, 1e-4);
        // Lowest points: the block starts 2 studs below rest (y 45).
        std::vector<double> lows;
        double before = position(block).y, last = before;
        for (int i = 0; i < 240 * 5; ++i) {
            world.step(1.0 / 240);
            double now = position(block).y;
            if (last < before && last < now) lows.push_back(45 - last);
            before = last;
            last = now;
        }
        CHECK(lows.size() >= 2);
        if (lows.size() < 2) continue;
        const double w = std::sqrt(k / m - std::pow(damping / (2 * m), 2)), cycle = 2 * pi / w;
        if (damping == 0) {
            CHECK_NEAR(lows.back(), 2, 0.02);
            CHECK_NEAR(lows.size(), std::floor(5 / cycle), 1);
        } else {
            CHECK_NEAR(lows[1] / lows[0], std::exp(-damping * cycle / (2 * m)), 0.011);
        }
    }
}

// A ball falls freely on a slack rope, then hangs within its length.
static void test_rope() {
    auto ws = make("Workspace");
    auto top = part(ws.get(), {0, 50, 0}, {1, 1, 1});
    top->set("Anchored", true);
    auto ball = part(ws.get(), {0, 48, 0}, {1, 1, 1});
    auto rope = joint("RopeConstraint", ws.get(), attachment(top), attachment(ball));
    rope->set("Length", 10.0);
    PhysicsWorld world(ws);
    world.set_running(true);
    for (int i = 0; i < 48; ++i) world.step(1.0 / 240);
    // 48 fixed steps of free fall: g dt^2 (1 + 2 + ... + 48), the sum
    // the step-by-step integration makes of g t^2 / 2.
    CHECK_NEAR(position(ball).y, 48 - 196.2 / (240.0 * 240.0) * (48 * 49 / 2), 0.01);
    double farthest = 0;
    for (int i = 0; i < 480; ++i) {
        world.step(1.0 / 240);
        farthest = std::max(farthest, 50.0 - position(ball).y);
    }
    CHECK(farthest > 9.9 && farthest < 10.25);
    CHECK_NEAR(number(rope, "CurrentDistance"), 50 - position(ball).y, 1e-3);
}

// Hinge limits 20..70 stop the turn each way (Jolt gets -25..25).
static void test_hinge_limits() {
    auto ws = make("Workspace");
    ws->set("Gravity", 0.0);
    auto base = part(ws.get(), {0, 50, 0}, {1, 1, 1});
    base->set("Anchored", true);
    base->set("CanCollide", false);
    auto bar = part(ws.get(), {0, 50, 3}, {1, 1, 6});
    auto hinge = joint("HingeConstraint", ws.get(), attachment(base), attachment(bar, {0, 0, -3}));
    hinge->set("LimitsEnabled", true);
    hinge->set("LowerAngle", 20.0);
    hinge->set("UpperAngle", 70.0);
    PhysicsWorld world(ws);
    world.set_running(true);
    // Spun about its own centre; the hinge turns that into a slower turn
    // about the hinge. A limit stops it, rebounding a little (Jolt has no
    // restitution setting), so the test watches the farthest angle.
    auto farthest = [&](double spin) {
        bar->set("AssemblyAngularVelocity", Vector3{static_cast<float>(spin), 0, 0});
        double most = spin > 0 ? -180 : 180;
        for (int i = 0; i < 240; ++i) {
            world.step(1.0 / 240);
            double a = number(hinge, "CurrentAngle");
            most = spin > 0 ? std::max(most, a) : std::min(most, a);
        }
        return most;
    };
    CHECK_NEAR(farthest(10), 70, 1);
    CHECK_NEAR(farthest(-10), 20, 1);
}

// When a joint holds something: Active and its rules.
static void test_moving_joint_rules() {
    auto ws = make("Workspace");
    auto top = part(ws.get(), {0, 50, 0}, {1, 1, 1});
    top->set("Anchored", true);
    auto ball = part(ws.get(), {0, 45, 0}, {1, 1, 1});
    // A ball socket puts its attachments together: this one 5 above the ball.
    auto a0 = attachment(top), a1 = attachment(ball, {0, 5, 0});
    auto socket = joint("BallSocketConstraint", ws.get(), a0, a1);
    PhysicsWorld world(ws);
    auto active = [&] { world.sync(); return std::get<bool>(socket->get("Active")); };
    CHECK(active());

    socket->set("Enabled", false);
    CHECK(!active());
    socket->set("Enabled", true);
    CHECK(active());

    ball->set("Anchored", true);  // both anchored: nothing to hold
    CHECK(!active());
    ball->set("Anchored", false);
    CHECK(active());

    // Inside one assembly a weld already holds them.
    auto weld = make("WeldConstraint");
    weld->set("Part0", InstanceRef{top.get()});
    weld->set("Part1", InstanceRef{ball.get()});
    weld->set_parent(ws.get());
    CHECK(!active());
    weld->set_parent(nullptr);
    CHECK(active());

    // A ball socket holds the ball 5 below the anchor while it swings.
    world.set_running(true);
    ball->set("AssemblyLinearVelocity", Vector3{20, 0, 0});
    run(world, 1.0);
    Vector3 p = position(ball);
    CHECK_NEAR(std::sqrt(p.x * p.x + (p.y - 50) * (p.y - 50) + p.z * p.z), 5, 0.02);

    // An attachment moved to another part moves the joint's end.
    auto other = part(ws.get(), {10, 45, 0}, {1, 1, 1});
    a1->set_parent(other.get());
    CHECK(active());
    // Removing a part during Play takes its joints with it, safely.
    other->set_parent(nullptr);
    CHECK(!active());
    run(world, 0.1);
    a1->set_parent(ball.get());
    CHECK(active());
    socket->set_parent(nullptr);
    run(world, 0.1);
    CHECK(is_finite_y(ball));
}

// Hinge motor and servo, prismatic limits and servo (note 0013, step 3).
static void test_motors_and_servos() {
    auto setup = [](const char* cls, std::shared_ptr<Instance>& ws, std::shared_ptr<Instance>& bar) {
        ws = make("Workspace");
        ws->set("Gravity", 0.0);
        auto base = part(ws.get(), {0, 50, 0}, {1, 1, 1});
        base->set("Anchored", true);
        base->set("CanCollide", false);
        bar = part(ws.get(), {0, 50, 3}, {1, 1, 6});
        return joint(cls, ws.get(), attachment(base), attachment(bar, {0, 0, -3}));
    };
    std::shared_ptr<Instance> ws, bar;
    {
        auto hinge = setup("HingeConstraint", ws, bar);
        hinge->set("ActuatorType", EnumValue{"ActuatorType", 1});
        hinge->set("AngularVelocity", 2.0);
        hinge->set("MotorMaxTorque", 1e6);
        PhysicsWorld world(ws);
        world.set_running(true);
        run(world, 0.5);
        CHECK_NEAR(vec(bar, "AssemblyAngularVelocity").x, 2, 0.02);
        hinge->set("MotorMaxTorque", 0.0);  // no torque: the motor cannot hold
        bar->set("AssemblyAngularVelocity", Vector3{0, 0, 0});
        bar->set("AssemblyLinearVelocity", Vector3{0, 0, 0});
        run(world, 0.5);
        CHECK_NEAR(vec(bar, "AssemblyAngularVelocity").x, 0, 0.02);
    }
    {
        auto hinge = setup("HingeConstraint", ws, bar);
        hinge->set("ActuatorType", EnumValue{"ActuatorType", 2});
        hinge->set("TargetAngle", 90.0);
        hinge->set("AngularSpeed", 1.0);
        hinge->set("ServoMaxTorque", 1e6);
        PhysicsWorld world(ws);
        world.set_running(true);
        run(world, 0.5);  // still on its way, at AngularSpeed
        CHECK_NEAR(vec(bar, "AssemblyAngularVelocity").x, 1, 0.02);
        run(world, 2.0);
        CHECK_NEAR(number(hinge, "CurrentAngle"), 90, 0.5);
        hinge->set("TargetAngle", -170.0);  // the short way round, through 180
        hinge->set("AngularSpeed", 10.0);
        run(world, 0.1);
        CHECK(vec(bar, "AssemblyAngularVelocity").x > 0);
        run(world, 1.0);
        CHECK_NEAR(number(hinge, "CurrentAngle"), -170, 0.5);
    }
    {
        // Slides along the attachments' X: the bar lies along Z, so turn
        // nothing and push it along X.
        auto slide = setup("PrismaticConstraint", ws, bar);
        slide->set("LimitsEnabled", true);
        slide->set("LowerLimit", 2.0);
        slide->set("UpperLimit", 4.0);
        PhysicsWorld world(ws);
        world.set_running(true);
        bar->set("AssemblyLinearVelocity", Vector3{10, 0, 0});
        double most = 0;
        for (int i = 0; i < 240; ++i) {
            world.step(1.0 / 240);
            most = std::max(most, number(slide, "CurrentPosition"));
        }
        CHECK_NEAR(most, 4, 0.05);
        CHECK_NEAR(position(bar).y, 50, 0.01);  // only along X
        CHECK_NEAR(position(bar).z, 3, 0.01);
        slide->set("ActuatorType", EnumValue{"ActuatorType", 2});
        slide->set("TargetPosition", 3.0);
        slide->set("Speed", 5.0);
        slide->set("ServoMaxForce", 1e6);
        run(world, 1.0);
        CHECK_NEAR(number(slide, "CurrentPosition"), 3, 0.02);
        CHECK_NEAR(position(bar).x, 3, 0.02);
    }
}

// RigidConstraint holds its attachments together; NoCollisionConstraint
// lets two parts pass through each other.
static void test_rigid_and_no_collision() {
    auto ws = make("Workspace");
    auto top = part(ws.get(), {0, 50, 0}, {2, 2, 2});
    top->set("Anchored", true);
    auto hung = part(ws.get(), {0, 46, 0}, {1, 1, 1});
    auto rigid = joint("RigidConstraint", ws.get(), attachment(top, {0, -2, 0}), attachment(hung, {0, 1, 0}));
    PhysicsWorld world(ws);
    world.set_running(true);
    run(world, 1.0);
    CHECK(std::get<bool>(rigid->get("Active")));
    CHECK_NEAR(position(hung).y, 47, 0.01);  // pulled up to the attachment
    CHECK_NEAR(position(hung).x, 0, 0.01);

    auto floor = part(ws.get(), {0, 0, 0}, {20, 1, 20});
    floor->set("Anchored", true);
    auto box = part(ws.get(), {0, 5, 0}, {2, 2, 2});
    auto apart = make("NoCollisionConstraint");
    apart->set("Part0", InstanceRef{floor.get()});
    apart->set("Part1", InstanceRef{box.get()});
    apart->set_parent(ws.get());
    run(world, 1.0);
    CHECK(position(box).y < -20);  // fell through the floor
    apart->set("Enabled", false);
    box->set("CFrame", CFrame{{0, 5, 0}});
    box->set("AssemblyLinearVelocity", Vector3{0, 0, 0});
    run(world, 1.0);
    CHECK_NEAR(position(box).y, 1.5, 0.05);  // lands on it again
}

int main() {
    test_touched_and_touch_ended();
    test_can_touch_and_can_collide();
    test_mixed_assembly_touches();
    test_collision_groups();
    test_materials();
    test_assemblies();
    test_mass_properties();
    test_free_fall_and_edit_mode();
    test_anchored_and_can_collide();
    test_weld_constraint();
    test_weld_snaps_and_anchors();
    test_frame_order();
    test_handler_edits_during_write_back();
    test_handler_error_does_not_stop_the_world();
    test_write_back();
    test_bad_values();
    test_edits_stay_local();
    test_fast_falls();
    test_fast_parts_do_not_tunnel();
    test_spinning_bars_do_not_tunnel();
    test_sleep_and_wake();
    test_union_collision_fidelity();
    test_hollow_union_collision();
    test_mesh_part_collision();
    test_motor_transform();
    test_rod_and_hinge_pendulums();
    test_spring();
    test_rope();
    test_hinge_limits();
    test_moving_joint_rules();
    test_motors_and_servos();
    test_rigid_and_no_collision();
    if (failures) {
        std::fprintf(stderr, "%d physics check(s) failed\n", failures);
        return 1;
    }
    std::puts("physics: all checks passed");
    return 0;
}
