#include "script_vm.hpp"

#include <lua.h>
#include <luacode.h>
#include <lualib.h>

#include <cstdlib>
#include <vector>

#include "bindings.hpp"
#include "engine/profile/profiler.hpp"

namespace goblocks::script {

// Seconds a timed-out script gets to run its error handlers before the
// timeout error is raised at every safepoint (see interrupt).
constexpr double kTimeoutGrace = 1.0;

std::string full_name(const Instance& inst) {
    // The DataModel itself is left out: a script in Workspace is
    // "Workspace.Script", as in the reference engine.
    std::vector<const Instance*> chain;
    for (const Instance* i = &inst; i; i = i->parent()) {
        if (i->parent() == nullptr && i->is_a("DataModel") && i != &inst) break;
        chain.push_back(i);
    }
    std::string out;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (!out.empty()) out += '.';
        out += (*it)->name();
    }
    return out;
}

ScriptVM::ScriptVM(std::shared_ptr<Instance> game, OutputSink sink, VMLimits limits)
    : game_(std::move(game)), sink_(std::move(sink)), limits_(limits), scheduler_(*this) {
    L_ = lua_newstate(&ScriptVM::allocate, this);
    if (!L_) throw std::bad_alloc();
    lua_Callbacks* cb = lua_callbacks(L_);
    cb->userdata = this;
    cb->interrupt = &ScriptVM::interrupt;
    cb->userthread = &ScriptVM::on_thread;

    luaL_openlibs(L_);
    install_globals();

    // Freeze every library and the globals table. Each script then gets its
    // own writable globals on top (see load), so scripts cannot change what
    // other scripts see except through _G and shared.
    luaL_sandbox(L_);

    // _G and shared are plain tables every script may write to. They are
    // added after the sandbox, which would otherwise freeze them too.
    lua_setreadonly(L_, LUA_GLOBALSINDEX, false);
    lua_newtable(L_);
    lua_setglobal(L_, "_G");
    lua_newtable(L_);
    lua_setglobal(L_, "shared");
    lua_setreadonly(L_, LUA_GLOBALSINDEX, true);
}

ScriptVM::~ScriptVM() {
    alive_.reset();  // handlers still on instances see this first
    for (Tracked& t : connections_) t.connection.disconnect();
    if (L_) lua_close(L_);
}

void ScriptVM::track(lua_State* L, Connection c) {
    // Drop the ones already disconnected so a script that connects and
    // disconnects in a loop does not grow this list.
    if (connections_.size() >= 64 && connections_.size() % 64 == 0)
        std::erase_if(connections_, [](const Tracked& t) { return !t.connection.connected(); });
    connections_.push_back({run_of(L), std::move(c)});
}

// Luau calls this when a thread is created (parent set) or freed (parent
// null). A new thread belongs to the same run as the thread that made it,
// which is how task.spawn and coroutine.create inherit their script.
void ScriptVM::on_thread(lua_State* parent, lua_State* L) {
    if (parent) lua_setthreaddata(L, lua_getthreaddata(parent));
}

ScriptVM::RunId ScriptVM::run_of(lua_State* L) {
    return static_cast<RunId>(reinterpret_cast<std::uintptr_t>(lua_getthreaddata(L)));
}

bool ScriptVM::run_stopped(lua_State* L) const {
    RunId run = run_of(L);
    return run != 0 && !runs_.count(run);
}

bool ScriptVM::has_run(const Instance* script) const {
    for (const auto& [run, owner] : runs_)
        if (owner == script) return true;
    return false;
}

void ScriptVM::stop_script(const Instance* script) {
    std::vector<RunId> stopped;
    for (auto it = runs_.begin(); it != runs_.end();) {
        if (it->second == script) {
            stopped.push_back(it->first);
            it = runs_.erase(it);
        } else {
            ++it;
        }
    }
    for (RunId run : stopped) {
        for (Tracked& t : connections_)
            if (t.run == run) t.connection.disconnect();
        scheduler_.drop_run(run);
    }
}

ScriptVM& ScriptVM::from(lua_State* L) {
    return *static_cast<ScriptVM*>(lua_callbacks(L)->userdata);
}

void ScriptVM::output(OutputKind kind, std::string_view text) const {
    if (sink_) sink_(kind, text);
}

void* ScriptVM::allocate(void* ud, void* ptr, size_t old_size, size_t new_size) {
    auto* vm = static_cast<ScriptVM*>(ud);
    if (new_size == 0) {
        std::free(ptr);
        vm->memory_used_ -= old_size;
        return nullptr;
    }
    // Refusing an allocation makes Luau raise "not enough memory" in the
    // script that asked, which is how the memory budget is enforced.
    size_t after = vm->memory_used_ - old_size + new_size;
    if (new_size > old_size && after > vm->limits_.memory_bytes) return nullptr;
    void* p = std::realloc(ptr, new_size);
    if (p) vm->memory_used_ = after;
    return p;
}

void ScriptVM::interrupt(lua_State* L, int gc) {
    if (gc >= 0) return;  // called from the collector: must not raise errors
    ScriptVM& vm = from(L);
    if (vm.deadline_ <= 0 || lua_clock() <= vm.deadline_) return;
    if (!vm.timed_out_) {
        // First time: raise a normal error, and give handlers a short grace
        // period to run (an xpcall handler or cleanup code is Luau too).
        vm.timed_out_ = true;
        vm.deadline_ = lua_clock() + kTimeoutGrace;
    }
    // After the grace period the error is raised at every safepoint until
    // the resume ends. A pcall can catch it, but the code around that pcall
    // hits its next safepoint at once, so the error unwinds through every
    // handler and the script cannot keep running by swallowing it.
    luaL_error(L, "Script timeout: exhausted allowed execution time");
}

void ScriptVM::begin_resume() {
    if (resume_depth_++ == 0 && limits_.timeout_seconds > 0)
        deadline_ = lua_clock() + limits_.timeout_seconds;
}

void ScriptVM::end_resume() {
    if (--resume_depth_ == 0) {
        deadline_ = 0;
        timed_out_ = false;
        // Zones a script left open (it yielded, or errored, between begin
        // and end) end with the resume, so they never swallow engine zones
        // opened later in the frame. Unverified: what the reference engine
        // does with a zone left open across a yield.
        while (script_zones_ > 0) profile_end();
    }
}

void ScriptVM::profile_begin(std::string_view label) {
    profile::Profiler::get().begin_zone(label.substr(0, kMaxZoneLabel));
    ++script_zones_;
}

void ScriptVM::profile_end() {
    if (script_zones_ == 0) return;  // nothing of the scripts' to close
    --script_zones_;
    profile::Profiler::get().end_zone();
}

void ScriptVM::install_globals() {
    register_types(L_);
    register_enums(L_);
    register_instance_api(L_);
    register_signals(L_);
    register_datastore_api(L_);
    register_remote_api(L_);
    register_sound_api(L_);
    register_lighting_api(L_);
    register_material_api(L_);
    register_humanoid_api(L_);
    register_run_service(L_);
    register_touch_events(L_);
    register_collision_groups(L_);
    register_collection_service(L_);
    register_animation_api(L_);
    register_globals(L_);
}

lua_State* ScriptVM::load(lua_State* L, std::string_view source, std::string_view chunk_name,
                          Instance* script) {
    lua_CompileOptions opts{};
    opts.optimizationLevel = 1;
    opts.debugLevel = 1;
    // Vector3 is Luau's native vector type, so Vector3.new compiles to the
    // same fast constructor as vector.create.
    opts.vectorLib = "Vector3";
    opts.vectorCtor = "new";
    opts.vectorType = "Vector3";
    size_t size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &opts, &size);

    // Each script runs in its own thread whose globals table is private and
    // falls back to the frozen shared globals (luaL_sandboxthread).
    lua_State* co = lua_newthread(L);
    luaL_sandboxthread(co);
    if (script) {
        push_instance(co, script);
        lua_setglobal(co, "script");
    }
    std::string chunk = "=" + std::string(chunk_name);
    int r = luau_load(co, chunk.c_str(), bytecode, size, 0);
    std::free(bytecode);
    if (r != 0) {
        lua_xmove(co, L, 1);  // the error message
        lua_remove(L, -2);    // the thread
        return nullptr;
    }
    return co;
}

bool ScriptVM::run_script(const std::shared_ptr<Instance>& script) {
    if (script->is_a("BaseScript") && !std::get<bool>(script->get("Enabled", Access::Engine)))
        return true;  // disabled scripts do not run
    std::string source = std::get<std::string>(script->get("Source", Access::Engine));
    lua_State* co = load(L_, source, full_name(*script), script.get());
    if (!co) {
        output(OutputKind::Error, lua_tostring(L_, -1));
        lua_pop(L_, 1);
        return false;
    }
    RunId run = next_run_++;
    runs_[run] = script.get();
    lua_setthreaddata(co, reinterpret_cast<void*>(static_cast<std::uintptr_t>(run)));
    int status = scheduler_.resume(co, nullptr, 0);
    lua_pop(L_, 1);  // the thread; the scheduler pins it if it is waiting
    return status == LUA_OK || status == LUA_YIELD;
}

bool ScriptVM::run_source(std::string_view source, std::string_view chunk_name) {
    lua_State* co = load(L_, source, chunk_name, nullptr);
    if (!co) {
        output(OutputKind::Error, lua_tostring(L_, -1));
        lua_pop(L_, 1);
        return false;
    }
    int status = scheduler_.resume(co, nullptr, 0);
    lua_pop(L_, 1);
    return status == LUA_OK || status == LUA_YIELD;
}

}  // namespace goblocks::script
