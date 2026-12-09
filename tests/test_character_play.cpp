// Tests for the default character in Play: spawning, walking, jumping and
// the follow camera. Walking runs against the real physics world, because
// what matters is that the character moves at its walk speed over a floor,
// not only that a velocity gets written.
#include <cmath>
#include <cstdio>

#include "../engine/characters/follow_camera.hpp"
#include "../engine/characters/humanoid_controller.hpp"
#include "../engine/characters/humanoid_state.hpp"
#include "../engine/characters/spawn.hpp"
#include "../engine/physics/physics_world.hpp"
#include "check.hpp"

using namespace goblocks;
using namespace goblocks::characters;

namespace {

struct World {
    std::shared_ptr<Instance> game = Instance::create("DataModel", Access::Engine);
    std::shared_ptr<Instance> workspace;
    std::shared_ptr<Instance> player;
    std::shared_ptr<Instance> floor;
    std::shared_ptr<Instance> character;
    Instance* humanoid = nullptr;
    Instance* root = nullptr;

    World() {
        workspace = Instance::create("Workspace", Access::Engine);
        workspace->set_parent(game.get());
        auto camera = Instance::create("Camera", Access::Engine);
        camera->set_parent(workspace.get());
        workspace->set("CurrentCamera", InstanceRef(camera), Access::Engine);
        floor = Instance::create("Part", Access::Engine);
        floor->set("Size", Vector3{400, 4, 400}, Access::Engine);
        floor->set("CFrame", CFrame{{0, -2, 0}}, Access::Engine);  // top face at y = 0
        floor->set("Anchored", true, Access::Engine);
        floor->set_parent(workspace.get());
        player = Instance::create("Player", Access::Engine);
        character = spawn_character(*game, *player, RigPreset::Jointed);
        humanoid = character->find_first_child("Humanoid");
        root = character->find_first_child("HumanoidRootPart");
    }
    Vector3 pos() const { return std::get<CFrame>(root->get("CFrame", Access::Engine)).pos; }
    Vector3 velocity() const { return std::get<Vector3>(root->get("AssemblyLinearVelocity", Access::Engine)); }
};

// One second of Play: the controller, then physics, as editor/play.cpp does.
void run(World& w, physics::PhysicsWorld& physics, double seconds) {
    for (int i = 0, n = int(std::lround(seconds * 60)); i < n; ++i) {
        step_humanoids(*w.workspace, 1.0 / 60);
        physics.step(1.0 / 60);
    }
}

void test_spawn() {
    World w;
    CHECK(w.character && w.character->parent() == w.workspace.get());
    CHECK(std::get<InstanceRef>(w.player->get("Character", Access::Engine)).get() == w.character.get());
    CHECK(std::get<InstanceRef>(w.humanoid->get("RootPart", Access::Engine)).get() == w.root);
    CHECK(w.character->name() == "Player");
    // The camera follows the new character.
    Instance* cam = std::get<InstanceRef>(w.workspace->get("CurrentCamera", Access::Engine)).get();
    CHECK(std::get<InstanceRef>(cam->get("CameraSubject", Access::Engine)).get() == w.humanoid);

    // A SpawnLocation decides where the character stands; a disabled one does not.
    auto bad = Instance::create("SpawnLocation", Access::Engine);
    bad->set("Enabled", false, Access::Engine);
    bad->set("CFrame", CFrame{{50, 1, 0}}, Access::Engine);
    bad->set_parent(w.workspace.get());
    auto good = Instance::create("SpawnLocation", Access::Engine);
    good->set("CFrame", CFrame{{20, 1, 30}}, Access::Engine);
    good->set("Size", Vector3{4, 1, 4}, Access::Engine);
    good->set_parent(w.workspace.get());
    auto player2 = Instance::create("Player", Access::Engine);
    auto second = spawn_character(*w.game, *player2, RigPreset::Blocky);
    const Vector3 p = std::get<CFrame>(second->find_first_child("HumanoidRootPart")->get("CFrame", Access::Engine)).pos;
    CHECK_NEAR(p.x, 20, 0.01);
    CHECK_NEAR(p.z, 30, 0.01);
    CHECK(p.y > 1.5);

    // No Workspace: nothing to do, no crash.
    auto empty = Instance::create("DataModel", Access::Engine);
    CHECK(!spawn_character(*empty, *player2, RigPreset::Blocky));
}

// The rig Avatar Settings chose (StarterPlayer.CharacterRig) is the one that
// spawns, and a custom rig that cannot work falls back to Jointed.
void test_rig_choice() {
    World w;
    auto starter = Instance::create("StarterPlayer", Access::Engine);
    starter->set_parent(w.game.get());
    auto spawn_one = [&] {
        auto p = Instance::create("Player", Access::Engine);
        return spawn_character(*w.game, *p);
    };
    CHECK(spawn_one()->find_first_child("UpperTorso"));  // the default is Jointed
    starter->set("CharacterRig", EnumValue{"CharacterRig", 0}, Access::Engine);
    CHECK(spawn_one()->find_first_child("Torso"));  // Blocky has one Torso part

    auto custom = Instance::create("Model", Access::Engine);
    custom->set("Name", std::string("StarterCharacter"), Access::Engine);
    custom->set_parent(starter.get());
    starter->set("CharacterRig", EnumValue{"CharacterRig", 2}, Access::Engine);
    CHECK(spawn_one()->find_first_child("UpperTorso"));  // an empty custom rig: Jointed
    auto human = Instance::create("Humanoid", Access::Engine);
    human->set_parent(custom.get());
    auto root = Instance::create("Part", Access::Engine);
    root->set("Name", std::string("HumanoidRootPart"), Access::Engine);
    root->set("Size", Vector3{2, 2, 1}, Access::Engine);
    root->set("CFrame", CFrame{{0, 50, 0}}, Access::Engine);  // authored far above the origin
    root->set_parent(custom.get());
    auto mine = spawn_one();
    CHECK(mine->find_first_child("HumanoidRootPart") && !mine->find_first_child("UpperTorso"));
    // Its feet (the lowest part's bottom) were put on the floor, not left at y = 50.
    const float y = std::get<CFrame>(mine->find_first_child("HumanoidRootPart")->get("CFrame", Access::Engine)).pos.y;
    CHECK_NEAR(y, 1.1, 0.05);
}

void test_walk_and_stop() {
    World w;
    physics::PhysicsWorld physics(w.workspace);
    physics.set_running(true);
    run(w, physics, 1.5);  // settle on the floor
    CHECK(std::fabs(w.velocity().y) < 1);
    const Vector3 start = w.pos();

    w.humanoid->set("MoveDirection", Vector3{1, 0, 0}, Access::Engine);  // toward +X
    run(w, physics, 1.0);
    const Vector3 moved = w.pos();
    // Walk speed is 16 studs per second; friction against the floor takes a little.
    CHECK(moved.x - start.x > 13 && moved.x - start.x < 17);
    CHECK_NEAR(moved.z, start.z, 0.5);
    CHECK_NEAR(moved.y, start.y, 0.3);  // stays on the floor, no bouncing
    // AutoRotate turned it to face +X: the look vector is minus the back column.
    const CFrame cf = std::get<CFrame>(w.root->get("CFrame", Access::Engine));
    CHECK_NEAR(-cf.rot[2], 1, 0.05);
    CHECK_NEAR(cf.rot[4], 1, 0.001);  // upright

    w.humanoid->set("MoveDirection", Vector3{}, Access::Engine);
    run(w, physics, 0.5);
    CHECK(std::fabs(w.velocity().x) < 0.5);
}

void test_jump() {
    World w;
    physics::PhysicsWorld physics(w.workspace);
    physics.set_running(true);
    run(w, physics, 1.5);
    const float rest = w.pos().y;
    w.humanoid->set("Jump", true, Access::Engine);
    float highest = rest;
    for (int i = 0; i < 90; ++i) {
        step_humanoids(*w.workspace, 1.0 / 60);
        physics.step(1.0 / 60);
        highest = std::max(highest, w.pos().y);
    }
    // JumpPower 50 under gravity 196.2 rises about 50^2 / (2 * 196.2) = 6.4 studs.
    CHECK(highest - rest > 5.0 && highest - rest < 7.5);
    CHECK(!std::get<bool>(w.humanoid->get("Jump", Access::Engine)));  // used up
    CHECK_NEAR(w.pos().y, rest, 0.3);  // and landed again

    // In the air Jump does nothing: no second jump from mid-air.
    w.humanoid->set("Jump", true, Access::Engine);
    run(w, physics, 0.2);
    float y = w.pos().y;
    w.humanoid->set("Jump", true, Access::Engine);
    run(w, physics, 0.1);
    CHECK(w.pos().y - y < 2.5);
}

void test_no_control_when_dead() {
    World w;
    physics::PhysicsWorld physics(w.workspace);
    physics.set_running(true);
    run(w, physics, 1.5);
    const float x0 = w.pos().x;
    w.humanoid->set("Health", 0.0, Access::Engine);
    w.humanoid->set("MoveDirection", Vector3{1, 0, 0}, Access::Engine);
    run(w, physics, 0.5);
    CHECK_NEAR(w.pos().x, x0, 0.5);
}

// The controller keeps the Humanoid's state (design note 0017): standing
// is Running, a jump goes Jumping, Freefall, Landed, then Running again;
// Physics stops the controller moving it.
void test_states_in_play() {
    World w;
    physics::PhysicsWorld physics(w.workspace);
    physics.set_running(true);
    run(w, physics, 1.5);
    CHECK(get_state(*w.humanoid) == HumanoidState::Running);
    w.humanoid->set("Jump", true, Access::Engine);
    step_humanoids(*w.workspace, 1.0 / 60);
    CHECK(get_state(*w.humanoid) == HumanoidState::Jumping);
    physics.step(1.0 / 60);
    std::vector<HumanoidState> seen;
    for (int i = 0; i < 90; ++i) {
        step_humanoids(*w.workspace, 1.0 / 60);
        physics.step(1.0 / 60);
        HumanoidState s = get_state(*w.humanoid);
        if (seen.empty() || seen.back() != s) seen.push_back(s);
    }
    const std::vector<HumanoidState> want{HumanoidState::Freefall, HumanoidState::Landed, HumanoidState::Running};
    CHECK(seen == want);

    set_state(*w.humanoid, HumanoidState::Physics);
    const float x0 = w.pos().x;
    w.humanoid->set("MoveDirection", Vector3{1, 0, 0}, Access::Engine);
    run(w, physics, 0.5);
    CHECK(get_state(*w.humanoid) == HumanoidState::Physics);
    CHECK_NEAR(w.pos().x, x0, 0.5);
}

void test_follow_camera() {
    FollowCamera cam;
    const Vector3 focus{10, 5, 10};
    // Starts behind the subject (+Z when it faces -Z), above it.
    const Vector3 p = cam.position(focus);
    CHECK(p.z > focus.z + 10 && p.y > focus.y);
    // Dragging right turns the view right: the camera swings to the left.
    cam.update({100, 0, 0});
    CHECK(cam.position(focus).x < focus.x - 1);
    // Zoom stays inside its limits.
    for (int i = 0; i < 100; ++i) cam.update({0, 0, 1});
    CHECK_NEAR(cam.distance, cam.min_distance, 1e-4);
    for (int i = 0; i < 100; ++i) cam.update({0, 0, -1});
    CHECK_NEAR(cam.distance, cam.max_distance, 1e-3);
    // Looking can never flip the view over the top.
    cam.update({0, 100000, 0});
    const Vector3 top = cam.position(focus);
    CHECK(std::isfinite(top.x) && top.y - focus.y < cam.distance);
}

}  // namespace

int main() {
    test_spawn();
    test_rig_choice();
    test_walk_and_stop();
    test_jump();
    test_no_control_when_dead();
    test_states_in_play();
    test_follow_camera();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    else std::printf("character_play: all tests passed\n");
    return failures == 0 ? 0 : 1;
}
