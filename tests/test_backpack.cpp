// Tests for engine/backpack: equipping a Tool, its events and activation
// (docs/design/0017-tools-and-hotbar.md). The character is a real rig from
// engine/characters, the scripts are real Luau, and one test walks the
// character in the physics world to see the tool go with the hand.
#include <cmath>
#include <string>
#include <vector>

#include "../engine/backpack/backpack.hpp"
#include "../engine/characters/humanoid_controller.hpp"
#include "../engine/characters/spawn.hpp"
#include "../engine/geometry/cframe_math.hpp"
#include "../engine/physics/physics_world.hpp"
#include "../engine/script/script_vm.hpp"
#include "check.hpp"

using namespace goblocks;

namespace {

std::vector<std::string> errors;

struct World {
    std::shared_ptr<Instance> game = Instance::create("DataModel", Access::Engine);
    std::shared_ptr<Instance> workspace, player, character, tool, handle;
    std::unique_ptr<script::ScriptVM> vm;
    std::shared_ptr<backpack::ToolHost> host;

    explicit World(characters::RigPreset preset = characters::RigPreset::Jointed) {
        workspace = Instance::create("Workspace", Access::Engine);
        workspace->set_parent(game.get());
        auto floor = Instance::create("Part", Access::Engine);
        floor->set("Size", Vector3{400, 4, 400}, Access::Engine);
        floor->set("CFrame", CFrame{{0, -2, 0}}, Access::Engine);
        floor->set("Anchored", true, Access::Engine);
        floor->set_parent(workspace.get());
        auto players = Instance::create("Players", Access::Engine);
        players->set_parent(game.get());
        player = Instance::create("Player", Access::Engine);
        player->set_parent(players.get());
        auto bag = Instance::create("Backpack", Access::Engine);
        bag->set_parent(player.get());
        character = characters::spawn_character(*game, *player, preset);

        tool = Instance::create("Tool", Access::Engine);
        tool->set("Name", std::string("Sword"), Access::Engine);
        tool->set("Grip", CFrame{{0, -1, 0}}, Access::Engine);
        handle = Instance::create("Part", Access::Engine);
        handle->set("Name", std::string("Handle"), Access::Engine);
        handle->set_parent(tool.get());
        tool->set_parent(bag.get());

        vm = std::make_unique<script::ScriptVM>(game, [](script::OutputKind kind, std::string_view text) {
            if (kind == script::OutputKind::Error) errors.emplace_back(text);
        });
        host = backpack::ToolHost::install(*vm);
    }
    Instance* humanoid() const { return character->find_first_child("Humanoid"); }
    bool run(const char* source) {
        const size_t before = errors.size();
        const bool ok = vm->run_source(source);
        for (size_t i = before; i < errors.size(); ++i) std::fprintf(stderr, "  luau: %s\n", errors[i].c_str());
        return ok && errors.size() == before;
    }
};

CFrame cframe_of(const Instance& i) { return std::get<CFrame>(i.get("CFrame", Access::Engine)); }

void test_equip_and_unequip() {
    World w;
    Instance* bag = w.player->find_first_child("Backpack");
    CHECK(backpack::equipped_tool(*w.character) == nullptr);
    CHECK(backpack::backpack_of(*w.character) == bag);

    CHECK(backpack::equip_tool(*w.character, *w.tool));
    CHECK(w.tool->parent() == w.character.get());
    CHECK(backpack::equipped_tool(*w.character) == w.tool.get());

    // The Handle hangs from the right hand by a weld at the hand's grip
    // attachment, and already sits where the weld holds it.
    Instance* hand = w.character->find_first_child("RightHand");
    Instance* grip = hand->find_first_child("RightGrip");
    CHECK(grip && grip->is_a("Weld"));
    CHECK(std::get<InstanceRef>(grip->get("Part0", Access::Engine)).get() == hand);
    CHECK(std::get<InstanceRef>(grip->get("Part1", Access::Engine)).get() == w.handle.get());
    const CFrame expected = geometry::multiply(
        geometry::multiply(cframe_of(*hand), std::get<CFrame>(grip->get("C0", Access::Engine))),
        geometry::inverse(CFrame{{0, -1, 0}}));
    CHECK_NEAR(cframe_of(*w.handle).pos.x, expected.pos.x, 1e-4);
    CHECK_NEAR(cframe_of(*w.handle).pos.y, expected.pos.y, 1e-4);

    // Equipping a second tool puts the first back in the Backpack.
    auto axe = Instance::create("Tool", Access::Engine);
    axe->set("Name", std::string("Axe"), Access::Engine);
    axe->set_parent(bag);
    CHECK(backpack::equip_tool(*w.character, *axe));
    CHECK(w.tool->parent() == bag);
    CHECK(backpack::equipped_tool(*w.character) == axe.get());
    CHECK(hand->find_first_child("RightGrip") == nullptr);  // the axe has no Handle

    backpack::unequip_tools(*w.character);
    CHECK(axe->parent() == bag);
    CHECK(backpack::equipped_tool(*w.character) == nullptr);
}

void test_refusals() {
    World w;
    w.tool->set("Enabled", false, Access::Engine);
    CHECK(!backpack::equip_tool(*w.character, *w.tool));
    CHECK(w.tool->parent() == w.player->find_first_child("Backpack"));
    CHECK(!backpack::equip_tool(*w.character, *w.handle));  // not a Tool
    auto crate = Instance::create("Model", Access::Engine);  // no Humanoid
    w.tool->set("Enabled", true, Access::Engine);
    CHECK(!backpack::equip_tool(*crate, *w.tool));
}

void test_blocky_rig() {
    World w(characters::RigPreset::Blocky);
    CHECK(backpack::equip_tool(*w.character, *w.tool));
    bool welded = false;
    for (const auto& part : w.character->children())
        if (part->find_first_child("RightGrip")) welded = true;
    CHECK(welded);
}

void test_script_events() {
    World w;
    CHECK(w.run(R"(
        local char = workspace:FindFirstChildOfClass("Model")
        local humanoid = char:FindFirstChildOfClass("Humanoid")
        local tool = game.Players.Player.Backpack.Sword
        _G.log = {}
        tool.Equipped:Connect(function() table.insert(_G.log, "equipped") end)
        tool.Unequipped:Connect(function() table.insert(_G.log, "unequipped") end)
        tool.Activated:Connect(function() table.insert(_G.log, "activated") end)
        tool.Deactivated:Connect(function() table.insert(_G.log, "deactivated") end)

        tool:Activate()                       -- in the Backpack: nothing happens
        humanoid:EquipTool(tool)
        tool:Activate()
        humanoid:UnequipTools()
        -- A script that only sets Parent still gets the events.
        tool.Parent = char
        tool.Parent = game.Players.Player.Backpack
        assert(table.concat(_G.log, ",") == "equipped,activated,unequipped,equipped,unequipped",
            table.concat(_G.log, ","))
    )"));

    // The editor's click goes through the host, and a disabled tool ignores it.
    w.run("local t = game.Players.Player.Backpack.Sword; game.Workspace:FindFirstChildOfClass('Model').Humanoid:EquipTool(t); _G.log = {}");
    w.host->activate(*w.tool);
    w.host->deactivate(*w.tool);
    w.tool->set("Enabled", false, Access::Engine);
    w.host->activate(*w.tool);
    CHECK(w.run("assert(table.concat(_G.log, ',') == 'activated,deactivated', table.concat(_G.log, ','))"));
}

void test_tool_follows_hand() {
    World w;
    physics::PhysicsWorld physics(w.workspace);
    physics.set_running(true);
    for (int i = 0; i < 90; ++i) physics.step(1.0 / 60);  // settle on the floor
    CHECK(backpack::equip_tool(*w.character, *w.tool));
    w.humanoid()->set("MoveDirection", Vector3{1, 0, 0}, Access::Engine);
    for (int i = 0; i < 60; ++i) {
        characters::step_humanoids(*w.workspace, 1.0 / 60);
        physics.step(1.0 / 60);
    }
    const Vector3 hand = cframe_of(*w.character->find_first_child("RightHand")).pos;
    const Vector3 handle = cframe_of(*w.handle).pos;
    CHECK(hand.x > 5);  // it walked
    CHECK(geometry::length(geometry::operator-(hand, handle)) < 2.5);
}

void test_hotbar() {
    World w;
    Instance* bag = w.player->find_first_child("Backpack");
    auto axe = Instance::create("Tool", Access::Engine);
    axe->set_parent(bag);
    backpack::Hotbar bar;
    bar.update(*w.player);
    CHECK((bar.tools() == std::vector<Instance*>{w.tool.get(), axe.get()}));

    // A tool keeps its slot while held, and pressing its slot again puts it away.
    bar.press(*w.player, 0);
    CHECK(backpack::equipped_tool(*w.character) == w.tool.get());
    bar.update(*w.player);
    CHECK(bar.tools()[0] == w.tool.get());
    bar.press(*w.player, 1);
    CHECK(backpack::equipped_tool(*w.character) == axe.get());
    bar.update(*w.player);
    CHECK((bar.tools() == std::vector<Instance*>{w.tool.get(), axe.get()}));
    bar.press(*w.player, 1);
    CHECK(backpack::equipped_tool(*w.character) == nullptr);
    bar.press(*w.player, 5);  // empty slot: nothing happens

    // A tool that leaves frees its slot; a new one joins at the end.
    w.tool->set_parent(nullptr);
    auto lamp = Instance::create("Tool", Access::Engine);
    lamp->set_parent(bag);
    bar.update(*w.player);
    CHECK((bar.tools() == std::vector<Instance*>{axe.get(), lamp.get()}));
}

}  // namespace

int main() {
    test_equip_and_unequip();
    test_refusals();
    test_blocky_rig();
    test_script_events();
    test_tool_follows_hand();
    test_hotbar();
    if (failures == 0) std::printf("backpack: all tests passed\n");
    return failures;
}
