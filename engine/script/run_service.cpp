// RunService: the frame events, BindToRenderStep, and the methods that say
// where a script runs. Behaviour follows the Creator Hub's RunService page,
// including its table of what IsClient, IsServer, IsStudio, IsEdit,
// IsRunning and IsRunMode return in each context. GoBlocks is always the
// editor, so IsStudio is true, and it has no Run mode yet, so IsRunMode is
// false.
#include "run_service.hpp"

#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <string>
#include <vector>

#include "animation_api.hpp"
#include "bindings.hpp"
#include "luau_util.hpp"
#include "script_vm.hpp"
#include "signals.hpp"

namespace goblocks::script {

struct RunServiceState {
    Signal<double> pre_render;
    Signal<double> pre_animation;
    Signal<double> pre_simulation;
    Signal<double, double> stepped;  // time, deltaTime
    Signal<double> post_simulation;
    struct Bound {
        std::string name;
        int priority;
        int fn_ref;  // lua_ref of the function
    };
    std::vector<Bound> render_steps;  // kept sorted by priority
};

namespace {

RunServiceState& state(ScriptVM& vm) {
    if (!vm.run_service_state()) vm.run_service_state() = std::make_shared<RunServiceState>();
    return *vm.run_service_state();
}

bool is_client(const ScriptVM& vm) { return vm.playing() && vm.side() != Side::Server; }
bool is_server(const ScriptVM& vm) {
    // The table: edit mode counts as the server, and so does a world that
    // plays both sides.
    return !vm.playing() || vm.side() != Side::Client;
}

int boolean(lua_State* L, bool b) {
    lua_pushboolean(L, b);
    return 1;
}
int m_is_client(lua_State* L) { return boolean(L, is_client(ScriptVM::from(L))); }
int m_is_server(lua_State* L) { return boolean(L, is_server(ScriptVM::from(L))); }
int m_is_studio(lua_State* L) { return boolean(L, true); }
int m_is_edit(lua_State* L) { return boolean(L, !ScriptVM::from(L).playing()); }
int m_is_running(lua_State* L) { return boolean(L, ScriptVM::from(L).playing()); }
int m_is_run_mode(lua_State* L) { return boolean(L, false); }

int m_bind_to_render_step(lua_State* L) {
    std::string name = luaL_checkstring(L, 2);
    int priority = luaL_checkinteger(L, 3);
    luaL_checktype(L, 4, LUA_TFUNCTION);
    ScriptVM& vm = ScriptVM::from(L);
    if (!is_client(vm)) luaL_error(L, "BindToRenderStep can only be called from the client");
    RunServiceState& s = state(vm);
    lua_pushvalue(L, 4);
    int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    // Same priority keeps binding order (stable insert after equals).
    auto at = std::upper_bound(s.render_steps.begin(), s.render_steps.end(), priority,
                               [](int p, const RunServiceState::Bound& b) { return p < b.priority; });
    s.render_steps.insert(at, {std::move(name), priority, ref});
    return 0;
}

int m_unbind_from_render_step(lua_State* L) {
    std::string name = luaL_checkstring(L, 2);
    RunServiceState& s = state(ScriptVM::from(L));
    // Removes the first binding with this name; the reference engine warns
    // about unknown names, we stay quiet.
    auto it = std::find_if(s.render_steps.begin(), s.render_steps.end(),
                           [&](const RunServiceState::Bound& b) { return b.name == name; });
    if (it != s.render_steps.end()) {
        lua_unref(L, it->fn_ref);
        s.render_steps.erase(it);
    }
    return 0;
}

const luaL_Reg kMethods[] = {{"IsClient", m_is_client},
                             {"IsServer", m_is_server},
                             {"IsStudio", m_is_studio},
                             {"IsEdit", m_is_edit},
                             {"IsRunning", m_is_running},
                             {"IsRunMode", m_is_run_mode},
                             {"BindToRenderStep", m_bind_to_render_step},
                             {"UnbindFromRenderStep", m_unbind_from_render_step},
                             {nullptr, nullptr}};

// The RunService instance keeps nothing alive here: the signals live as
// long as the VM, which outlives every script handle to them.
template <class... Args>
void add_event(lua_State* L, const char* name, Signal<Args...> RunServiceState::*member) {
    add_class_event(L, "RunService", name, [name, member](lua_State* L, const std::shared_ptr<Instance>&) {
        ScriptVM& vm = ScriptVM::from(L);
        state(vm);
        std::shared_ptr<RunServiceState> s = vm.run_service_state();
        push_signal(L, name, (*s).*member, s);
    });
}

}  // namespace

void fire_pre_render(ScriptVM& vm, double dt) {
    if (!is_client(vm)) return;
    RunServiceState& s = state(vm);
    // A copy: a bound function may bind or unbind others.
    std::vector<RunServiceState::Bound> steps = s.render_steps;
    lua_State* main = vm.state();
    for (const auto& b : steps) {
        lua_State* co = lua_newthread(main);
        int pin = lua_ref(main, -1);
        lua_pop(main, 1);
        lua_getref(co, b.fn_ref);
        lua_pushnumber(co, dt);
        vm.scheduler().resume(co, nullptr, 1);  // errors go to the output
        lua_unref(main, pin);
    }
    s.pre_render.fire(dt);
}

void fire_pre_simulation(ScriptVM& vm, double time, double dt) {
    RunServiceState& s = state(vm);
    s.pre_animation.fire(dt);
    step_animators(vm, dt);  // between PreAnimation and PreSimulation, as the frame order has it
    s.pre_simulation.fire(dt);
    s.stepped.fire(time, dt);
}

void fire_post_simulation(ScriptVM& vm, double dt) { state(vm).post_simulation.fire(dt); }

void register_run_service(lua_State* L) {
    add_class_methods(L, "RunService", kMethods);
    add_event(L, "PreRender", &RunServiceState::pre_render);
    add_event(L, "RenderStepped", &RunServiceState::pre_render);
    add_event(L, "PreAnimation", &RunServiceState::pre_animation);
    add_event(L, "PreSimulation", &RunServiceState::pre_simulation);
    add_event(L, "Stepped", &RunServiceState::stepped);
    add_event(L, "PostSimulation", &RunServiceState::post_simulation);
    add_event(L, "Heartbeat", &RunServiceState::post_simulation);
}

}  // namespace goblocks::script
