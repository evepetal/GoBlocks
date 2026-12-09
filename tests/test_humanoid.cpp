// Tests for Humanoid states, death and respawn (engine/characters,
// design note 0033). The rules take their inputs from the caller, so no
// physics world is needed here.
#include <cstdio>
#include <string>

#include "../engine/characters/humanoid_state.hpp"
#include "../engine/characters/respawn.hpp"
#include "../engine/characters/rig_presets.hpp"
#include "check.hpp"

using namespace goblocks;
using namespace goblocks::characters;
using S = HumanoidState;

namespace {

double health_of(const Instance& h) { return std::get<double>(h.get("Health", Access::Engine)); }

int count_joints(const Instance& i) {
    int n = (i.is_a("JointInstance") || i.is_a("WeldConstraint")) ? 1 : 0;
    for (const auto& c : i.children()) n += count_joints(*c);
    return n;
}

StateInputs ground(double horizontal = 0, double vertical = 0) { return {true, vertical, horizontal}; }
StateInputs airborne(double vertical = -1) { return {false, vertical, 0}; }

void test_walk_jump_fall_land() {
    for (RigPreset preset : {RigPreset::Blocky, RigPreset::Jointed}) {
        auto rig = build_rig(preset);
        Instance& h = *find_humanoid(*rig);
        CHECK(get_state(h) == S::None);
        CHECK(neck_intact(h));  // both presets have a Neck holding the Head

        update_state(h, ground(16));
        CHECK(get_state(h) == S::Running);
        CHECK(std::get<double>(h.get("RunSpeed", Access::Engine)) == 16);

        h.set("Jump", true, Access::Engine);
        update_state(h, ground(16));
        CHECK(get_state(h) == S::Jumping);
        CHECK(std::get<double>(h.get("RunSpeed", Access::Engine)) == -1);
        h.set("Jump", false, Access::Engine);  // the movement controller clears it
        update_state(h, ground(16, 20));        // rising but not yet off the floor
        CHECK(get_state(h) == S::Jumping);
        update_state(h, airborne(20));
        CHECK(get_state(h) == S::Freefall);
        update_state(h, ground());
        CHECK(get_state(h) == S::Landed);
        update_state(h, ground());
        CHECK(get_state(h) == S::Running);
        CHECK(std::get<double>(h.get("RunSpeed", Access::Engine)) == 0);

        // Walking off an edge.
        update_state(h, airborne());
        CHECK(get_state(h) == S::Freefall);
    }
}

void test_blocked_jump_lands() {
    auto rig = build_rig(RigPreset::Blocky);
    Instance& h = *find_humanoid(*rig);
    update_state(h, ground());
    h.set("Jump", true, Access::Engine);
    update_state(h, ground());
    h.set("Jump", false, Access::Engine);
    update_state(h, ground(0, 0));  // a ceiling stopped it at once
    CHECK(get_state(h) == S::Landed);
}

void test_disabled_and_flags() {
    auto rig = build_rig(RigPreset::Blocky);
    Instance& h = *find_humanoid(*rig);
    update_state(h, ground());
    set_state_enabled(h, S::Freefall, false);
    CHECK(!state_enabled(h, S::Freefall));
    update_state(h, airborne());
    CHECK(get_state(h) == S::Running);
    set_state_enabled(h, S::Freefall, true);
    CHECK(state_enabled(h, S::Freefall));

    h.set("PlatformStand", true, Access::Engine);
    update_state(h, ground());
    CHECK(get_state(h) == S::PlatformStanding);
    h.set("PlatformStand", false, Access::Engine);
    h.set("Sit", true, Access::Engine);
    update_state(h, ground());
    CHECK(get_state(h) == S::Seated);
    h.set("Jump", true, Access::Engine);  // jumping out of the seat
    update_state(h, ground());
    CHECK(get_state(h) == S::Jumping);
    CHECK(!std::get<bool>(h.get("Sit", Access::Engine)));
    h.set("Jump", false, Access::Engine);

    // Physics is left only by a script.
    set_state(h, S::Physics);
    update_state(h, ground());
    CHECK(get_state(h) == S::Physics);

    // EvaluateStateMachine off: only death is checked.
    set_state(h, S::Running);
    h.set("EvaluateStateMachine", false, Access::Engine);
    update_state(h, airborne());
    CHECK(get_state(h) == S::Running);
    h.set("Health", 0.0, Access::Engine);
    update_state(h, airborne());
    CHECK(get_state(h) == S::Dead);
}

void test_health_and_death() {
    auto rig = build_rig(RigPreset::Jointed);
    Instance& h = *find_humanoid(*rig);
    h.set("Health", 250.0, Access::Engine);
    update_state(h, ground());
    CHECK(health_of(h) == 100);  // clamped to MaxHealth

    CHECK(count_joints(*rig) > 0);
    h.set("Health", -5.0, Access::Engine);
    update_state(h, ground());
    CHECK(get_state(h) == S::Dead);
    CHECK(health_of(h) == 0);
    CHECK(count_joints(*rig) == 0);  // BreakJointsOnDeath
    update_state(h, ground());
    CHECK(get_state(h) == S::Dead);  // final

    // Dead disabled: Health 0 does not kill.
    auto rig2 = build_rig(RigPreset::Blocky);
    Instance& h2 = *find_humanoid(*rig2);
    set_state_enabled(h2, S::Dead, false);
    h2.set("Health", 0.0, Access::Engine);
    update_state(h2, ground());
    CHECK(get_state(h2) == S::Running);

    // BreakJointsOnDeath off keeps the body together; a script's
    // ChangeState(Dead) is handled the same as Health reaching 0.
    auto rig3 = build_rig(RigPreset::Blocky);
    Instance& h3 = *find_humanoid(*rig3);
    h3.set("BreakJointsOnDeath", false, Access::Engine);
    int joints = count_joints(*rig3);
    set_state(h3, S::Dead);
    update_state(h3, ground());
    CHECK(health_of(h3) == 0);
    CHECK(count_joints(*rig3) == joints);
}

void test_requires_neck() {
    for (RigPreset preset : {RigPreset::Blocky, RigPreset::Jointed}) {
        auto rig = build_rig(preset);
        Instance& h = *find_humanoid(*rig);
        update_state(h, ground());
        CHECK(get_state(h) == S::Running);
        // Remove the neck: with RequiresNeck the humanoid dies.
        for (Instance* part : {rig->find_first_child("Head"), rig->find_first_child("Torso"),
                               rig->find_first_child("UpperTorso")}) {
            if (!part) continue;
            if (Instance* neck = part->find_first_child("Neck")) neck->set_parent(nullptr);
        }
        CHECK(!neck_intact(h));
        h.set("RequiresNeck", false, Access::Engine);
        update_state(h, ground());
        CHECK(get_state(h) == S::Running);
        h.set("RequiresNeck", true, Access::Engine);
        update_state(h, ground());
        CHECK(get_state(h) == S::Dead);
    }
}

void test_respawn() {
    auto players = Instance::create("Players", Access::Engine);
    auto player = Instance::create("Player", Access::Engine);
    player->set_parent(players.get());
    auto workspace = Instance::create("Workspace", Access::Engine);
    int spawned = 0;
    SpawnFn spawn = [&](Instance& p) {
        auto rig = build_rig(RigPreset::Blocky);
        rig->set_parent(workspace.get());
        p.set("Character", InstanceRef(rig), Access::Engine);
        ++spawned;
    };
    load_character(*player, spawn);
    CHECK(spawned == 1);
    auto first = std::get<InstanceRef>(player->get("Character", Access::Engine)).lock();
    CHECK(first && first->parent() == workspace.get());

    Respawner respawner;
    respawner.step(*players, 1, spawn);  // alive: nothing happens
    CHECK(spawned == 1);
    find_humanoid(*first)->set("Health", 0.0, Access::Engine);
    update_state(*find_humanoid(*first), ground());
    respawner.step(*players, 3, spawn);  // RespawnTime is 5
    CHECK(spawned == 1);
    respawner.step(*players, 2.5, spawn);
    CHECK(spawned == 2);
    auto second = std::get<InstanceRef>(player->get("Character", Access::Engine)).lock();
    CHECK(second && second != first);
    CHECK(first->parent() == nullptr);  // the old body is gone

    // CharacterAutoLoads off: no respawn.
    players->set("CharacterAutoLoads", false, Access::Engine);
    find_humanoid(*second)->set("Health", 0.0, Access::Engine);
    update_state(*find_humanoid(*second), ground());
    respawner.step(*players, 10, spawn);
    CHECK(spawned == 2);
    // A script's LoadCharacter still works, and the dead one is forgotten.
    load_character(*player, spawn);
    CHECK(spawned == 3);
    players->set("CharacterAutoLoads", true, Access::Engine);
    respawner.step(*players, 10, spawn);
    CHECK(spawned == 3);
}

}  // namespace

int main() {
    test_walk_jump_fall_land();
    test_blocked_jump_lands();
    test_disabled_and_flags();
    test_health_and_death();
    test_requires_neck();
    test_respawn();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    else std::printf("humanoid: all tests passed\n");
    return failures == 0 ? 0 : 1;
}
