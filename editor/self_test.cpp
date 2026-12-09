// Headless editor check run by CTest and CI (goblocks --editor-test).
// Run with SDL_VIDEO_DRIVER=offscreen and a software Vulkan driver
// (lavapipe) so it needs no display. It drives the real Editor: the same
// init, frame loop and actions a person uses, then checks what was drawn.
#include "editor.hpp"

#include <imgui.h>
#include <imgui_internal.h>  // FindWindowByName

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "code_view.hpp"
#include "paths.hpp"
#include "style.hpp"

#include <SDL3/SDL.h>

namespace goblocks::editor {
namespace {

int count_parts(Instance* root) {
    int n = root->is_a("BasePart");
    for (const auto& c : root->children()) n += count_parts(c.get());
    return n;
}

// A script that prints "missing <Class>.<member>" for each method and
// event members.d.luau lists (it tells the script editor what classes
// have) that a running script cannot find. Data types are not covered.
std::string members_check_script(const std::filesystem::path& members_file, int& listed) {
    std::ifstream in(members_file);
    const Reflection& r = Reflection::get();
    // An object of the class to look in: the service, a new one, or for a
    // base class such as BasePart the first class made from it.
    auto concrete = [&](const std::string& cls) -> std::string {
        const api::ClassInfo* c = r.find_class(cls);
        if (c && !(c->flags & (api::Abstract | api::NoCreate))) return cls;
        for (const api::ClassInfo& k : r.classes())
            if (!(k.flags & (api::Abstract | api::NoCreate)) && r.is_a(k, cls) && !r.is_excluded(k.name)) return k.name;
        return cls;
    };
    std::string script = R"(
        local function get(className)
            if className == "DataModel" then return game end
            -- Classes a script only gets from another object.
            if className == "Player" then
                local players = game:GetService("Players")
                return players.LocalPlayer or players:GetPlayers()[1]
            end
            if className == "DataStore" or className == "GlobalDataStore" then
                return game:GetService("DataStoreService"):GetDataStore("MembersCheck")
            end
            if className == "AnimationTrack" then
                local animator = Instance.new("Animator")
                animator.Parent = workspace  -- it loads only inside the game
                return animator:LoadAnimation(Instance.new("Animation"))
            end
            local ok, service = pcall(game.GetService, game, className)
            if ok and service then return service end
            return Instance.new(className)
        end
        local function has(className, member)
            local ok, value = pcall(function() return get(className)[member] end)
            if not ok or value == nil then print("missing " .. className .. "." .. member) end
        end
    )";
    std::string line, cls;
    listed = 0;
    while (std::getline(in, line)) {
        const std::string head = "declare extern type ";
        if (line.rfind(head, 0) == 0) {
            const std::string name = line.substr(head.size(), line.find(' ', head.size()) - head.size());
            cls = r.find_class(name) ? concrete(name) : "";
            continue;
        }
        if (line == "end") cls.clear();
        const size_t at = line.find_first_not_of(' ');
        if (cls.empty() || at == std::string::npos || line.compare(at, 2, "--") == 0) continue;
        std::string member;
        if (line.compare(at, 9, "function ") == 0) member = line.substr(at + 9, line.find('(') - at - 9);
        else if (line.find(": RBXScriptSignal") != std::string::npos) member = line.substr(at, line.find(':') - at);
        if (member.empty() || member.rfind("__", 0) == 0) continue;
        script += "has(\"" + cls + "\", \"" + member + "\")\n";
        ++listed;
    }
    return script;
}

}  // namespace

int Editor::run_self_test() {
    int failures = 0;
    auto check = [&](bool ok, const std::string& what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
        failures += !ok;
    };

    test_mode_ = true;
    if (!init()) {
        const bool required = std::getenv("GOBLOCKS_REQUIRE_GPU") != nullptr;
        std::printf("%s: the editor could not start%s\n", required ? "FAIL" : "skip",
                    no_gpu_ ? " (no usable GPU)" : "");
        return no_gpu_ && !required ? 77 : 1;
    }
    for (int i = 0; i < 3; ++i) frame();  // the dock layout settles over the first frames

    // Every panel exists, is visible and has a real size.
    for (const char* name : {kExplorer, "###Properties", kToolbox, kOutput, kViewport}) {
        ImGuiWindow* w = ImGui::FindWindowByName(name);
        check(w && w->WasActive && !w->Hidden && w->Size.x > 50 && w->Size.y > 50,
              std::string("panel drawn: ") + name);
    }
    ImDrawData* draw = ImGui::GetDrawData();
    check(draw && draw->TotalVtxCount > 1000, "frame produced geometry");
    check(icons_.get("home.part") != ImTextureID{}, "ribbon icons loaded");

    // The Settings window draws, and what it edits reaches the viewport.
    show_settings_ = true;
    frame();
    frame();  // a new window is hidden for its first frame
    {
        ImGuiWindow* w = ImGui::FindWindowByName(kSettings);
        check(w && w->WasActive && !w->Hidden && w->Size.x > 300, "settings window drawn");
    }
    settings_.set("camera.speed", 100);
    settings_.set("view.grid", 0);
    frame();
    check(camera_.move_speed == 100, "a camera setting reaches the camera");
    settings_.reset_all();
    show_settings_ = false;
    frame();
    check(camera_.move_speed == 32 && settings_path_.empty(), "reset restores the default; tests never write the file");

    // The main actions, through the same calls the ribbon makes.
    Instance* ws = service("Workspace");
    const int parts = count_parts(ws);
    insert_part(1);
    frame();
    check(count_parts(ws) == parts + 1, "insert part");
    undo();
    frame();
    check(count_parts(ws) == parts, "undo insert");
    redo();
    frame();
    check(count_parts(ws) == parts + 1, "redo insert");
    check(selection_.size() <= 1, "selection pruned after undo and redo");

    // Clipboard actions: duplicate, copy and paste, group and ungroup.
    {
        const int before = count_parts(ws);
        select(ws->find_first_child("SpawnLocation"), false);
        duplicate_selection();
        check(count_parts(ws) == before + 1 && selection_.size() == 1, "duplicate");
        copy_selection();
        paste(false);
        check(count_parts(ws) == before + 2, "paste");
        select_all();
        group_selection("Folder");
        check(selection_.size() == 1 && selection_[0]->is_a("Folder"), "group as folder");
        ungroup_selection();
        check(count_parts(ws) == before + 2 && !selection_.empty() && selection_[0]->parent() == ws, "ungroup");
        undo(); undo(); undo(); undo();
        check(count_parts(ws) == before, "undo clipboard steps");
        // Right-click menu helpers and the Insert Object picker.
        select(ws->find_first_child("SpawnLocation"), false);
        select_parents();
        check(selection_.size() == 1 && selection_[0] == ws, "select parent");
        select_children();
        check(selection_.size() > 1, "select children");
        selection_.clear();
        insert_object_requested_ = true;
        frame();  // opens the picker and draws it once
        check(!insert_object_requested_, "insert object picker opened");
        ImGui::ClosePopupToLevel(0, false);
    }

    select(ws->find_first_child("SpawnLocation"), false);
    frame();  // draws the Properties rows for a real part
    delete_selection();
    check(!ws->find_first_child("SpawnLocation"), "delete");
    undo();
    check(ws->find_first_child("SpawnLocation") != nullptr, "undo delete");

    Instance* current = ws->find_first_child("Camera");
    check(current && is_current_camera(current), "starter place has a current camera");
    select(current, false);
    delete_selection();
    check(current->parent() == ws, "current camera is not deletable");
    Instance* extra = insert("Camera", ws);
    delete_selection();  // insert() selected it
    check(extra && extra->parent() == nullptr, "other cameras can be deleted");
    undo();
    check(extra && extra->parent() == ws, "undo camera delete");

    // Explorer drag and drop: what a drop would move.
    {
        Instance* model = add_instance("Model", ws, false);
        Instance* inner = add_instance("Part", model, false);
        Instance* other = add_instance("Part", ws, false);
        // Dragging an unselected row moves just that row.
        selection_.clear();
        check(drag_movers(other, model) == std::vector<Instance*>{other}, "drag moves the dragged row");
        // A model cannot go inside itself or its own child; nothing moves for a row already there.
        check(drag_movers(model, inner).empty(), "drag refuses to nest an object inside itself");
        check(drag_movers(inner, model).empty(), "drag skips a row already under the target");
        check(drag_movers(service("Lighting"), ws).empty(), "services cannot be dragged");
        // Dragging a selected row moves the whole selection, but a child
        // travels with its selected parent instead of moving on its own.
        selection_ = {model, inner, other};
        Instance* target = service("ReplicatedStorage");
        check(drag_movers(other, target) == std::vector<Instance*>{model, other}, "drag moves the selection once");
        selection_.clear();
        model->set_parent(nullptr);
        other->set_parent(nullptr);
        checkpoint("Test cleanup");  // the scratch objects were never a step of their own
        frame();
    }

    // Properties with several objects selected: the panel draws the shared
    // rows (a Part and a Model share Name, Archivable, ...), titled with the count.
    {
        Instance* model = add_instance("Model", ws, false);
        Instance* part = add_instance("Part", ws, false);
        selection_ = {part, model};
        frame();
        ImGuiWindow* w = ImGui::FindWindowByName("###Properties");
        check(w && w->WasActive && !w->Hidden, "properties draws for a mixed selection");
        selection_.clear();
        model->set_parent(nullptr);
        part->set_parent(nullptr);
        checkpoint("Test cleanup");
        frame();
    }

    // The command bar runs Luau on the open place, as one undo step, and
    // print output reaches the Output panel.
    {
        run_command("local p = Instance.new('Part') p.Name = 'CommandPart' p.Parent = workspace print('command ran')");
        check(ws->find_first_child("CommandPart") != nullptr, "command bar edits the place");
        bool printed = false;
        for (const LogLine& l : log_) printed |= l.text == "command ran";
        check(printed, "command bar print reaches the Output");
        undo();
        check(ws->find_first_child("CommandPart") == nullptr, "a command is one undo step");
        run_command("error('boom')");
        bool errored = false;
        for (const LogLine& l : log_) errored |= l.level == LogLine::Error && l.text.find("boom") != std::string::npos;
        check(errored, "command errors are logged");
        // The test's last check fails on any error line, so drop the one made on purpose.
        std::erase_if(log_, [](const LogLine& l) { return l.level == LogLine::Error && l.text.find("boom") != std::string::npos; });
    }

    // Solid modelling: two overlapping parts become one union, which
    // separates back into two parts; each is one undo step.
    {
        const int before = count_parts(ws);
        insert_part(1);
        Instance* a = selection_.front();
        insert_part(1);
        Instance* b = selection_.front();
        CFrame at;
        at.pos = Vector3{1, 4, 0};
        b->set("CFrame", at);
        checkpoint("Move");
        selection_ = {a, b};
        combine_selection(false);
        frame();
        check(selection_.size() == 1 && selection_[0]->is_a("UnionOperation") && selection_[0]->parent() == ws,
              "union two parts");
        check(count_parts(ws) == before + 1, "union replaces its parts");
        separate_selection();
        frame();
        check(selection_.size() == 2 && count_parts(ws) == before + 2, "separate the union");
        undo();
        check(count_parts(ws) == before + 1, "undo separate");
        undo();
        check(count_parts(ws) == before + 2 && a->parent() == ws && b->parent() == ws, "undo union");
        // A part inside another selected part goes with its ancestor; undo
        // must bring both back, still nested.
        b->set_parent(a);
        checkpoint("Move");
        selection_ = {a, b};
        negate_selection();
        check(selection_.size() == 1, "negate skips a part inside another selected part");
        undo();
        check(a->parent() == ws && b->parent() == a, "undo negate keeps the nested part");
        insert_part(1);
        Instance* c = selection_.front();
        selection_ = {a, b, c};
        combine_selection(false);
        undo();
        check(a->parent() == ws && b->parent() == a && c->parent() == ws, "undo union keeps the nested part");
        b->set_parent(ws);
        checkpoint("Move");
        selection_ = {a};
        negate_selection();
        check(selection_.size() == 1 && selection_[0]->is_a("NegateOperation"), "negate a part");
        undo();
        check(a->parent() == ws, "undo negate");
    }
    // The Selection service plugins see follows the editor, and the editor
    // follows a plugin's Selection:Set().
    {
        Instance* spawn = ws->find_first_child("SpawnLocation");
        Instance* base = ws->find_first_child("Baseplate");
        selection_ = {spawn};
        frame();
        check(selection_service_ && selection_service_->contains(*spawn) && selection_service_->size() == 1,
              "plugins see the editor's selection");
        std::shared_ptr<Instance> pick[] = {base->shared_from_this()};
        selection_service_->set(pick);
        frame();
        check(selection_.size() == 1 && selection_[0] == base, "the editor follows a plugin's selection");
        selection_.clear();
        frame();
        check(selection_service_->empty(), "clearing the selection reaches plugins");
    }
    // A real Luau plugin: it loads through the runner, prints to Output and
    // gets a toolbar button that the Plugins tab draws.
    {
        const std::filesystem::path file = plugins_->plugins_dir() / "self_test_plugin.lua";
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file) << "print('self-test plugin loaded')\n"
                               "local tb = plugin:CreateToolbar('Self Test')\n"
                               "local hello = tb:CreateButton('Hello', 'Says hello', '')\n"
                               "hello.Click:Connect(function()\n"
                               "    for i = 1, 64 do tb:CreateButton('More ' .. i, '', '') end\n"
                               "    plugin:CreateToolbar('Made by a click')\n"
                               "end)\n";
        plugins_->rescan();
        frame();
        bool printed = false;
        for (const LogLine& l : log_) printed |= l.text.find("self-test plugin loaded") != std::string::npos;
        check(printed, "a Luau plugin prints to Output");
        bool has_button = false;
        for (const auto& e : plugins_->plugins())
            if (e->plugin)
                for (const auto& tb : e->plugin->toolbars()) has_button |= !tb->buttons().empty();
        check(has_button, "a Luau plugin adds a toolbar button");
        // A Click handler that creates buttons and toolbars must not break
        // the loop that drew the button it came from.
        const PluginToolbarButton* hello = nullptr;
        for (const auto& e : plugins_->plugins())
            if (e->plugin)
                for (const auto& tb : e->plugin->toolbars())
                    for (const auto& b : tb->buttons())
                        if (b->text() == "Hello") hello = b.get();
        ribbon_tab_ = 5;
        test_click_ = hello;
        frame();
        frame();  // draws the new buttons
        size_t buttons = 0, toolbars = 0;
        for (const auto& e : plugins_->plugins())
            if (e->plugin)
                for (const auto& tb : e->plugin->toolbars()) {
                    ++toolbars;
                    buttons += tb->buttons().size();
                }
        check(hello && buttons == 65 && toolbars == 2, "a plugin button's Click can add buttons and toolbars");

        // Play: plugins keep the edit place and see an empty selection.
        Instance* edit_part = nullptr;
        for (const auto& c : ws->children())
            if (c->is_a("BasePart")) edit_part = c.get();
        selection_ = {edit_part};
        frame();
        start_play();
        frame();
        check(playing() && selection_service_->empty(), "plugins see no selection while playing");
        for (const auto& c : game_->children())
            if (c->is_a("Workspace"))
                for (const auto& p : c->children())
                    if (p->is_a("BasePart")) selection_ = {p.get()};
        frame();
        check(selection_service_->empty(), "play-copy instances never reach plugins");
        stop_play();
        frame();
        check(!playing() && selection_.empty() && selection_service_->empty(), "selection syncs again after Stop");

        // A plugin tool: its button activates it with the mouse to itself,
        // which replaces the editor's tool; a click in the view reaches the
        // plugin with the part under the pointer and selects nothing.
        const std::filesystem::path tool_file = plugins_->plugins_dir() / "self_test_tool.lua";
        std::ofstream(tool_file) << "local mouse = plugin:GetMouse()\n"
                                    "local tb = plugin:CreateToolbar('Mouse')\n"
                                    "local b = tb:CreateButton('Tool', '', '')\n"
                                    "b.Click:Connect(function() plugin:Activate(true) end)\n"
                                    "mouse.Button1Down:Connect(function()\n"
                                    "    print('plugin down ' .. (mouse.Target and mouse.Target.Name or 'nothing'))\n"
                                    "end)\n"
                                    "mouse.Button1Up:Connect(function() print('plugin up') end)\n";
        plugins_->rescan();
        ImGuiWindow* view = ImGui::FindWindowByName(kViewport);
        const ImVec2 centre((view->InnerRect.Min.x + view->InnerRect.Max.x) / 2,
                            (view->InnerRect.Min.y + view->InnerRect.Max.y) / 2);
        const render::Ray ahead = camera_.ray(0, 0, view->InnerRect.GetWidth() / view->InnerRect.GetHeight());
        insert_part(1);
        Instance* target = selection_.front();
        target->set("Name", std::string("PluginTarget"));
        target->set("Size", Vector3{4, 4, 4});
        CFrame where;
        const render::Vec3 p = ahead.origin + ahead.direction * 20;
        where.pos = {p.x, p.y, p.z};
        target->set("CFrame", where);
        selection_.clear();
        frame();
        pick_tool(Tool::Move);
        for (const auto& e : plugins_->plugins())
            if (e->plugin && e->id == "self_test_tool.lua")
                for (const auto& tb : e->plugin->toolbars()) test_click_ = tb->buttons().front().get();
        frame();
        check(plugins_->active_plugin() && !tool_on(Tool::Move), "a plugin tool replaces the editor's tool");
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(centre.x, centre.y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        auto logged = [&](const char* text) {
            for (const LogLine& l : log_)
                if (l.text.find(text) != std::string::npos) return true;
            return false;
        };
        check(logged("plugin down PluginTarget"), "a plugin's mouse sees the part under the pointer");
        check(logged("plugin up"), "a plugin's mouse gets the button release");
        check(selection_.empty(), "a click taken by a plugin selects nothing");
        start_play();
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        check(logged("plugin down nothing"), "a plugin's mouse has no Target during Play");
        stop_play();
        frame();
        pick_tool(Tool::Select);
        check(!plugins_->active_plugin() && tool_on(Tool::Select), "picking Select deactivates the plugin");
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        std::filesystem::remove(tool_file);
        plugins_->rescan();
        std::filesystem::remove(file);
        plugins_->rescan();  // forget it now, not at some later rescan
    }
    ribbon_tab_ = 5;  // Plugins tab, with the Manage Plugins window open
    show_plugins_ = true;
    frame();
    frame();  // WasActive reports the previous frame
    ImGuiWindow* manager = ImGui::FindWindowByName("Manage Plugins");
    check(manager && manager->WasActive, "Manage Plugins window drawn");
    show_plugins_ = false;
    ribbon_tab_ = 0;

    // Script tabs: open a script, type into it, and the text reaches Source
    // as one undo step; undo shows the old text in the tab again.
    {
        Instance* script = insert("Script", service("ServerScriptService"), false);
        script->set("Name", std::string("Typed"));
        checkpoint("Insert script");
        const std::string old_source = std::get<std::string>(script->get("Source", Access::Engine));
        open_script(script);
        frame();
        frame();
        ImGuiWindow* tab = nullptr;
        for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
            if (std::string(w->Name).rfind("Typed###script", 0) == 0) tab = w;
        check(tab && tab->WasActive && tab->Size.x > 50, "script tab drawn");
        check(script_tabs_.size() == 1 && script_typing(), "script tab has the keyboard");
        CodeView& view = script_tabs_[0]->view;
        view.buffer.select_all();
        view.buffer.insert("local unused = 1\nif x then");  // missing end: an error; unused local: a warning
        // Normally the key handler reports the change; set it as it would.
        script->set("Source", view.buffer.text(), Access::Engine);
        script_tabs_[0]->source = view.buffer.text();
        frame();
        check(view.types && view.typed_version != view.buffer.version(), "type checking waits for a pause in typing");
        view.changed_at = -1;  // as if the pause has passed
        frame();
        bool error = false, warning = false;
        for (auto& d : view.diagnostics) (d.error ? error : warning) = true;
        check(error && warning, "script tab shows an error and a warning");
        view.focused = false;  // click away: the typing becomes one undo step
        frame();
        undo();
        frame();
        check(std::get<std::string>(script->get("Source", Access::Engine)) == old_source &&
                  view.buffer.text() == old_source,
              "undo puts the old source back in the tab");
        select(script, false);
        delete_selection();
        frame();
        check(script_tabs_.empty(), "deleting a script closes its tab");
    }

    // Play mode: an unanchored part falls in a copy of the place; Stop
    // brings back the edit place untouched, and undo still works.
    {
        std::shared_ptr<Instance> edit_place = game_;
        // A script that runs only while playing.
        auto script = Instance::create("Script");
        script->set("Source", std::string("local p = Instance.new('Part') p.Name = 'FromScript' p.Parent = workspace "
                                          "print('script ran in play')"));
        script->set_parent(service("ServerScriptService"));
        // A remote round trip: the client fires, the server answers.
        auto ping = Instance::create("RemoteEvent");
        ping->set("Name", std::string("Ping"));
        ping->set_parent(service("ReplicatedStorage"));
        auto answer = Instance::create("Script");
        answer->set("Source", std::string("game.ReplicatedStorage.Ping.OnServerEvent:Connect(function(p, x) "
                                          "game.ReplicatedStorage.Ping:FireClient(p, x + 1) end)"));
        answer->set_parent(service("ServerScriptService"));
        auto ask = Instance::create("LocalScript");
        ask->set("Source", std::string("local r = game.ReplicatedStorage:WaitForChild('Ping') "
                                       "r.OnClientEvent:Connect(function(v) print('remote round trip ' .. v) end) "
                                       "r:FireServer(1)"));
        ask->set_parent(service("ReplicatedFirst"));
        // And a RemoteFunction: the client asks, the server returns a value.
        auto double_it = Instance::create("RemoteFunction");
        double_it->set("Name", std::string("Double"));
        double_it->set_parent(service("ReplicatedStorage"));
        auto doubler = Instance::create("Script");
        doubler->set("Source", std::string("game.ReplicatedStorage.Double.OnServerInvoke = function(p, x) return x * 2 end"));
        doubler->set_parent(service("ServerScriptService"));
        auto asker = Instance::create("LocalScript");
        asker->set("Source", std::string("print('remote function ' .. game.ReplicatedStorage:WaitForChild('Double'):InvokeServer(21))"));
        asker->set_parent(service("ReplicatedFirst"));
        checkpoint("Add script");
        insert_part(1);
        Instance* falling = selection_.front();
        falling->set("Name", std::string("FallingPart"));
        CFrame high;
        high.pos = Vector3{0, 100, 0};
        falling->set("CFrame", high);
        checkpoint("Place falling part");
        const int edit_parts = count_parts(ws);

        start_play();
        check(playing() && game_ != edit_place && game_ == replicator_->client(), "play shows the client world");
        Instance* copy = service("Workspace")->find_first_child("FallingPart");
        check(copy && copy != falling, "the copy has its own parts");
        check(service("Workspace")->find_first_child("FromScript") != nullptr, "scripts run when play starts");
        check(ws->find_first_child("FromScript") == nullptr, "scripts change only the copy");
        for (int i = 0; i < 30; ++i) step_play(1.0 / 60);
        {
            bool round_trip = false;
            for (const LogLine& l : log_) round_trip |= l.text == "remote round trip 2";
            check(round_trip, "a RemoteEvent goes from client to server and back");
            bool invoked = false;
            for (const LogLine& l : log_) invoked |= l.text == "remote function 42";
            check(invoked, "a RemoteFunction call returns the server's answer");
        }
        {
            // What the script editor suggests is really there: each member
            // members.d.luau lists exists on the server or the client.
            int listed = 0;
            const std::string script = members_check_script(data_dir() / "luau" / "members.d.luau", listed);
            auto missing_on = [&](script::ScriptRunner& side) {
                std::vector<std::string> out;
                const size_t from = log_.size();
                side.vm().run_source(script, "MembersCheck");
                for (size_t i = from; i < log_.size(); ++i)
                    if (log_[i].text.rfind("missing ", 0) == 0) out.push_back(log_[i].text);
                log_.resize(from);  // keep the output panel clean
                return out;
            };
            const std::vector<std::string> server = missing_on(*server_scripts_);
            const std::vector<std::string> client = missing_on(*client_scripts_);
            int both = 0;
            for (const std::string& m : server)
                if (std::find(client.begin(), client.end(), m) != client.end()) {
                    std::fprintf(stderr, "members.d.luau: %s\n", m.c_str());
                    ++both;
                }
            check(listed > 100 && both == 0, "every method and event the script editor suggests exists");
        }
        {
            // Player input reaches the client's scripts (engine/input).
            client_input_->key(119, true);  // Enum.KeyCode.W
            const bool down = client_scripts_->vm().run_source(
                "assert(game:GetService('UserInputService'):IsKeyDown(Enum.KeyCode.W))");
            client_input_->release_all();
            check(down, "a key pressed while playing reaches UserInputService");
        }
        {
            // A tool in the Backpack shows on the hotbar; its slot equips it
            // on the server and replication shows it held on the client.
            Instance* player = replicator_->server_twin(*client_player_.lock());
            Instance* bag = player ? player->find_first_child("Backpack") : nullptr;
            auto tool = Instance::create("Tool", Access::Engine);
            if (bag) tool->set_parent(bag);
            frame();  // draws the bar
            check(hotbar_.tools().size() == 1 && hotbar_.tools()[0] == tool.get(), "a Backpack tool fills a hotbar slot");
            if (player) hotbar_.press(*player, 0);
            step_play(1.0 / 60);
            Instance* twin = replicator_->client_twin(*tool);
            check(twin && twin->parent() && twin->parent()->find_first_child("Humanoid"),
                  "a hotbar slot equips the tool, seen on the client");
        }
        show_awake_parts_ = true;  // this frame also draws the Awake Parts outlines
        frame();
        show_awake_parts_ = false;
        check(copy && std::get<CFrame>(copy->get("CFrame")).pos.y < 90, "an unanchored part falls while playing");
        {
            std::vector<Instance*> awake = physics_->awake_parts();
            // Physics runs on the server world; the client shows its twin.
            Instance* server_copy = replicator_->server_twin(*copy);
            check(server_copy && server_copy != copy && std::find(awake.begin(), awake.end(), server_copy) != awake.end(),
                  "a falling part counts as awake on the server");
        }
        check(std::get<CFrame>(falling->get("CFrame")).pos.y == 100, "the edit place does not move while playing");
        pause_play();
        const float paused_at = copy ? std::get<CFrame>(copy->get("CFrame")).pos.y : 0;
        for (int i = 0; i < 10; ++i) step_play(1.0 / 60);
        check(copy && std::get<CFrame>(copy->get("CFrame")).pos.y == paused_at, "pause freezes physics");
        show_play_side(true);
        check(game_ == server_game_ && service("ServerScriptService") != nullptr, "the server world can be shown");
        show_play_side(false);
        check(game_ == replicator_->client() && service("ServerScriptService") == nullptr,
              "the client world has no server-only containers");
        insert_part(1);  // an edit during play: goes to the copy, and is announced once
        check(count_parts(ws) == edit_parts, "edits while playing do not reach the edit place");

        stop_play();
        frame();
        check(!playing() && game_ == edit_place && service("Workspace") == ws, "stop returns to the edit place");
        check(falling->parent() == ws && std::get<CFrame>(falling->get("CFrame")).pos.y == 100,
              "the edited part is back where it was");
        check(count_parts(ws) == edit_parts, "no part from play is left behind");
        undo();  // the move and rename
        undo();  // the insert
        check(falling->parent() == nullptr && count_parts(ws) == edit_parts - 1, "undo still works after stop");
        undo();  // the script
        check(script->parent() == nullptr, "the script is gone after undo");
        bool noted = false;
        for (const LogLine& l : log_) noted |= l.text.find("Stop discards them") != std::string::npos;
        check(noted, "Output says once that play edits are discarded");
        bool printed = false;
        for (const LogLine& l : log_) printed |= l.text == "script ran in play";
        check(printed, "script output reaches the Output panel");
    }

    insert_gui("TextLabel");
    frame();
    check(service("StarterGui")->find_first_child("ScreenGui") != nullptr, "insert GUI");

    // Save, start a new place, open the saved one: the part inserted above
    // and the GUI come back.
    namespace fs = std::filesystem;
    const fs::path dir = test_scratch_dir() / "files";
    fs::create_directories(dir);
    check(save_place(dir / "place.gbp"), "save as binary .gbp");
    check(fs::exists(dir / "place.gbp") && place_path_ == dir / "place.gbp", "saved as place.gbp");
    check(save_place(dir / "place.gbpx"), "save as XML .gbpx");
    check(!dirty_, "saving clears the changed flag");
    const int saved_parts = count_parts(service("Workspace"));
    insert_part(1);
    check(dirty_, "an edit sets the changed flag");
    leave_place(Leave::NewPlace);
    frame();  // the prompt opens instead of throwing the edit away
    check(leaving_ == Leave::NewPlace && service("Workspace") && count_parts(service("Workspace")) == saved_parts + 1,
          "New Place waits for the unsaved-changes prompt");
    leaving_ = Leave::None;  // as Cancel does
    frame();
    check(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel), "the prompt closes when cancelled");
    // Save from the prompt on a never-saved place, then cancel the dialog:
    // the editor stays, and a later save does not quit.
    leaving_ = Leave::Quit;
    leave_after_save_ = true;
    handle_dialog_answer(true, "");
    check(leaving_ == Leave::None && !leave_after_save_ && running_, "cancelling Save forgets the pending quit");
    // Avatar Settings: a Model with a Humanoid, a HumanoidRootPart and a
    // joint becomes the custom rig, and the window draws.
    {
        Instance* sp = service("StarterPlayer");
        check(sp && !starter_character(), "a new place has no custom rig");
        check(std::get<EnumValue>(sp->get("CharacterRig", Access::Engine)).value == 1, "the default character is Jointed");
        selection_.clear();
        check(!use_selection_as_character(), "a custom rig needs a selected Model");
        Instance* rig = add_instance("Model", service("Workspace"), true);
        rig->set("Name", std::string("MyRig"));
        add_instance("Humanoid", rig, false);
        Instance* root = add_instance("Part", rig, false);
        root->set("Name", std::string("HumanoidRootPart"));
        add_instance("Motor6D", rig, false);
        select(rig, false);
        check(use_selection_as_character(), "the selected Model becomes the custom rig");
        check(starter_character() && starter_character()->name() == "StarterCharacter" &&
                  starter_character()->children().size() == 3,
              "StarterCharacter is a copy with its parts");
        check(std::get<EnumValue>(sp->get("CharacterRig", Access::Engine)).value == 2, "choosing a custom rig selects Custom");
        show_avatar_ = true;
        frame();
        check(ImGui::FindWindowByName("Avatar Settings") != nullptr, "the Avatar Settings window draws");
        show_avatar_ = false;
        selection_.clear();
    }

    // A new part lands on what the middle of the view looks at.
    {
        frame();
        const render::Ray ahead = camera_.ray(0, 0, float(view_width_) / float(view_height_));
        render::Vec3 n;
        float dist = 0;
        const bool looking_at_something = render::pick_part(scene_.parts(), ahead, &dist, &n) != nullptr;
        insert_part(1);
        const Vector3 pos = std::get<CFrame>(selection_.front()->get("CFrame")).pos;
        check(looking_at_something, "the starter view looks at the baseplate");
        check(std::fabs(pos.y - 4) > 1e-3f || std::fabs(pos.x) > 1e-3f || std::fabs(pos.z) > 1e-3f,
              "a new part is placed on the surface in view, not at the origin");
    }
    // Import: an OBJ file becomes a MeshPart sized to the mesh, drawn with
    // its own mesh, as one undo step.
    {
        const fs::path obj = dir / "wedge.obj";
        std::FILE* f = std::fopen(obj.string().c_str(), "w");
        if (f) {
            std::fputs("v 0 0 0\nv 2 0 0\nv 0 3 0\nv 0 0 4\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n", f);
            std::fclose(f);
        }
        const int before = count_parts(service("Workspace"));
        check(import_mesh(obj), "import an OBJ file");
        Instance* mp = selection_.empty() ? nullptr : selection_.front();
        check(mp && mp->is_a("MeshPart") && mp->name() == "wedge", "the import is a selected MeshPart named after the file");
        const Vector3 size = mp ? std::get<Vector3>(mp->get("Size")) : Vector3{};
        check(size.x == 2 && size.y == 3 && size.z == 4, "the MeshPart is the mesh's size");
        frame();
        bool drawn_as_mesh = false;
        for (const auto& d : scene_.parts().opaque) drawn_as_mesh |= d.source == mp && d.mesh != nullptr;
        check(drawn_as_mesh, "the MeshPart is drawn with its mesh");
        undo();
        check(count_parts(service("Workspace")) == before, "undo removes the import");
    }
    // My Models: save the selection, list it, insert it back, delete it.
    models_dir_override_ = dir / "models";
    insert_part(1);
    const int before_model = count_parts(service("Workspace"));
    check(!save_selection_as_model(""), "a model needs a name");
    check(save_selection_as_model("Test/Brick"), "save selection to My Models");
    refresh_models();
    check(model_files_.size() == 1 && model_files_[0].filename() == "Test_Brick.gbm", "My Models lists the saved file");
    check(open_path(model_files_[0]) && count_parts(service("Workspace")) == before_model + 1, "a saved model inserts");
    selection_.clear();
    check(!save_selection_as_model("Nothing"), "saving needs a selection");
    check(save_place(dir / "wrong.gbmx") && place_path_ == dir / "wrong.gbp", "a place never saves as a model");
    undo();  // back to the state saved as place.gbp
    build_place();
    check(place_path_.empty(), "new place has no file");
    check(open_path(dir / "place.gbp"), "open saved place");
    frame();
    ws = service("Workspace");
    check(ws && count_parts(ws) == saved_parts, "parts come back after reopening");
    check(service("StarterGui")->find_first_child("ScreenGui") != nullptr, "GUI comes back after reopening");
    check(ws && is_current_camera(ws->find_first_child("Camera")), "reopened place has a current camera");
    check(history_ && !history_->can_undo(), "opening a place is not undoable");
    check(!open_path(dir / "missing.gbpx"), "opening a missing file fails cleanly");
    fs::remove_all(test_scratch_dir());  // files and the plugin folder of this run

#ifdef GOBLOCKS_SOURCE_DIR
    // Importing a Roblox XML place: it opens, and saving asks for a new name.
    const fs::path sample = fs::path(GOBLOCKS_SOURCE_DIR) / "tests/data/roblox/sample.rbxlx";
    if (fs::exists(sample)) {
        check(open_path(sample), "import Roblox XML place");
        check(place_path_.empty(), "imported place does not save over the Roblox file");
        frame();
    }
#endif

    for (const LogLine& l : log_)
        if (l.level == LogLine::Error && l.text.find("missing.gbpx") == std::string::npos)  // that one is expected
            check(false, "no errors in Output: " + l.text);

    shutdown();
    std::printf("%s: %d failure%s\n", failures ? "FAILED" : "passed", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}

}  // namespace goblocks::editor
