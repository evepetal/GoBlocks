// ContextActionService: named actions bound to keys, buttons and input
// types, called before UserInputService's events, highest priority first.
// Follows the Creator Hub pages for ContextActionService and the
// ContextActionPriority and ContextActionResult enums.
//
// GoBlocks has no touch screen, so no action makes an on-screen button:
// GetButton returns nil and the button setters do nothing.
#include <lua.h>
#include <lualib.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "engine/script/bindings.hpp"
#include "engine/script/script_vm.hpp"
#include "host_registry.hpp"

namespace goblocks::input {

namespace {

constexpr int32_t kDefaultPriority = 2000;  // Enum.ContextActionPriority.Medium

using Action = InputHost::Action;

Action* find(InputHost& h, std::string_view name) {
    for (Action& a : h.actions())
        if (a.name == name) return &a;
    return nullptr;
}

// Stores fn (or nil) as the function of action `name`.
void set_function(lua_State* L, const char* name, int fn_idx) {
    lua_getfield(L, LUA_REGISTRYINDEX, kActionFunctions);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, kActionFunctions);
    }
    if (fn_idx) lua_pushvalue(L, fn_idx);
    else lua_pushnil(L);
    lua_setfield(L, -2, name);
    lua_pop(L, 1);
}

void unbind(lua_State* L, InputHost& h, std::string_view name) {
    Action* a = find(h, name);
    if (!a) return;
    Action gone = *a;
    h.actions().erase(h.actions().begin() + (a - h.actions().data()));
    // Cancel after it is out of the list, so its handler cannot see it bound.
    // The function is still stored for that last call.
    h.cancel_action(gone);
    set_function(L, gone.name.c_str(), 0);
}

// The shared body of BindAction and BindActionAtPriority: name at 2,
// function at 3, the inputs from `first_input` on.
int bind(lua_State* L, int32_t priority, int first_input) {
    InputHost& h = host_of(L);
    const char* name = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    Action a;
    a.name = name;
    a.priority = priority;
    a.run = script::ScriptVM::run_of(L);
    for (int i = first_input; i <= lua_gettop(L); ++i) {
        const EnumValue* e = script::to_enum_item(L, i);
        bool key = e && e->enum_name && std::strcmp(e->enum_name, "KeyCode") == 0;
        bool type = e && e->enum_name && std::strcmp(e->enum_name, "UserInputType") == 0;
        if (!key && !type) luaL_typeerrorL(L, i, "Enum.KeyCode or Enum.UserInputType");
        a.inputs.push_back({key, e->value});
    }
    // Binding a name again replaces the old binding.
    unbind(L, h, name);
    a.order = h.next_order();
    set_function(L, name, 3);
    h.actions().push_back(std::move(a));
    return 0;
}

int m_bind_action(lua_State* L) { return bind(L, kDefaultPriority, 5); }
int m_bind_action_at_priority(lua_State* L) {
    return bind(L, static_cast<int32_t>(luaL_checkinteger(L, 5)), 6);
}
int m_unbind_action(lua_State* L) {
    unbind(L, host_of(L), luaL_checkstring(L, 2));
    return 0;
}
int m_unbind_all_actions(lua_State* L) {
    InputHost& h = host_of(L);
    while (!h.actions().empty()) {
        std::string name = h.actions().back().name;
        unbind(L, h, name);
    }
    return 0;
}

// The info table GetBoundActionInfo returns for one action.
void push_info(lua_State* L, InputHost& h, const Action& a) {
    lua_createtable(L, 0, 4);
    lua_createtable(L, int(a.inputs.size()), 0);
    for (size_t i = 0; i < a.inputs.size(); ++i) {
        script::push_enum_item(L, a.inputs[i].first ? "KeyCode" : "UserInputType", a.inputs[i].second);
        lua_rawseti(L, -2, int(i + 1));
    }
    lua_setfield(L, -2, "inputTypes");
    lua_pushnumber(L, a.priority);
    lua_setfield(L, -2, "priorityLevel");
    // Position in the stack, 1 for the first bound.
    int pos = 1;
    for (const Action& other : h.actions()) pos += other.order < a.order;
    lua_pushnumber(L, pos);
    lua_setfield(L, -2, "stackOrder");
    lua_pushboolean(L, false);
    lua_setfield(L, -2, "createTouchButton");
}
int m_get_bound_action_info(lua_State* L) {
    InputHost& h = host_of(L);
    if (Action* a = find(h, luaL_checkstring(L, 2))) push_info(L, h, *a);
    else lua_newtable(L);
    return 1;
}
int m_get_all_bound_action_info(lua_State* L) {
    InputHost& h = host_of(L);
    lua_newtable(L);
    for (const Action& a : h.actions()) {
        push_info(L, h, a);
        lua_setfield(L, -2, a.name.c_str());
    }
    return 1;
}
int m_get_button(lua_State* L) {
    lua_pushnil(L);  // no touch buttons
    return 1;
}
int m_touch_button_setter(lua_State*) { return 0; }

const luaL_Reg kMethods[] = {
    {"BindAction", m_bind_action},
    {"BindActionAtPriority", m_bind_action_at_priority},
    {"UnbindAction", m_unbind_action},
    {"UnbindAllActions", m_unbind_all_actions},
    {"GetBoundActionInfo", m_get_bound_action_info},
    {"GetAllBoundActionInfo", m_get_all_bound_action_info},
    {"GetButton", m_get_button},
    {"SetTitle", m_touch_button_setter},
    {"SetDescription", m_touch_button_setter},
    {"SetImage", m_touch_button_setter},
    {"SetPosition", m_touch_button_setter},
    {nullptr, nullptr}};

}  // namespace

void register_context_actions(lua_State* L) { script::add_class_methods(L, "ContextActionService", kMethods); }

bool InputHost::call_action(const Action& a, int32_t state, const std::shared_ptr<Instance>& object) {
    script::ScriptVM* v = vm();
    if (!v) return true;
    lua_State* M = v->state();
    lua_State* co = lua_newthread(M);
    // The handler runs as part of the script that bound it, so stopping
    // that script stops the handler too.
    lua_setthreaddata(co, reinterpret_cast<void*>(static_cast<std::uintptr_t>(a.run)));
    lua_getfield(M, LUA_REGISTRYINDEX, kActionFunctions);
    if (v->run_stopped(co) || !lua_istable(M, -1)) {
        lua_pop(M, 2);
        return true;  // a stopped script's action lets input through
    }
    lua_getfield(M, -1, a.name.c_str());
    lua_remove(M, -2);
    if (!lua_isfunction(M, -1)) {
        lua_pop(M, 2);
        return true;
    }
    lua_xmove(M, co, 1);
    lua_pushlstring(co, a.name.data(), a.name.size());
    script::push_enum_item(co, "UserInputState", state);
    script::push_instance(co, object.get());
    // Pass lets the next action see the input; anything else, nil
    // included, sinks it. A handler that yields has not passed.
    auto passed = std::make_shared<bool>(false);
    v->scheduler().on_finish(co, [passed](lua_State* t, int status) {
        if (status != LUA_OK || lua_gettop(t) < 1) return;
        const EnumValue* e = script::to_enum_item(t, 1);
        *passed = e && e->enum_name && std::strcmp(e->enum_name, "ContextActionResult") == 0 && e->value == 1;
    });
    v->scheduler().resume(co, nullptr, 3);
    lua_pop(M, 1);
    return *passed;
}

void InputHost::cancel_action(const Action& a) {
    // Only inputs that are held right now (Begin) are cancelled.
    auto held = objects_;
    for (auto& [key, obj] : held) {
        Value s = obj->get("UserInputState", Access::Engine);
        const EnumValue* e = std::get_if<EnumValue>(&s);
        if (e && e->value == input_state::Begin && matches(a, *obj)) call_action(a, input_state::Cancel, obj);
    }
}

}  // namespace goblocks::input
