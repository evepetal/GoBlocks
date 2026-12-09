// Tests for the scripting module. Two parts:
//   1. C++ checks of the VM itself: sandbox, limits, the global list, and a
//      read/write round trip of every scriptable property of every class.
//   2. Every tests/luau/*.luau file, each run in a fresh VM with a small
//      place (game > Workspace, ReplicatedStorage). A file passes when its
//      last printed line is "done" and every error it reports is expected:
//      a line "-- expect-error: <text>" allows one error containing <text>. The runner
//      steps the scheduler for 10 simulated seconds so task.wait works.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <lua.h>
#include <lualib.h>

#include "../engine/script/script_vm.hpp"
#include "../engine/script/signals.hpp"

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
    for (const auto& g : api::kGlobals) {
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
    for (const auto& m : api::kLibraryMembers) {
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
    for (const auto& c : api::kClasses) {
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

// ---- 2. Luau files

static bool run_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    Log log;
    auto game = make_place();
    ScriptVM vm(game, log.sink());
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
