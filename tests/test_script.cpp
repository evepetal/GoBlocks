// Tests for the scripting module. Two parts:
//   1. C++ checks of the VM itself: sandbox, limits, the global list, and a
//      read/write round trip of every scriptable property of every class.
//   2. Every tests/luau/*.luau file, each run in a fresh VM with a small
//      place (game > Workspace, ReplicatedStorage). A file passes when its
//      last printed line is "done" and every error it reports is expected:
//      a line "-- expect-error: <text>" allows one error containing <text>. The runner
//      steps the scheduler for 10 simulated seconds so task.wait works.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include <lua.h>
#include <lualib.h>

#include "../engine/profile/profiler.hpp"
#include "../engine/codec/json.hpp"
#include "../engine/datastore/local_store.hpp"
#include "../engine/script/local_player.hpp"
#include "../engine/script/pack.hpp"
#include "../engine/script/remotes.hpp"
#include "../engine/script/script_runner.hpp"
#include "../engine/script/script_vm.hpp"
#include "../engine/script/signals.hpp"
#include "../engine/script/touch_events.hpp"
#include "../engine/core/collision_groups.hpp"

using namespace goblocks;
using namespace goblocks::script;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

struct Log {
    std::vector<std::pair<OutputKind, std::string>> lines;
    OutputSink sink() {
        return [this](OutputKind k, std::string_view s) { lines.emplace_back(k, std::string(s)); };
    }
    std::string last_print() const {
        for (auto it = lines.rbegin(); it != lines.rend(); ++it)
            if (it->first == OutputKind::Print) return it->second;
        return "";
    }
    bool contains(OutputKind kind, std::string_view text) const {
        for (auto& [k, s] : lines)
            if (k == kind && s.find(text) != std::string::npos) return true;
        return false;
    }
    void dump() const {
        for (auto& [k, s] : lines) std::fprintf(stderr, "    [%d] %s\n", int(k), s.c_str());
    }
};

static std::shared_ptr<Instance> make_place() {
    auto game = Instance::create("DataModel", Access::Engine);
    Instance::create("Workspace", Access::Engine)->set_parent(game.get());
    Instance::create("ReplicatedStorage", Access::Engine)->set_parent(game.get());
    return game;
}

// ---- 1. C++ checks

static void test_sandbox() {
    Log log;
    ScriptVM vm(make_place(), log.sink());
    // Libraries are read-only, and one script's globals are not another's.
    CHECK(!vm.run_source("math.pi = 3"));
    CHECK(log.contains(OutputKind::Error, "readonly"));
    CHECK(vm.run_source("leaked = 1"));
    CHECK(vm.run_source("assert(leaked == nil, 'globals leaked between scripts')"));
    // _G and shared are the deliberate exceptions.
    CHECK(vm.run_source("_G.x = 1 shared.y = 2"));
    CHECK(vm.run_source("assert(_G.x == 1 and shared.y == 2)"));
    // No way to load code from text or files.
    CHECK(vm.run_source("assert(loadstring == nil and load == nil and dofile == nil and io == nil)"));
    CHECK(vm.run_source("assert(os.execute == nil and os.remove == nil)"));
}

static void test_timeout() {
    Log log;
    VMLimits limits;
    limits.timeout_seconds = 0.2;
    ScriptVM vm(make_place(), log.sink(), limits);
    CHECK(!vm.run_source("while true do end"));
    CHECK(log.contains(OutputKind::Error, "Script timeout"));
    // Catching the timeout does not buy unlimited time: once the grace
    // period is over the error unwinds through every pcall.
    log.lines.clear();
    CHECK(!vm.run_source("pcall(function() while true do end end) while true do end"));
    CHECK(log.contains(OutputKind::Error, "Script timeout"));
    log.lines.clear();
    CHECK(!vm.run_source("while true do pcall(function() while true do end end) end"));
    CHECK(log.contains(OutputKind::Error, "Script timeout"));
    // The VM is still usable afterwards.
    CHECK(vm.run_source("print('alive')"));
    CHECK(log.last_print() == "alive");
}

static void test_memory_limit() {
    Log log;
    VMLimits limits;
    limits.memory_bytes = 16u << 20;
    ScriptVM vm(make_place(), log.sink(), limits);
    CHECK(!vm.run_source("local t = {} for i = 1, 1e8 do t[i] = string.rep('x', 64) .. i end"));
    CHECK(log.contains(OutputKind::Error, "memory"));
    CHECK(vm.memory_used() <= limits.memory_bytes);
}

static void test_globals_listed() {
    // Every global the database says the engine provides must exist, apart
    // from these, which need systems that are not built yet.
    const std::vector<std::string> not_yet = {
        "script",        // per-script: set in each script's own globals
        "plugin",        // only inside plugins (M5)
        "settings",      // editor settings object (later)
        "UserSettings",  // user settings object (later)
    };
    const std::vector<std::string> datatypes_not_yet = {
        "Content", "DateTime", "DockWidgetPluginGuiInfo", "FloatCurveKey", "Font", "OverlapParams",
        "Path2DControlPoint", "PathWaypoint", "RaycastParams", "Region3int16", "RotationCurveKey",
        "SharedTable", "TweenInfo", "ValueCurveKey"};
    Log log;
    ScriptVM vm(make_place(), log.sink());
    lua_State* L = vm.state();
    for (const auto& g : Reflection::get().globals()) {
        std::string name = g.name;
        bool skip = false;
        for (auto& n : not_yet) skip |= n == name && g.kind != api::GlobalKind::DataType;
        for (auto& n : datatypes_not_yet) skip |= n == name;
        if (skip) continue;
        lua_getglobal(L, g.name);
        bool present = !lua_isnil(L, -1);
        lua_pop(L, 1);
        if (!present) std::fprintf(stderr, "    missing global: %s\n", g.name);
        CHECK(present);
    }
    for (const auto& m : Reflection::get().library_members()) {
        lua_getglobal(L, m.library);
        lua_getfield(L, -1, m.member);
        bool present = !lua_isnil(L, -1);
        lua_pop(L, 2);
        if (!present) std::fprintf(stderr, "    missing library member: %s.%s\n", m.library, m.member);
        CHECK(present);
    }
}

static void test_every_property() {
    // For every class scripts can create, read every property scripts can
    // see and write the value straight back. This exercises the value
    // conversion of every property type in the database.
    Log log;
    ScriptVM vm(make_place(), log.sink());
    std::string code = "local skipped = 0\n";
    for (const auto& c : Reflection::get().classes()) {
        if (c.flags & (api::Abstract | api::NoCreate)) continue;
        code += "do local i = Instance.new('" + std::string(c.name) + "')\n";
        for (const api::PropInfo* p : Reflection::get().properties(c)) {
            if (p->flags & api::NoScript) continue;
            std::string n = p->name;
            code += "  local v = i." + n + "\n";
            if (!(p->flags & api::ReadOnly) && n != "Parent" && n != "ClassName")
                code += "  if v ~= nil or '" + n + "' == 'CustomPhysicalProperties' then i." + n + " = v end\n";
        }
        code += "end\n";
    }
    code += "print('done')";
    bool ok = vm.run_source(code, "EveryProperty");
    if (!ok) log.dump();
    CHECK(ok);
    CHECK(log.last_print() == "done");
}

static void test_scheduler_order() {
    Log log;
    ScriptVM vm(make_place(), log.sink());
    CHECK(vm.run_source(R"(
        task.defer(function() print('deferred') end)
        task.spawn(function() print('spawned') end)
        task.delay(1, function() print('delayed') end)
        print('main')
    )"));
    // spawn runs at once, defer after the main code yields or ends.
    CHECK(log.lines.size() == 3);
    CHECK(log.lines[0].second == "spawned" && log.lines[1].second == "main" && log.lines[2].second == "deferred");
    vm.step(0.5);
    CHECK(log.lines.size() == 3);
    vm.step(1.0);
    CHECK(log.last_print() == "delayed");
    CHECK(vm.scheduler().pending() == 0);
}

static void test_gc_during_nested_resume() {
    // A thread run by the scheduler resumes a coroutine that allocates enough
    // for full GC cycles. The outer thread must stay alive throughout.
    Log log;
    ScriptVM vm(make_place(), log.sink());
    // The allocation loop is slow on CI runners and under sanitizers; this
    // test is about GC safety, not the time limit, so turn the limit off.
    vm.set_timeout(0);
    const char* body = R"(
        local co = coroutine.wrap(function()
            for r = 1, 30 do local t = {} for i = 1, 200000 do t[i] = {i} end end
        end)
        co()
        print('alive')
    )";
    CHECK(vm.run_source(std::string("task.defer(function() ") + body + " end)"));
    CHECK(vm.run_source(std::string("task.wait() ") + body));
    vm.step(1);
    int alive = 0;
    for (auto& [k, s] : log.lines) alive += s == "alive";
    CHECK(alive == 2);
}

static void test_vm_gone_before_instances() {
    // Instances outlive the VM (play stops, the place stays open). Firing a
    // signal a script connected to must then do nothing, not crash.
    auto game = make_place();
    {
        Log log;
        ScriptVM vm(game, log.sink());
        CHECK(vm.run_source("workspace.ChildAdded:Connect(function() print('fired') end)"));
    }
    Instance::create("Folder")->set_parent(game->find_first_child("Workspace"));
}

static void test_extension_hooks() {
    // How other modules (the plugin host) add events, methods and context.
    struct Button { Signal<> click; Signal<const std::string&, int> said; };
    auto button = std::make_shared<Button>();
    Log log;
    int context = 7;
    ScriptVM vm(make_place(), log.sink());
    vm.set_context(&context);
    lua_State* L = vm.state();
    static const luaL_Reg methods[] = {
        {"Ping", [](lua_State* L) -> int {
             lua_pushinteger(L, *static_cast<int*>(ScriptVM::from(L).context()));
             return 1;
         }},
        {nullptr, nullptr}};
    add_class_methods(L, "Folder", methods);
    add_class_event(L, "Folder", "Click", [button](lua_State* L, const std::shared_ptr<Instance>&) {
        push_signal(L, "Click", button->click, button);
    });
    add_class_event(L, "Folder", "Said", [button](lua_State* L, const std::shared_ptr<Instance>&) {
        push_signal(L, "Said", button->said, button);
    });
    CHECK(vm.run_source(R"(
        local f = Instance.new("Folder")
        assert(f:Ping() == 7)
        f.Click:Connect(function() print("clicked") end)
        f.Said:Connect(function(text, n) print(text .. n) end)
        assert(not pcall(function() return Instance.new("Part").Click end))
    )"));
    button->click.fire();
    button->said.fire("hi", 3);
    CHECK(log.contains(OutputKind::Print, "clicked"));
    CHECK(log.contains(OutputKind::Print, "hi3"));
}

static void test_script_instance() {
    Log log;
    auto game = make_place();
    ScriptVM vm(game, log.sink());
    auto script = Instance::create("Script");
    script->set("Source", std::string("print(script:GetFullName()) error('boom')"));
    script->set_parent(game->find_first_child("Workspace"));
    CHECK(!vm.run_script(script));
    CHECK(log.lines.size() >= 2);
    CHECK(log.lines[0].second == "Workspace.Script");
    CHECK(log.contains(OutputKind::Error, "Workspace.Script:1: boom"));
}

// ---- Play mode: which scripts run, and starting and stopping them

static Instance* add(Instance* parent, const char* class_name, const char* name = nullptr) {
    auto inst = Instance::create(class_name, Access::Engine);
    inst->set("Name", std::string(name ? name : class_name), Access::Engine);
    inst->set_parent(parent);
    return inst.get();
}

// Source is set before the script is parented: a script starts the moment
// it arrives where scripts run, with the Source it has then.
static Instance* add_script(Instance* parent, const char* class_name, const char* name,
                            const std::string& source) {
    auto s = Instance::create(class_name, Access::Engine);
    s->set("Name", std::string(name), Access::Engine);
    s->set("Source", source, Access::Engine);
    s->set_parent(parent);
    return s.get();
}

static std::shared_ptr<Instance> make_full_place() {
    auto game = Instance::create("DataModel", Access::Engine);
    for (const char* s : {"Workspace", "Players", "ReplicatedFirst", "ReplicatedStorage",
                          "ServerScriptService", "ServerStorage", "StarterGui", "StarterPack"})
        add(game.get(), s);
    Instance* sp = add(game.get(), "StarterPlayer");
    add(sp, "StarterPlayerScripts");
    add(sp, "StarterCharacterScripts");
    return game;
}

static int count_prints(const Log& log, std::string_view text) {
    int n = 0;
    for (auto& [k, s] : log.lines)
        if (k == OutputKind::Print && s == text) ++n;
    return n;
}

static void test_should_run() {
    auto game = make_full_place();
    auto in = [&](const char* service) { return game->find_first_child(service); };
    auto script_in = [&](const char* service, const char* cls = "Script", int context = 0) {
        Instance* s = add(in(service), cls);
        if (context) s->set("RunContext", EnumValue{"RunContext", context}, Access::Engine);
        return s;
    };
    CHECK(should_run(*script_in("Workspace"), *game));
    CHECK(should_run(*script_in("ServerScriptService"), *game));
    CHECK(!should_run(*script_in("ReplicatedStorage"), *game));
    CHECK(!should_run(*script_in("ServerStorage"), *game));
    CHECK(!should_run(*script_in("StarterGui"), *game));
    CHECK(should_run(*script_in("ReplicatedStorage", "Script", 1), *game));   // Server
    CHECK(!should_run(*script_in("ServerStorage", "Script", 1), *game));
    CHECK(should_run(*script_in("ReplicatedStorage", "Script", 2), *game));   // Client
    CHECK(!should_run(*script_in("ServerScriptService", "Script", 2), *game));
    CHECK(!should_run(*script_in("Workspace", "Script", 3), *game));          // Plugin
    CHECK(!should_run(*script_in("Workspace", "LocalScript"), *game));
    CHECK(should_run(*script_in("ReplicatedFirst", "LocalScript"), *game));
    CHECK(!should_run(*script_in("StarterGui", "LocalScript"), *game));       // the template
    CHECK(!should_run(*script_in("Workspace", "ModuleScript"), *game));
    Instance* off = script_in("Workspace");
    off->set("Enabled", false, Access::Engine);
    CHECK(!should_run(*off, *game));
    Instance* disabled = script_in("Workspace");
    disabled->set("Disabled", true, Access::Engine);
    CHECK(!should_run(*disabled, *game));
    auto loose = Instance::create("Script", Access::Engine);
    CHECK(!should_run(*loose, *game));

    // LocalScripts run from the local player's containers once it exists.
    auto player = add_local_player(*game);
    CHECK(player != nullptr);
    Instance* gui = player->find_first_child("PlayerGui");
    CHECK(gui && should_run(*add(gui, "LocalScript"), *game));
    Instance* players = game->find_first_child("Players");
    CHECK(std::get<InstanceRef>(players->get("LocalPlayer", Access::Engine)).get() == player.get());

    // With separate worlds, each side runs only its own scripts.
    const Side S = Side::Server, C = Side::Client;
    Instance* legacy = script_in("Workspace");
    CHECK(should_run(*legacy, *game, S) && !should_run(*legacy, *game, C));
    Instance* server = script_in("ReplicatedStorage", "Script", 1);
    CHECK(should_run(*server, *game, S) && !should_run(*server, *game, C));
    Instance* client = script_in("ReplicatedStorage", "Script", 2);
    CHECK(!should_run(*client, *game, S) && should_run(*client, *game, C));
    Instance* local = script_in("ReplicatedFirst", "LocalScript");
    CHECK(!should_run(*local, *game, S) && should_run(*local, *game, C));

    // A server world's player is not its local player.
    auto server_game = make_full_place();
    auto joined = add_local_player(*server_game, false);
    Instance* server_players = server_game->find_first_child("Players");
    Value local_player = server_players->get("LocalPlayer", Access::Engine);
    CHECK(joined && joined->parent() == server_players && !std::get_if<InstanceRef>(&local_player));
}

static void test_runner_starts_and_stops() {
    Log log;
    auto game = make_full_place();
    Instance* ws = game->find_first_child("Workspace");
    Instance* sss = game->find_first_child("ServerScriptService");
    Instance* storage = game->find_first_child("ServerStorage");
    // A server script that ticks every second from a spawned thread and
    // reports children added to Workspace.
    Instance* ticker = add_script(sss, "Script", "Ticker", R"(
        print("ticker start")
        task.spawn(function() while true do task.wait(1) print("tick") end end)
        workspace.ChildAdded:Connect(function(c) print("added " .. c.Name) end)
    )");
    add_script(game->find_first_child("ServerStorage"), "Script", "Stored", "print('stored ran')");
    add_script(game->find_first_child("StarterGui"), "LocalScript", "Hud",
               "print('hud in ' .. script.Parent.ClassName)");
    Instance* sps = game->find_first_child("StarterPlayer")->find_first_child("StarterPlayerScripts");
    add_script(sps, "LocalScript", "Controls",
               "print('controls for ' .. game:GetService('Players').LocalPlayer.Name)");
    add_script(game->find_first_child("ReplicatedStorage"), "ModuleScript", "Lib", "print('lib ran') return 7");
    add_script(ws, "Script", "UsesLib",
               "print('lib = ' .. require(game:GetService('ReplicatedStorage').Lib))");

    ScriptRunner runner(game, log.sink());
    CHECK(log.lines.empty());  // nothing runs before start
    runner.start();
    CHECK(count_prints(log, "ticker start") == 1);
    CHECK(count_prints(log, "stored ran") == 0);
    CHECK(count_prints(log, "hud in PlayerGui") == 1);  // the copy, not the template
    CHECK(count_prints(log, "controls for Player1") == 1);
    CHECK(count_prints(log, "lib ran") == 1);
    CHECK(count_prints(log, "lib = 7") == 1);

    for (int i = 0; i < 150; ++i) runner.step(1 / 60.0);  // 2.5 seconds
    CHECK(count_prints(log, "tick") == 2);

    // Disabling stops the script and every thread it started.
    ticker->set("Enabled", false, Access::Engine);
    CHECK(!runner.running(ticker));
    for (int i = 0; i < 120; ++i) runner.step(1 / 60.0);
    CHECK(count_prints(log, "tick") == 2);
    add(ws, "Part", "P1");
    CHECK(count_prints(log, "added P1") == 0);  // its connection is gone

    // Enabling it again starts it afresh.
    ticker->set("Enabled", true, Access::Engine);
    CHECK(count_prints(log, "ticker start") == 1);  // starts are queued for the next step
    runner.step(0);
    CHECK(count_prints(log, "ticker start") == 2);
    add(ws, "Part", "P2");
    CHECK(count_prints(log, "added P2") == 1);

    // Scripts added while playing start when they arrive where scripts run.
    Instance* late = add_script(storage, "Script", "Late", "print('late ran')");
    CHECK(count_prints(log, "late ran") == 0);
    late->set_parent(ws);
    runner.step(0);
    CHECK(count_prints(log, "late ran") == 1);
    CHECK(count_prints(log, "added Late") == 1);

    // Leaving the place stops a script (Destroy sets Parent to nil).
    ticker->set_parent(nullptr);
    CHECK(!runner.running(ticker));
    add(ws, "Part", "P3");
    CHECK(count_prints(log, "added P3") == 0);

    // A script that disables itself finishes its current run but never
    // resumes after a wait.
    add_script(ws, "Script", "Quitter", R"(
        print("quitter start")
        script.Enabled = false
        task.wait(0.1)
        print("quitter resumed")
    )");
    for (int i = 0; i < 30; ++i) runner.step(1 / 60.0);
    CHECK(count_prints(log, "quitter start") == 1);
    CHECK(count_prints(log, "quitter resumed") == 0);

    // Changing RunContext restarts the script when it may run in the new one.
    Instance* ctx = add_script(ws, "Script", "Ctx", "print('ctx start')");
    runner.step(0);
    CHECK(count_prints(log, "ctx start") == 1);
    ctx->set("RunContext", EnumValue{"RunContext", 1}, Access::Engine);  // Server
    runner.step(0);
    CHECK(count_prints(log, "ctx start") == 2);
    ctx->set("RunContext", EnumValue{"RunContext", 3}, Access::Engine);  // Plugin: stops
    CHECK(!runner.running(ctx));
    if (failures) log.dump();
}

// Scripts that bring scripts in must not start them on their own native
// stack: these two used to recurse until the stack overflowed.
static void test_runner_self_starting_scripts() {
    Log log;
    auto game = make_full_place();
    Instance* ws = game->find_first_child("Workspace");
    add_script(ws, "Script", "Hopper", R"(
        print("hop")
        local p = script.Parent
        script.Parent = nil
        script.Parent = p
    )");
    add_script(ws, "Script", "Cloner", R"(
        print("clone")
        script:Clone().Parent = script.Parent
    )");
    ScriptRunner runner(game, log.sink());
    runner.start();
    // Each comes back (or copies itself) once per step at most.
    CHECK(count_prints(log, "hop") == 1);
    CHECK(count_prints(log, "clone") == 1);
    for (int i = 0; i < 5; ++i) runner.step(1 / 60.0);
    CHECK(count_prints(log, "hop") == 6);
    CHECK(count_prints(log, "clone") == 6);

    // The cap: many scripts arriving at once start over several steps.
    Instance* folder = add(game->find_first_child("ServerStorage"), "Folder", "Many");
    const int many = ScriptRunner::kMaxStartsPerStep + 10;
    for (int i = 0; i < many; ++i) add_script(folder, "Script", "M", "print('many')");
    folder->set_parent(ws);
    runner.step(0);
    CHECK(count_prints(log, "many") <= ScriptRunner::kMaxStartsPerStep);
    runner.step(0);
    runner.step(0);
    CHECK(count_prints(log, "many") == many);
    if (failures) log.dump();
}

// A module's code belongs to the script that required it first. When that
// script stops while the module is still loading, the other scripts waiting
// on the module get the loading error instead of waiting forever.
static void test_runner_module_requirer_stops() {
    Log log;
    auto game = make_full_place();
    Instance* ws = game->find_first_child("Workspace");
    Instance* rs = game->find_first_child("ReplicatedStorage");
    add_script(rs, "ModuleScript", "Slow", "print('slow start') task.wait(1) print('slow done') return 5");
    add_script(rs, "ModuleScript", "Fast", "return 3");
    Instance* first = add_script(ws, "Script", "First", R"(
        print("fast " .. require(game.ReplicatedStorage.Fast))
        print("first got " .. require(game.ReplicatedStorage.Slow))
    )");
    add_script(ws, "Script", "Second", R"(
        task.wait(0.25)
        local ok = pcall(function() return require(game.ReplicatedStorage.Slow) end)
        print("second ok " .. tostring(ok))
    )");
    ScriptRunner runner(game, log.sink());
    runner.start();
    CHECK(count_prints(log, "slow start") == 1);
    for (int i = 0; i < 30; ++i) runner.step(1 / 60.0);  // 0.5 s: Second is waiting too
    CHECK(count_prints(log, "second ok") == 0);

    first->set("Enabled", false, Access::Engine);
    CHECK(count_prints(log, "second ok false") == 1);
    CHECK(log.contains(OutputKind::Warning, "Module ReplicatedStorage.Slow stopped loading"));
    for (int i = 0; i < 90; ++i) runner.step(1 / 60.0);
    CHECK(count_prints(log, "slow done") == 0);
    CHECK(count_prints(log, "first got") == 0);

    // A module that finished keeps its value after its first requirer stops.
    add_script(ws, "Script", "Third", "print('third ' .. require(game.ReplicatedStorage.Fast))");
    runner.step(0);
    CHECK(count_prints(log, "fast 3") == 1);
    CHECK(count_prints(log, "third 3") == 1);
    if (failures) log.dump();
}

// debug.profilebegin and debug.profileend mark zones in the frame profiler.
// Scripts can only close their own zones, and a zone left open across a
// yield ends with the resume that opened it.
static void test_profile_zones() {
    using profile::Profiler;
    Profiler& p = Profiler::get();
    Log log;
    auto game = make_place();
    ScriptVM vm(game, log.sink());

    p.begin_frame();
    p.begin_zone("Scripts");  // what the editor wraps the script step in
    vm.run_source(R"(
        debug.profilebegin("Outer")
        debug.profilebegin("Inner")
        debug.profileend()
        debug.profileend()
        debug.profileend()  -- one too many: must not close "Scripts"
        debug.profilebegin("Waits")
        task.wait(1)
        debug.profileend()
    )");
    CHECK(p.open_zones() == 1);  // only "Scripts": "Waits" ended with the resume
    p.end_zone();
    p.end_frame();

    const profile::FrameRecord& f = p.frames().back();
    auto find = [&](const char* name) -> const profile::ZoneRecord* {
        for (const auto& z : f.zones)
            if (*z.name == name) return &z;
        return nullptr;
    };
    CHECK(find("Outer") && find("Outer")->depth == 1);
    CHECK(find("Inner") && find("Inner")->depth == 2);
    CHECK(find("Waits") && !find("Waits")->unclosed);
    CHECK(find("Scripts") && !find("Scripts")->unclosed);

    // The resumed thread's profileend has nothing of its own to close.
    p.begin_frame();
    p.begin_zone("Scripts");
    vm.step(2.0);
    CHECK(p.open_zones() == 1);
    p.end_zone();
    p.end_frame();

    // A label must be a string (numbers convert, as in Luau).
    CHECK(!vm.run_source("debug.profilebegin()"));
    if (failures) log.dump();
}

// Packing for remotes and data stores (engine/script/pack.hpp). `source`
// sets the global v; it is packed with `rules`, unpacked into the global w,
// and `check` (Luau) must return true. Returns the error text if packing
// failed, or "" when it worked.
static std::string pack_case(const char* source, PackRules rules, const char* check = nullptr,
                             std::string* json = nullptr) {
    Log log;
    auto game = make_place();
    ScriptVM vm(game, log.sink());
    vm.set_timeout(0);
    CHECK(vm.run_source(source));
    lua_State* L = vm.state();
    lua_getglobal(L, "_G");
    lua_getfield(L, -1, "v");
    // pack raises Luau errors, so call it the way a binding would.
    struct Args { PackRules rules; codec::Packed out; } args{rules, {}};
    lua_pushlightuserdata(L, &args);
    lua_pushcclosure(L, [](lua_State* S) -> int {
        auto* a = static_cast<Args*>(lua_tolightuserdata(S, lua_upvalueindex(1)));
        a->out = pack(S, 1, a->rules);
        return 0;
    }, "pack", 1);
    lua_insert(L, -2);
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        std::string err = lua_tostring(L, -1);
        lua_pop(L, 2);
        return err;
    }
    if (json) *json = codec::to_json(args.out);
    push_packed(L, args.out);
    lua_setfield(L, -2, "w");
    lua_pop(L, 1);
    if (check) {
        std::string code = std::string("assert(") + check + ") print('ok')";
        vm.run_source(code);
        if (log.last_print() != "ok") {
            std::fprintf(stderr, "    check failed: %s\n", check);
            log.dump();
            ++failures;
        }
    }
    return "";
}

static void test_pack_rules() {
    const PackRules R = PackRules::Remote, D = PackRules::DataStore;
    // Numbers and strings exactly.
    pack_case("_G.v = {0/0, 1/0, -0, 2^53 + 1, 'a\\0b\\255'}", R,
              "_G.w[1] ~= _G.w[1] and _G.w[2] == math.huge and 1/_G.w[3] < 0 and _G.w[4] == 2^53 + 1 "
              "and _G.w[5] == 'a\\0b\\255'");
    // Datatypes and instances travel to remotes; functions do not.
    pack_case("_G.v = {pos = Vector3.new(1, 2, 3), cf = CFrame.new(1, 2, 3), part = workspace, "
              "f = print, mat = Enum.Material, item = Enum.Material.Wood}", R,
              "_G.w.pos == Vector3.new(1, 2, 3) and _G.w.cf.Position == Vector3.new(1, 2, 3) and "
              "_G.w.part == workspace and _G.w.f == nil and _G.w.mat == nil and _G.w.item == Enum.Material.Wood");
    // Tables are copies, with no metatable, shared parts copied twice.
    pack_case("local s = {1} _G.v = setmetatable({a = s, b = s}, {})", R,
              "getmetatable(_G.w) == nil and _G.w.a ~= _G.w.b and _G.w.a[1] == 1");
    // Array versus dictionary, and key conversion.
    pack_case("_G.v = {1, 2, x = 3}", R, "#_G.w == 2 and _G.w.x == nil");
    pack_case("_G.v = {[2] = 'b', [-1] = 'm', [1.5] = 'h'}", R,
              "_G.w['2'] == 'b' and _G.w['-1'] == 'm' and _G.w['1'] == 'h' and _G.w[2] == nil");
    pack_case("_G.v = {[workspace] = 1}", R, "_G.w['<Instance> (Workspace)'] == 1");
    pack_case("_G.v = {[{}] = 1}", R, "next(_G.w):sub(1, 15) == '<Table> (table:'");
    // Errors.
    CHECK(pack_case("local t = {} t.self = t _G.v = t", R).find("tables cannot be cyclic") != std::string::npos);
    CHECK(pack_case("_G.v = {[true] = 1}", R).find("Invalid table key type used") != std::string::npos);
    CHECK(pack_case("_G.v = {1, [false] = 2}", R).find("Invalid table key type used") != std::string::npos);
    CHECK(pack_case("local t = {} for i = 1, 600 do t = {t} end _G.v = t", R).find("nested too deeply") !=
          std::string::npos);
    pack_case("local t = {} for i = 1, 200 do t = {t} end _G.v = t", R, "_G.w[1][1][1] ~= nil");

    // Data stores: JSON-shaped values only.
    std::string json;
    pack_case("_G.v = {coins = 10, name = 'x', items = {'a', 'b'}, empty = {}}", D,
              "_G.w.coins == 10 and _G.w.items[2] == 'b'", &json);
    CHECK(json == R"({"coins":10,"empty":[],"items":["a","b"],"name":"x"})");
    CHECK(pack_case("_G.v = {pos = Vector3.new()}", D) == "Can't store Vector3 in DataStore.");
    CHECK(pack_case("_G.v = workspace", D) == "Can't store Instance in DataStore.");
    CHECK(pack_case("_G.v = {print}", D) == "Can't store function in DataStore.");
    CHECK(pack_case("_G.v = {[Vector3.new()] = 1}", D) == "Can't store a table with Vector3 keys in DataStore.");
}

// DataStoreService on local files: the methods, their yields, and the
// errors scripts see. The store writes straight to files here so the test
// can check what was saved.
static void test_data_stores() {
    namespace fs = std::filesystem;
    // Unique per run: CI runners share one /tmp, and two runs sharing a store
    // directory overwrote each other's saved values.
    fs::path root = fs::temp_directory_path() / ("goblocks_test_script_datastore_" + InstanceId::generate().to_string());
    fs::remove_all(root);
    Log log;
    ScriptVM vm(make_place(), log.sink());
    vm.set_timeout(0);

    // Without a store (plugins, edit mode) the calls fail clearly.
    CHECK(!vm.run_source("game:GetService('DataStoreService'):GetDataStore('x'):GetAsync('k')"));
    CHECK(log.contains(OutputKind::Error, "only works in server scripts"));

    auto store = std::make_shared<datastore::LocalStore>(root, datastore::LocalStore::Writes::ToFiles);
    vm.set_data_stores(store);
    CHECK(vm.run_source(R"(
        local service = game:GetService("DataStoreService")
        local ds = service:GetDataStore("Players")
        assert(ds == service:GetDataStore("Players", "global"), "one object per name and scope")
        assert(ds:IsA("GlobalDataStore") and ds.Name == "Players")

        -- Each call yields until the next step, so other threads run meanwhile.
        local order = {}
        task.defer(function() table.insert(order, "other") end)
        assert(ds:GetAsync("p1") == nil)
        table.insert(order, "after get")

        ds:SetAsync("p1", {coins = 5, items = {"sword"}})
        assert(ds:GetAsync("p1").items[1] == "sword")
        assert(service:GetDataStore("Players", "test"):GetAsync("p1") == nil, "scopes are separate")
        assert(ds:IncrementAsync("visits") == 1)
        assert(ds:IncrementAsync("visits", 4) == 5)

        local seen
        local new = ds:UpdateAsync("p1", function(old, info)
            seen = old.coins
            old.coins += 1
            return old
        end)
        assert(seen == 5 and new.coins == 6)
        assert(ds:UpdateAsync("p1", function() return nil end) == nil, "nil cancels")
        assert(ds:GetAsync("p1").coins == 6)
        assert(ds:RemoveAsync("p1").coins == 6)
        assert(ds:GetAsync("p1") == nil)

        local function err(f, ...)
            local ok, e = pcall(f, ...)
            assert(not ok)
            return e
        end
        assert(err(ds.GetAsync, ds, ""):find("101: Key name can't be empty"))
        assert(err(ds.SetAsync, ds, string.rep("k", 51), 1):find("102: Key name exceeds"))
        assert(err(ds.SetAsync, ds, "k", workspace):find("Can't store Instance in DataStore"))
        assert(err(ds.SetAsync, ds, "k", string.rep("x", 4194304)):find("105:"))
        assert(err(service.GetDataStore, service, string.rep("n", 51)):find("50 character limit"))
        ds:SetAsync("word", "hi")
        assert(err(ds.IncrementAsync, ds, "word"):find("not a number"))
        assert(err(ds.UpdateAsync, ds, "k", function() task.wait() return 1 end):find("yield"))

        print(table.concat(order, ","))
    )"));
    for (int i = 1; i <= 40; ++i) vm.step(i / 60.0);
    CHECK(log.last_print() == "other,after get");
    CHECK(log.contains(OutputKind::Info, "kept until Stop"));
    std::ifstream in(store->file_of({"Players", "global", "visits"}));
    std::string saved((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(saved == "5");
    if (failures) log.dump();
    fs::remove_all(root);
}

// RemoteEvent in two VMs standing for the server and the client. Here both
// see one place, so the "bus" hands calls across unchanged.
static void test_remote_events() {
    Log log;
    auto game = make_place();
    auto player = Instance::create("Player", Access::Engine);
    auto remote = Instance::create("RemoteEvent", Access::Engine);
    remote->set("Name", std::string("Ping"), Access::Engine);
    remote->set_parent(game->find_first_child("ReplicatedStorage"));
    ScriptVM server(game, log.sink()), client(game, log.sink());
    server.set_timeout(0);
    client.set_timeout(0);

    // Without Play's two worlds, Fire calls fail clearly.
    CHECK(!server.run_source("game.ReplicatedStorage.Ping:FireAllClients()"));
    CHECK(log.contains(OutputKind::Error, "needs Play's server and client worlds"));

    std::vector<RemoteCall> to_server, to_client;
    set_remote_sink(server, RemoteSide::Server, [&](RemoteCall c) { to_client.push_back(std::move(c)); });
    set_remote_sink(client, RemoteSide::Client, [&](RemoteCall c) { to_server.push_back(std::move(c)); });

    // Each side may only fire its own way.
    log.lines.clear();
    CHECK(!server.run_source("game.ReplicatedStorage.Ping:FireServer()"));
    CHECK(log.contains(OutputKind::Error, "FireServer can only be called from the client"));
    CHECK(!client.run_source("game.ReplicatedStorage.Ping:FireAllClients()"));
    CHECK(log.contains(OutputKind::Error, "FireAllClients can only be called from the server"));
    CHECK(!server.run_source("game.ReplicatedStorage.Ping:FireClient(workspace)"));
    CHECK(log.contains(OutputKind::Error, "must be a Player"));

    // Client to server: the count is kept, trailing nil included, and the
    // handler gets the player first.
    CHECK(server.run_source(R"(
        game.ReplicatedStorage.Ping.OnServerEvent:Connect(function(player, ...)
            print("server got", player.ClassName, select("#", ...), (...))
        end)
    )"));
    CHECK(client.run_source("game.ReplicatedStorage.Ping:FireServer('hi', nil)"));
    CHECK(to_server.size() == 1 && to_server[0].args.size() == 2);
    CHECK(log.last_print() != "server got Player 2 hi");  // not delivered yet
    RemoteCall arrived = to_server[0];
    arrived.player = player;  // the bus adds the sender
    deliver_remote(server, arrived);
    server.step(0);
    CHECK(log.last_print() == "server got Player 2 hi");

    // Server to client: events sent before anything connects wait for the
    // first handler.
    CHECK(server.run_source("game.ReplicatedStorage.Ping:FireAllClients({n = 1}) "
                            "game.ReplicatedStorage.Ping:FireAllClients({n = 2})"));
    CHECK(to_client.size() == 2 && to_client[0].to == RemoteCall::To::AllClients);
    for (auto& c : to_client) deliver_remote(client, c);
    CHECK(client.run_source(R"(
        local got = {}
        game.ReplicatedStorage.Ping.OnClientEvent:Connect(function(t) table.insert(got, t.n) end)
        task.wait()
        print("client got " .. table.concat(got, ","))
    )"));
    client.step(1);
    CHECK(log.last_print() == "client got 1,2");
    if (failures) log.dump();
}

// RemoteFunction across two VMs; the test plays the bus by handing each
// message to the other VM.
static void test_remote_functions() {
    Log log;
    auto game = make_place();
    auto player = Instance::create("Player", Access::Engine);
    player->set_parent(game->find_first_child("Workspace"));  // somewhere scripts can name it
    auto fn = Instance::create("RemoteFunction", Access::Engine);
    fn->set("Name", std::string("Fn"), Access::Engine);
    fn->set_parent(game->find_first_child("ReplicatedStorage"));
    ScriptVM server(game, log.sink()), client(game, log.sink());
    server.set_timeout(0);
    client.set_timeout(0);
    std::vector<RemoteCall> to_server, to_client;
    set_remote_sink(server, RemoteSide::Server, [&](RemoteCall c) { to_client.push_back(std::move(c)); });
    set_remote_sink(client, RemoteSide::Client, [&](RemoteCall c) { to_server.push_back(std::move(c)); });
    auto pass = [&](std::vector<RemoteCall>& queue, ScriptVM& vm, bool from_client) {
        std::vector<RemoteCall> batch = std::move(queue);
        queue.clear();
        for (RemoteCall& c : batch) {
            if (from_client && c.kind != RemoteCall::Kind::Reply) c.player = player;
            if (!from_client) c.player = nullptr;
            deliver_remote(vm, c);
        }
    };

    CHECK(!server.run_source("game.ReplicatedStorage.Fn:InvokeServer()"));
    CHECK(log.contains(OutputKind::Error, "InvokeServer can only be called from the client"));
    CHECK(!server.run_source("print(game.ReplicatedStorage.Fn.OnServerInvoke)"));
    CHECK(log.contains(OutputKind::Error, "OnServerInvoke is a callback member of"));

    // The call waits for the server; an invoke that arrives before the
    // callback is set waits for it.
    CHECK(client.run_source(R"(
        local sum, tag = game.ReplicatedStorage.Fn:InvokeServer(2, 3)
        print("sum " .. sum .. " " .. tag)
        local ok, err = pcall(function() return game.ReplicatedStorage.Fn:InvokeServer("boom") end)
        print("error " .. tostring(ok) .. " " .. tostring(err))
    )"));
    CHECK(to_server.size() == 1 && to_server[0].kind == RemoteCall::Kind::Invoke);
    pass(to_server, server, true);
    CHECK(to_client.empty());  // no callback yet
    CHECK(server.run_source(R"(
        game.ReplicatedStorage.Fn.OnServerInvoke = function(p, a, b)
            if a == "boom" then error("no thanks") end
            return a + b, p.ClassName
        end
    )"));
    CHECK(to_client.size() == 1 && to_client[0].kind == RemoteCall::Kind::Reply && to_client[0].ok);
    pass(to_client, client, false);
    CHECK(log.last_print() == "sum 5 Player");
    pass(to_server, server, true);  // the second call
    pass(to_client, client, false);
    CHECK(log.last_print().find("error false") == 0 && log.last_print().find("no thanks") != std::string::npos);

    // InvokeClient gives up when the client never answers.
    CHECK(server.run_source(R"(
        local ok, err = pcall(function() return game.ReplicatedStorage.Fn:InvokeClient(workspace.Player) end)
        print("client call " .. tostring(ok) .. " " .. tostring(err))
    )"));
    server.step(10);
    expire_remote_calls(server);
    CHECK(log.last_print().find("client call") == std::string::npos);
    server.step(31);
    expire_remote_calls(server);
    CHECK(log.last_print().find("client call false") == 0 && log.last_print().find("timed out") != std::string::npos);
    if (failures) log.dump();
}

// ---- 2. Luau files

// Player characters and engine-side state changes reach scripts as events
// (design note 0017); Play's server VM gets a character_loader.
static void test_humanoid_events() {
    Log log;
    auto game = make_full_place();
    auto player = Instance::create("Player", Access::Engine);
    player->set_parent(game->find_first_child("Players"));
    ScriptVM vm(game, log.sink());
    vm.set_timeout(0);
    CHECK(!vm.run_source("game.Players.Player:LoadCharacter()"));
    CHECK(log.contains(OutputKind::Error, "LoadCharacter can only be called by the server"));

    CHECK(vm.run_source(R"(
        local p = game.Players.Player
        p.CharacterAdded:Connect(function(c) print("added " .. c.Name) end)
        p.CharacterRemoving:Connect(function(c) print("removing " .. c.Name) end)
    )"));
    int loads = 0;
    vm.character_loader() = [&](Instance& p) {
        auto model = Instance::create("Model", Access::Engine);
        model->set("Name", std::string("Body") + std::to_string(++loads), Access::Engine);
        auto h = Instance::create("Humanoid", Access::Engine);
        h->set_parent(model.get());
        model->set_parent(game->find_first_child("Workspace"));
        p.set("Character", InstanceRef(model), Access::Engine);
    };
    CHECK(vm.run_source("game.Players.Player:LoadCharacter()"));
    CHECK(log.last_print() == "added Body1");
    player->set("Character", InstanceRef(), Access::Engine);
    CHECK(log.last_print() == "removing Body1");

    // Running fires from RunSpeed (engine-only), on entering Running and on
    // speed changes, never with the -1 that means "not running".
    Instance* body = game->find_first_child("Workspace")->find_first_child("Body1");
    CHECK(vm.run_source(R"(
        workspace.Body1.Humanoid.Running:Connect(function(speed) print("running " .. speed) end)
    )"));
    Instance& h = *body->find_first_child("Humanoid");
    h.set("RunSpeed", 0.0, Access::Engine);
    CHECK(log.last_print() == "running 0");
    h.set("RunSpeed", 16.0, Access::Engine);
    CHECK(log.last_print() == "running 16");
    h.set("RunSpeed", -1.0, Access::Engine);
    CHECK(log.last_print() == "running 16");
}

// RunService: events fire in frame order with their arguments, the Is
// methods follow the side, and BindToRenderStep runs by priority.
static void test_run_service() {
    {
        Log log;
        auto game = make_full_place();
        add_script(game->find_first_child("ReplicatedFirst"), "LocalScript", "Frame", R"(
            local rs = game:GetService("RunService")
            print("client", rs:IsClient(), rs:IsServer(), rs:IsRunning(), rs:IsEdit())
            local order = {}
            rs:BindToRenderStep("late", 300, function(dt) table.insert(order, "late") end)
            rs:BindToRenderStep("early", 100, function(dt) table.insert(order, "early") end)
            rs:BindToRenderStep("gone", 200, function() table.insert(order, "gone") end)
            rs:UnbindFromRenderStep("gone")
            rs.RenderStepped:Connect(function(dt) table.insert(order, "render") end)
            rs.PreSimulation:Connect(function(dt) table.insert(order, "presim") end)
            rs.Stepped:Connect(function(t, dt) table.insert(order, "stepped " .. t .. " " .. dt) end)
            rs.Heartbeat:Connect(function(dt)
                table.insert(order, "heartbeat " .. dt)
                print(table.concat(order, ","))
                order = {}
            end)
        )");
        ScriptRunner client(game, log.sink(), {}, Side::Client);
        client.start();
        CHECK(count_prints(log, "client true false true false") == 1);
        client.pre_render(0.5);
        client.pre_simulation(0.5);
        client.step(0.5);
        CHECK(count_prints(log, "early,late,render,presim,stepped 0 0.5,heartbeat 0.5") == 1);
    }
    {
        Log log;
        auto game = make_full_place();
        add_script(game->find_first_child("ServerScriptService"), "Script", "S", R"(
            local rs = game:GetService("RunService")
            print("server", rs:IsClient(), rs:IsServer(), rs:IsStudio(), rs:IsRunMode())
            rs.RenderStepped:Connect(function() print("render on server") end)
            print(pcall(rs.BindToRenderStep, rs, "x", 1, function() end))
        )");
        ScriptRunner server(game, log.sink(), {}, Side::Server);
        server.start();
        CHECK(count_prints(log, "server false true true false") == 1);
        server.pre_render(0.1);
        CHECK(count_prints(log, "render on server") == 0);
        CHECK(log.last_print().find("false") == 0);
    }
    {
        // Outside Play (edit mode) the editor counts as the server.
        Log log;
        ScriptVM vm(make_full_place(), log.sink());
        CHECK(vm.run_source("local rs = game:GetService('RunService') print(rs:IsServer(), rs:IsClient(), rs:IsEdit())"));
        CHECK(log.last_print() == "true false true");
    }
}

// part.Touched and TouchEnded pass the other part; without signals from
// physics they exist but never fire. The collision group methods edit
// Workspace's table, through Workspace or PhysicsService.
static void test_touch_events_and_collision_groups() {
    Log log;
    auto game = make_full_place();
    Instance* ws = game->find_first_child("Workspace");
    auto a = Instance::create("Part");
    a->set("Name", std::string("A"));
    a->set_parent(ws);
    auto b = Instance::create("Part");
    b->set("Name", std::string("B"));
    b->set_parent(ws);
    {
        ScriptVM plain(game, log.sink());
        CHECK(plain.run_source("workspace.A.Touched:Connect(function() end) print('connected')"));
        CHECK(log.last_print() == "connected");
    }
    TouchSignal touched, ended;
    ScriptVM vm(game, log.sink());
    set_touch_events(vm, touched, ended);
    CHECK(vm.run_source(R"(
        workspace.A.Touched:Connect(function(hit) print("A touched " .. hit.Name) end)
        workspace.B.TouchEnded:Connect(function(hit) print("B ended " .. hit.Name) end)
    )"));
    touched.fire(a.get(), b.get());
    CHECK(log.last_print() == "A touched B");
    touched.fire(b.get(), a.get());  // B has no Touched handler
    CHECK(log.last_print() == "A touched B");
    ended.fire(b.get(), a.get());
    CHECK(log.last_print() == "B ended A");

    CHECK(vm.run_source(R"(
        local ps = game:GetService("PhysicsService")
        workspace:RegisterCollisionGroup("Red")
        ps:RegisterCollisionGroup("Blue")
        workspace:CollisionGroupSetCollidable("Red", "Blue", false)
        local list = {}
        for _, g in ps:GetRegisteredCollisionGroups() do table.insert(list, g.id .. g.name) end
        print(table.concat(list, ","), workspace:CollisionGroupsAreCollidable("Blue", "Red"),
              ps:IsCollisionGroupRegistered("Red"), ps:GetMaxCollisionGroups())
    )"));
    CHECK(log.last_print() == "0Default,1Red,2Blue false true 32");
    CHECK(vm.run_source(R"(
        print(pcall(workspace.UnregisterCollisionGroup, workspace, "Default"))
    )"));
    CHECK(log.last_print() == "false Cannot unregister the Default collision group");
    CHECK(vm.run_source(R"(print(pcall(function() return workspace.CollisionGroups end)))"));
    CHECK(log.last_print().rfind("false", 0) == 0);  // the table is not a script property
    Value text = ws->get("CollisionGroups", Access::Engine);
    CHECK(CollisionGroups::parse(std::get<std::string>(text)).id_of("Blue") == 2);
}

// CollectionService finds tagged instances and reports them entering and
// leaving the place; Instance has the same tag methods.
static void test_collection_service() {
    Log log;
    auto game = make_full_place();
    ScriptVM vm(game, log.sink());
    CHECK(vm.run_source(R"(
        local cs = game:GetService("CollectionService")
        local seen = {}
        cs:GetInstanceAddedSignal("Lava"):Connect(function(i) table.insert(seen, "+" .. i.Name) end)
        cs:GetInstanceRemovedSignal("Lava"):Connect(function(i) table.insert(seen, "-" .. i.Name) end)
        _G.seen = seen

        local a = Instance.new("Part") a.Name = "A"
        a:AddTag("Lava")            -- not in the place yet: no event
        a.Parent = workspace        -- +A
        local b = Instance.new("Part") b.Name = "B" b.Parent = workspace
        cs:AddTag(b, "Lava")        -- +B
        cs:AddTag(b, "Ice")
        print(#cs:GetTagged("Lava"), cs:HasTag(b, "Ice"), b:HasTag("Lava"), table.concat(cs:GetAllTags(), ","))
        print(table.concat(b:GetTags(), ","), table.concat(cs:GetTags(a), ","))
        b:RemoveTag("Lava")         -- -B
        a.Parent = nil              -- -A
        print(#cs:GetTagged("Lava"), workspace.DescendantAdded ~= nil)
    )"));
    vm.step(0);
    CHECK(vm.run_source("print(table.concat(_G.seen, ','))"));
    CHECK(count_prints(log, "2 true true Ice,Lava") == 1);
    CHECK(count_prints(log, "Lava,Ice Lava") == 1);
    CHECK(count_prints(log, "0 true") == 1);
    CHECK(log.last_print() == "+A,+B,-B,-A");
}

static bool run_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    Log log;
    auto game = make_place();
    ScriptVM vm(game, log.sink());
    // The wall-clock limit is off here: a loaded CI runner under ASan can take
    // over 10 s for references.luau's 200,000-deep loop. test_timeout covers the limit.
    vm.set_timeout(0);
    auto script = Instance::create("Script");
    script->set("Name", path.stem().string());
    script->set("Source", ss.str());
    script->set_parent(game->find_first_child("Workspace"));
    vm.run_script(script);
    for (int frame = 1; frame <= 600; ++frame) vm.step(frame / 60.0);
    std::vector<std::string> expected;
    std::string line;
    std::istringstream lines(ss.str());
    while (std::getline(lines, line))
        if (line.rfind("-- expect-error: ", 0) == 0) expected.push_back(line.substr(17));
    bool ok = log.last_print() == "done";
    for (auto& [kind, text] : log.lines) {
        if (kind != OutputKind::Error) continue;
        auto it = std::find_if(expected.begin(), expected.end(),
                               [&](const std::string& e) { return text.find(e) != std::string::npos; });
        if (it == expected.end()) ok = false;
        else expected.erase(it);
    }
    ok = ok && expected.empty();
    std::fprintf(stderr, "%s %s\n", ok ? "ok  " : "FAIL", path.filename().string().c_str());
    if (!ok) log.dump();
    return ok;
}

// Animator:LoadAnimation and AnimationTrack from a script, playing a clip
// file onto a rig's Motor6D (engine/animation does the playing).
static void test_animation_api(const std::filesystem::path& clip_file) {
    // tests/data/animation/rise.gbmx: Arm rises 2 studs over one second,
    // with a "Hit" marker (Value "bonk") at the end.
    Log log;
    auto game = make_full_place();
    Instance* ws = game->find_first_child("Workspace");
    Instance* rig = add(ws, "Model");
    rig->set("Name", std::string("Rig"), Access::Engine);
    Instance* torso = add(rig, "Part");
    torso->set("Name", std::string("Torso"), Access::Engine);
    Instance* arm = add(rig, "Part");
    arm->set("Name", std::string("Arm"), Access::Engine);
    Instance* motor = add(torso, "Motor6D");
    motor->set("Part0", InstanceRef(torso), Access::Engine);
    motor->set("Part1", InstanceRef(arm), Access::Engine);
    add(add(rig, "Humanoid"), "Animator");
    std::string path = clip_file.string();
    add_script(game->find_first_child("ServerScriptService"), "Script", "Anim", R"(
        local rig = workspace.Rig
        local animator = rig.Humanoid.Animator
        local anim = Instance.new("Animation")
        anim.Name = "Rise"
        anim.AnimationId = ")" + path + R"("
        animator.AnimationPlayed:Connect(function(t) print("played " .. t.Name) end)
        local track = animator:LoadAnimation(anim)
        print("loaded", track.Name, track.Length, track.Looped, track.Priority.Name, track.Animation == anim)
        track:GetMarkerReachedSignal("Hit"):Connect(function(v) print("marker " .. v) end)
        track.Stopped:Connect(function() print("stopped") end)
        track.Ended:Connect(function() print("ended") end)
        track.Looped = false
        track:Play(0)
        print("playing", track.IsPlaying, #animator:GetPlayingAnimationTracks())
        print("keyframe time", pcall(track.GetTimeOfKeyframe, track, "Nope"))
        local bad = Instance.new("Animation")
        bad.AnimationId = "rbxassetid://123"
        local fallback = rig.Humanoid:LoadAnimation(bad)  -- the old way, through the Animator
        print("bad", fallback.Length, #rig.Humanoid:GetChildren())
        print(pcall(function() return animator:LoadAnimation(workspace) end))
    )");
    ScriptRunner runner(game, log.sink(), {}, Side::Server);
    runner.start();
    CHECK(count_prints(log, "loaded Rise 1 true Action true") == 1);
    CHECK(count_prints(log, "played Rise") == 1);
    CHECK(count_prints(log, "playing true 1") == 1);
    CHECK(count_prints(log, "bad 0 1") == 1);
    CHECK(log.contains(OutputKind::Warning, "rbxassetid://123"));
    runner.pre_simulation(0.5);
    runner.step(0.5);
    CHECK(std::fabs(std::get<CFrame>(motor->get("Transform", Access::Engine)).pos.y - 1) < 1e-4);
    runner.pre_simulation(0.6);
    runner.step(0.6);
    CHECK(count_prints(log, "marker bonk") == 1);
    CHECK(count_prints(log, "stopped") == 1);
    runner.pre_simulation(0.2);
    runner.step(0.2);
    CHECK(count_prints(log, "ended") == 1);
    if (failures) log.dump();
}

int main(int argc, char** argv) {
    test_sandbox();
    test_timeout();
    test_memory_limit();
    test_globals_listed();
    test_every_property();
    test_scheduler_order();
    test_gc_during_nested_resume();
    test_vm_gone_before_instances();
    test_extension_hooks();
    test_script_instance();
    test_should_run();
    test_runner_starts_and_stops();
    test_runner_self_starting_scripts();
    test_runner_module_requirer_stops();
    test_profile_zones();
    test_pack_rules();
    test_data_stores();
    test_remote_events();
    test_remote_functions();
    test_humanoid_events();
    test_run_service();
    test_touch_events_and_collision_groups();
    test_collection_service();
    if (argc > 1) test_animation_api(std::filesystem::path(argv[1]).parent_path() / "data" / "animation" / "rise.gbmx");

    if (argc > 1) {
        std::vector<std::filesystem::path> files;
        for (auto& e : std::filesystem::directory_iterator(argv[1]))
            if (e.path().extension() == ".luau") files.push_back(e.path());
        std::sort(files.begin(), files.end());
        CHECK(!files.empty());
        for (auto& f : files)
            if (!run_file(f)) ++failures;
    }
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
