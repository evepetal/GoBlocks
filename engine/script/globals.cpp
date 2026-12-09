// The script globals that are not data types or Instance: print and warn,
// typeof, the clocks, the task library and its legacy forms, require, and
// game/workspace. api/globals.gbapi lists every global name; the test
// tests/test_script.cpp checks that each one listed as engine-provided
// exists here (or is on its short "not yet" list).
#include <lua.h>
#include <lualib.h>

#include <chrono>
#include <string>

#include "bindings.hpp"
#include "luau_util.hpp"
#include "script_vm.hpp"

#ifndef GOBLOCKS_VERSION
#define GOBLOCKS_VERSION "0.0.0"
#endif

namespace goblocks::script {
namespace {

// ---- output

std::string join_args(lua_State* L) {
    std::string out;
    for (int i = 1, n = lua_gettop(L); i <= n; ++i) {
        if (i > 1) out += ' ';
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);  // honours __tostring
        out.append(s, len);
        lua_pop(L, 1);
    }
    return out;
}

int g_print(lua_State* L) {
    ScriptVM::from(L).output(OutputKind::Print, join_args(L));
    return 0;
}
int g_warn(lua_State* L) {
    ScriptVM::from(L).output(OutputKind::Warning, join_args(L));
    return 0;
}
int g_printidentity(lua_State* L) {
    // Scripts in GoBlocks all run with the same rights; 2 is the number
    // ordinary game scripts report in the reference engine.
    std::string prefix = lua_isnoneornil(L, 1) ? "Current identity is" : luaL_checkstring(L, 1);
    ScriptVM::from(L).output(OutputKind::Print, prefix + " 2");
    return 0;
}

// ---- types and clocks

int g_typeof(lua_State* L) {
    luaL_checkany(L, 1);
    // Vector3 is the native vector type, which Luau itself calls "vector".
    lua_pushstring(L, lua_type(L, 1) == LUA_TVECTOR ? "Vector3" : luaL_typename(L, 1));
    return 1;
}

double seconds_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}
const auto kProcessStart = std::chrono::steady_clock::now();

int g_tick(lua_State* L) {
    lua_pushnumber(L, std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count());
    return 1;
}
int g_time(lua_State* L) {
    lua_pushnumber(L, ScriptVM::from(L).scheduler().now());
    return 1;
}
int g_elapsed_time(lua_State* L) {
    lua_pushnumber(L, seconds_since(kProcessStart));
    return 1;
}
int g_version(lua_State* L) {
    lua_pushstring(L, GOBLOCKS_VERSION);
    return 1;
}
int g_collectgarbage(lua_State* L) {
    const char* opt = luaL_optstring(L, 1, "collect");
    if (std::string_view(opt) != "count") luaL_error(L, "collectgarbage must be called with 'count'; use gcinfo() instead");
    lua_pushnumber(L, lua_gc(L, LUA_GCCOUNT, 0) + lua_gc(L, LUA_GCCOUNTB, 0) / 1024.0);
    return 1;
}

// ---- task library

// task.spawn and friends accept a function or a thread, then its arguments.
// Leaves the thread on top of L and returns it with the arguments moved onto
// its stack.
lua_State* prepare_thread(lua_State* L, int fn_index, int& nargs) {
    int top = lua_gettop(L);
    nargs = top - fn_index;
    lua_State* co;
    if (lua_isfunction(L, fn_index)) {
        co = lua_newthread(L);
        lua_pushvalue(L, fn_index);
        lua_xmove(L, co, 1);
    } else if (lua_isthread(L, fn_index)) {
        co = lua_tothread(L, fn_index);
        lua_pushvalue(L, fn_index);
    } else {
        luaL_typeerrorL(L, fn_index, "function or thread");
    }
    for (int i = fn_index + 1; i <= top; ++i) lua_pushvalue(L, i);
    lua_xmove(L, co, nargs);
    return co;
}

int t_spawn(lua_State* L) {
    int nargs = 0;
    lua_State* co = prepare_thread(L, 1, nargs);
    ScriptVM::from(L).scheduler().resume(co, L, nargs);
    return 1;
}
int t_defer(lua_State* L) {
    int nargs = 0;
    lua_State* co = prepare_thread(L, 1, nargs);
    ScriptVM::from(L).scheduler().defer(co, nargs);
    return 1;
}
int t_delay(lua_State* L) {
    double seconds = luaL_optnumber(L, 1, 0);
    int nargs = 0;
    lua_State* co = prepare_thread(L, 2, nargs);
    ScriptVM::from(L).scheduler().delay(co, nargs, seconds);
    return 1;
}
int t_wait(lua_State* L) {
    double seconds = luaL_optnumber(L, 1, 0);
    if (!lua_isyieldable(L)) luaL_error(L, "attempt to yield across metamethod/C-call boundary");
    ScriptVM::from(L).scheduler().wait(L, seconds);
    return lua_yield(L, 0);
}
int t_cancel(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTHREAD);
    if (!ScriptVM::from(L).scheduler().cancel(lua_tothread(L, 1)))
        luaL_error(L, "cannot cancel thread");
    return 0;
}
// Parallel Luau needs Actors, which GoBlocks does not have yet; outside an
// Actor these change nothing, so scripts that call them still run.
int t_noop(lua_State*) { return 0; }

// ---- legacy globals

// wait(t) is task.wait with a 1/30 s minimum; it returns the time waited and
// elapsedTime().
int legacy_wait_cont(lua_State* L, int) {
    lua_pushnumber(L, seconds_since(kProcessStart));
    return 2;
}
int legacy_wait(lua_State* L) {
    double seconds = luaL_optnumber(L, 1, 0);
    if (seconds < 1.0 / 30) seconds = 1.0 / 30;
    if (!lua_isyieldable(L)) luaL_error(L, "attempt to yield across metamethod/C-call boundary");
    ScriptVM::from(L).scheduler().wait(L, seconds);
    return lua_yield(L, 0);
}
int legacy_spawn(lua_State* L) {
    int nargs = 0;
    lua_State* co = prepare_thread(L, 1, nargs);
    ScriptVM::from(L).scheduler().defer(co, nargs);
    return 0;
}
int legacy_delay(lua_State* L) {
    double seconds = luaL_optnumber(L, 1, 0);
    int nargs = 0;
    lua_State* co = prepare_thread(L, 2, nargs);
    ScriptVM::from(L).scheduler().delay(co, nargs, seconds);
    return 0;
}

// ---- require

// Registry key of the module table: Instance* -> {status, value, module, thread}.
const char* const kModules = "goblocks.modules";

void push_module_entry(lua_State* L, Instance* m) {
    lua_getfield(L, LUA_REGISTRYINDEX, kModules);
    lua_pushlightuserdata(L, m);
    lua_rawget(L, -2);
    lua_remove(L, -2);
}

// Records a module's result in its entry when its thread finishes. A
// module must return exactly one value.
//
// A module's code belongs to the script that required it first: its
// threads and connections stop when that script stops, as forum reports of
// the reference engine describe. If that happens while the module is still
// loading (it yielded), the load can never finish, so it counts as failed
// (kRunStopped) and every other script waiting on it gets the usual
// loading error instead of waiting forever. Unverified: what the reference
// engine does in this case.
void record_module(lua_State* L, Instance* m, lua_State* co, int status) {
    if (status == TaskScheduler::kRunStopped)
        ScriptVM::from(L).output(OutputKind::Warning,
                                 "Module " + full_name(*m) +
                                     " stopped loading because the script that required it first was stopped");
    bool ok = status == LUA_OK && lua_gettop(co) == 1;
    push_module_entry(L, m);
    if (ok) {
        lua_xmove(co, L, 1);
        lua_setfield(L, -2, "value");
    }
    lua_pushstring(L, ok ? "done" : status != LUA_OK ? "error" : "badreturn");
    lua_setfield(L, -2, "status");
    lua_pushnil(L);
    lua_setfield(L, -2, "thread");
    lua_pop(L, 1);
}

// Pushes the module's value, or raises the error its status calls for.
int module_result(lua_State* L, Instance* m) {
    push_module_entry(L, m);
    lua_getfield(L, -1, "status");
    std::string status = lua_tostring(L, -1);
    lua_pop(L, 1);
    if (status == "error") luaL_error(L, "Requested module experienced an error while loading");
    if (status == "badreturn") luaL_error(L, "Module code did not return exactly one value");
    lua_getfield(L, -1, "value");
    return 1;
}

int require_cont(lua_State* L, int) {
    // Resumed once the module finished; the module is the first argument.
    return module_result(L, to_instance(L, 1));
}

// Makes L wait for module m's thread to finish, then return its result.
int wait_for_module(lua_State* L, lua_State* module_thread) {
    if (!lua_isyieldable(L))
        luaL_error(L, "attempt to require a module that yields from a context that cannot yield");
    ScriptVM& vm = ScriptVM::from(L);
    lua_pushthread(L);
    int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    vm.scheduler().on_finish(module_thread, [&vm, ref](lua_State*, int) {
        lua_State* main = vm.state();
        lua_getref(main, ref);
        lua_State* waiter = lua_tothread(main, -1);
        lua_pop(main, 1);
        lua_unref(main, ref);
        // A waiter whose own script was stopped meanwhile stays stopped.
        if (!vm.run_stopped(waiter)) vm.scheduler().resume(waiter, nullptr, 0);
    });
    return lua_yield(L, 0);
}

int g_require(lua_State* L) {
    Instance* m = to_instance(L, 1);
    if (!m || !m->is_a("ModuleScript")) luaL_error(L, "Attempted to call require with invalid argument(s).");
    lua_settop(L, 1);  // require_cont finds the module at index 1
    ScriptVM& vm = ScriptVM::from(L);

    push_module_entry(L, m);
    if (!lua_isnil(L, -1)) {
        lua_getfield(L, -1, "thread");
        lua_State* loading = lua_tothread(L, -1);
        lua_pop(L, 2);
        if (!loading) return module_result(L, m);
        // Still loading. If its thread is running, this require came from
        // inside it (A requires B requires A).
        int s = lua_costatus(L, loading);
        if (s == LUA_CORUN || s == LUA_CONOR) luaL_error(L, "Recursive require detected");
        return wait_for_module(L, loading);
    }
    lua_pop(L, 1);

    std::string source = guarded(L, [&] { return std::get<std::string>(m->get("Source", Access::Engine)); });
    lua_State* co = vm.load(L, source, full_name(*m), m);
    if (!co) lua_error(L);  // compile error message is on top

    // Record the module as loading before it runs, so a recursive require
    // can see it.
    lua_getfield(L, LUA_REGISTRYINDEX, kModules);
    lua_pushlightuserdata(L, m);
    lua_createtable(L, 0, 4);
    lua_pushstring(L, "loading");
    lua_setfield(L, -2, "status");
    lua_pushvalue(L, -4);  // the thread
    lua_setfield(L, -2, "thread");
    lua_pushvalue(L, 1);   // keeps the ModuleScript alive while cached
    lua_setfield(L, -2, "module");
    lua_rawset(L, -3);
    lua_pop(L, 2);  // module table, thread (the entry keeps it alive)

    vm.scheduler().on_finish(co, [&vm, m](lua_State* done, int status) { record_module(vm.state(), m, done, status); });
    if (vm.scheduler().resume(co, L, 0) == LUA_YIELD) return wait_for_module(L, co);
    return module_result(L, m);
}

// ---- debug library additions

int d_noop(lua_State*) { return 0; }

// debug.profilebegin(label) and debug.profileend(): see ScriptVM::profile_begin.
int d_profilebegin(lua_State* L) {
    size_t len = 0;
    const char* label = luaL_checklstring(L, 1, &len);
    ScriptVM::from(L).profile_begin(std::string_view(label, len));
    return 0;
}
int d_profileend(lua_State* L) {
    ScriptVM::from(L).profile_end();
    return 0;
}
int d_getmemorycategory(lua_State* L) {
    lua_pushstring(L, "default");
    return 1;
}

void set_function(lua_State* L, const char* name, lua_CFunction f, lua_Continuation cont = nullptr) {
    lua_pushcclosurek(L, f, name, 0, cont);
    lua_setglobal(L, name);
}

}  // namespace

void register_globals(lua_State* L) {
    ScriptVM& vm = ScriptVM::from(L);

    set_function(L, "print", g_print);
    set_function(L, "warn", g_warn);
    set_function(L, "printidentity", g_printidentity);
    set_function(L, "typeof", g_typeof);
    set_function(L, "tick", g_tick);
    set_function(L, "time", g_time);
    set_function(L, "elapsedTime", g_elapsed_time);
    set_function(L, "version", g_version);
    set_function(L, "collectgarbage", g_collectgarbage);
    set_function(L, "require", g_require, require_cont);
    set_function(L, "wait", legacy_wait, legacy_wait_cont);
    set_function(L, "spawn", legacy_spawn);
    set_function(L, "delay", legacy_delay);
    lua_getglobal(L, "pcall");
    lua_setglobal(L, "ypcall");  // pcall can already yield in Luau

    static const luaL_Reg task[] = {
        {"spawn", t_spawn}, {"defer", t_defer}, {"delay", t_delay}, {"wait", t_wait},
        {"cancel", t_cancel}, {"desynchronize", t_noop}, {"synchronize", t_noop}, {nullptr, nullptr}};
    push_library(L, task);
    lua_setglobal(L, "task");  // luaL_sandbox freezes it with the other libraries

    lua_getglobal(L, "debug");
    static const luaL_Reg debug_extra[] = {
        {"profilebegin", d_profilebegin}, {"profileend", d_profileend}, {"setmemorycategory", d_noop},
        {"resetmemorycategory", d_noop}, {"getmemorycategory", d_getmemorycategory}, {nullptr, nullptr}};
    for (const luaL_Reg* r = debug_extra; r->name; ++r) {
        lua_pushcfunction(L, r->func, r->name);
        lua_setfield(L, -2, r->name);
    }
    lua_pop(L, 1);

    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kModules);

    push_instance(L, vm.game().get());
    lua_setglobal(L, "game");
    Instance* workspace = nullptr;
    for (const auto& c : vm.game()->children())
        if (c->is_a("Workspace")) workspace = c.get();
    push_instance(L, workspace);
    lua_setglobal(L, "workspace");
    push_instance(L, workspace);
    lua_setglobal(L, "Workspace");  // older scripts use the capitalised name

    register_luau_methods(L);
}

}  // namespace goblocks::script
