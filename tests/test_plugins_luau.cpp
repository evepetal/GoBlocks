// Tests for plugins on Luau (engine/plugins/luau): real plugin scripts in a
// temporary plugins folder, run by LuauPluginRunner through PluginHost.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "../engine/plugins/luau/luau_runner.hpp"

using namespace goblocks;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static void write_file(const fs::path& p, const std::string& text) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << text;
}

struct Log {
    std::vector<std::string> lines;
    script::OutputSink sink() {
        return [this](script::OutputKind, std::string_view s) { lines.emplace_back(s); };
    }
    bool has(std::string_view s) const {
        for (const auto& l : lines)
            if (l.find(s) != std::string::npos) return true;
        return false;
    }
    void dump() const {
        for (const auto& l : lines) std::fprintf(stderr, "  | %s\n", l.c_str());
    }
};

int main() {
    fs::path root = fs::temp_directory_path() / ("goblocks-luau-plugins-" + std::to_string(std::rand()));
    fs::path dir = root / "plugins", state = root / "state";
    fs::create_directories(dir);

    write_file(dir / "Toolbar.lua", R"(
local toolbar = plugin:CreateToolbar("Tools")
assert(plugin:CreateToolbar("Tools") == toolbar, "same toolbar for the same name")
local button = toolbar:CreateButton("align", "Line parts up", "", "Align")
assert(button.Name == "align" and button.Enabled == true and button.ClassName == "PluginToolbarButton")
assert(button:IsA("PluginToolbarButton") and button:IsA("Instance") and typeof(button) == "Instance")
button.ClickableWhenViewportHidden = true
button:SetActive(true)
local ok, err = pcall(function() toolbar:CreateButton("align", "", "") end)
assert(not ok and string.find(err, "already has a button"), err)
local ok2 = pcall(function() button.Name = "x" end)
assert(not ok2, "Name is read-only")

local action = plugin:CreatePluginAction("AlignAction", "Align parts", "Lines parts up")
assert(action.ActionId == "Toolbar.lua/AlignAction" and action.Text == "Align parts")
action.Enabled = false

-- settings round-trip and survive a reload
local runs = (plugin:GetSetting("runs") or 0) + 1
plugin:SetSetting("runs", runs)
plugin:SetSetting("prefs", { size = 4, tags = { "a", "b" }, on = true })
local prefs = plugin:GetSetting("prefs")
assert(prefs.size == 4 and prefs.tags[2] == "b" and prefs.on == true)
assert(not pcall(function() plugin:SetSetting("bad", { 1, x = 2 }) end))
assert(not pcall(function() plugin:SetSetting("bad", function() end) end))
local cyc = {} cyc.self = cyc
assert(not pcall(function() plugin:SetSetting("bad", cyc) end))
assert(plugin:GetSetting("bad") == nil)

plugin:Activate(true)
assert(plugin:IsActivated() and plugin:IsActivatedWithExclusiveMouse())
plugin:Deactivate()
assert(not plugin:IsActivated())

button.Click:Connect(function() print("clicked " .. button.Name) end)
action.Triggered:Connect(function() print("action triggered") end)
plugin.Unloading:Connect(function() print("unloading toolbar plugin") end)
plugin.Deactivation:Connect(function() print("deactivated") end)
local mouse = plugin:GetMouse()
assert(mouse == plugin:GetMouse() and mouse:IsA("Mouse") and mouse.ClassName == "PluginMouse")
mouse.Icon = "rbxasset://textures/ArrowCursor.png"
mouse.TargetFilter = workspace
assert(mouse.TargetFilter == workspace)
mouse.TargetFilter = nil
mouse.Button1Down:Connect(function()
    local target = mouse.Target
    print(string.format("down at %d,%d on %s hit y=%g surface %s ray z=%g", mouse.X, mouse.Y,
        target and target.Name or "nothing", mouse.Hit.Position.Y, mouse.TargetSurface.Name, mouse.UnitRay.Direction.Z))
end)
mouse.KeyDown:Connect(function(key) print("key " .. key) end)
assert(not pcall(function() mouse.X = 1 end))
assert(game:IsA("DataModel"))
print("toolbar plugin ran " .. runs)
)");
    write_file(dir / "Services.lua", R"(
local Selection = game:GetService("Selection")
local History = game:GetService("ChangeHistoryService")
local part = Instance.new("Part")
part.Parent = workspace
Selection:Set({ part })
assert(#Selection:Get() == 1 and Selection:Get()[1] == part)
assert(not pcall(function() Selection:Set({ 1 }) end))
Selection.SelectionChanged:Connect(function() print("selection now " .. #Selection:Get()) end)
History.OnUndo:Connect(function(name) print("undid " .. name) end)
History.OnRecordingFinished:Connect(function(name, display, id, op)
    print("finished " .. name .. " " .. tostring(op == Enum.FinishRecordingOperation.Commit))
end)
History:SetWaypoint("Insert part")
local can, name = History:GetCanUndo()
assert(can and name == "Insert part")
local id = History:TryBeginRecording("Paint")
assert(id and History:TryBeginRecording("Again") == nil and History:IsRecordingInProgress(id))
part.Color = Color3.new(1, 0, 0)
History:FinishRecording(id, Enum.FinishRecordingOperation.Commit)
assert(not History:IsRecordingInProgress())
print("services ok")
)");
    write_file(dir / "Waits.luau", R"(
task.wait(1)
print("waited in edit mode")
)");
    write_file(dir / "Broken.lua", "this is not luau");
    write_file(dir / "Throws.lua", R"(error("plugin blew up"))");

    Log log;
    LuauPluginRunner runner(log.sink());
    auto game = Instance::create("DataModel", Access::Engine);
    Instance::create("Workspace", Access::Engine)->set_parent(game.get());
    History history(game);
    Selection selection(game);
    {
        PluginHost host(dir, state);
        host.set_runner(&runner);
        host.attach_place(game, &history, &selection);
        host.load_all();

        auto* tb = host.find("Toolbar.lua");
        CHECK(tb && tb->state == PluginHost::State::Running);
        if (!tb || !tb->plugin) {
            log.dump();
            return 1;
        }
        CHECK(log.has("toolbar plugin ran 1"));
        auto& button = *tb->plugin->toolbars().at(0)->buttons().at(0);
        CHECK(button.text() == "Align" && button.active() && button.clickable_when_viewport_hidden());
        CHECK(!tb->plugin->actions().at(0)->enabled());

        CHECK(log.has("services ok"));

        // The viewport's mouse reaches the plugin once it activates.
        {
            auto part = Instance::create("Part", Access::Engine);
            part->set("Name", std::string("Floor"), Access::Engine);
            history.set_enabled(false);  // keep the undo checks below about "Paint"
            part->set_parent(game->find_first_child("Workspace"));
            history.set_enabled(true);
            MouseState ms;
            ms.x = 12;
            ms.y = 34;
            ms.hit.pos = Vector3{0, 5, 0};
            ms.target = part;
            ms.ray_direction = Vector3{0, 0, -1};
            host.mouse_event(MouseEvent::Button1Down, ms);
            CHECK(!log.has("down at"));  // not active yet
            tb->plugin->activate(true);
            CHECK(host.mouse_event(MouseEvent::Button1Down, ms));
            CHECK(log.has("down at 12,34 on Floor hit y=5 surface Top ray z=-1"));
            host.key_event(true, "q");
            CHECK(log.has("key q"));
            CHECK(host.active_mouse()->icon() == "rbxasset://textures/ArrowCursor.png");
            host.deactivate_active();
        }
        CHECK(log.has("finished Paint true"));
        CHECK(history.can_undo() == std::optional<std::string>("Paint"));
        // The services are in the place but never saved and not undoable.
        auto* sel_service = game->find_first_child("Selection");
        CHECK(sel_service && !std::get<bool>(sel_service->get("Archivable", Access::Engine)));

        // The editor's actions reach plugin handlers.
        button.press();
        CHECK(log.has("clicked align"));
        tb->plugin->actions().at(0)->set_enabled(true);
        tb->plugin->actions().at(0)->trigger();
        CHECK(log.has("action triggered"));
        selection.clear();
        CHECK(log.has("selection now 0"));
        CHECK(history.undo());
        CHECK(log.has("undid Paint"));
        tb->plugin->activate(false);
        tb->plugin->deactivate();
        CHECK(log.has("deactivated"));

        CHECK(host.find("Broken.lua")->state == PluginHost::State::Failed);
        CHECK(host.find("Throws.lua")->state == PluginHost::State::Failed);
        CHECK(log.has("plugin blew up"));

        // task.wait works in plugins once the editor steps them.
        CHECK(!log.has("waited in edit mode"));
        runner.step(0.5);
        CHECK(!log.has("waited in edit mode"));
        runner.step(1.5);
        CHECK(log.has("waited in edit mode"));

        CHECK(host.reload("Toolbar.lua"));
        CHECK(log.has("unloading toolbar plugin"));
        CHECK(log.has("toolbar plugin ran 2"));

        // Each plugin has its own VM, gone when it unloads.
        CHECK(runner.vm_for(*host.find("Toolbar.lua")->plugin));
        const Plugin* p = host.find("Toolbar.lua")->plugin.get();
        // A play-mode VM (no plugin) cannot reach the plugin-only methods.
        {
            Log play;
            script::ScriptVM vm(game, play.sink());
            // Only plugin VMs get the methods at all.
            CHECK(!vm.run_source("game:GetService('Selection'):Get()"));
        }
        host.unload_all();
        CHECK(!runner.vm_for(*p));
        host.set_runner(nullptr);
    }

    if (failures) log.dump();
    std::error_code ec;
    fs::remove_all(root, ec);
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("luau plugin tests passed");
    return 0;
}
