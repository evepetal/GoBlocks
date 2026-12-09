// The `plugin` global and the objects it makes, for Luau. See plugin_api.hpp.
#include "plugin_api.hpp"

#include <lua.h>
#include <lualib.h>

#include <cmath>
#include <string>
#include <string_view>

#include "engine/plugins/plugin.hpp"
#include "engine/plugins/plugin_host.hpp"
#include "engine/script/luau_util.hpp"
#include "engine/script/signals.hpp"
#include "engine/script/types/types.hpp"
#include "engine/script/script_vm.hpp"

namespace goblocks {
namespace {

using namespace script;

// Tags after the engine's own, so a tag added in engine/script moves these
// along instead of colliding with them.
enum : int {
    kTagPlugin = kTagCount,
    kTagPluginToolbar,
    kTagPluginToolbarButton,
    kTagPluginAction,
    kTagPluginMouse,
};

// Registry key of the table that makes one C++ object always the same Luau
// value (so == and table keys work).
const char* const kObjectCache = "goblocks.plugin_objects";

struct Ref {
    void* p;
};

// Pushes the userdata for `p`, making it on first use.
void push_object(lua_State* L, void* p, int tag) {
    lua_getfield(L, LUA_REGISTRYINDEX, kObjectCache);
    lua_pushlightuserdata(L, p);
    lua_rawget(L, -2);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        push_udata(L, tag, Ref{p});
        lua_pushlightuserdata(L, p);
        lua_pushvalue(L, -2);
        lua_rawset(L, -4);
    }
    lua_remove(L, -2);
}

template <class T>
T& check(lua_State* L, int idx, int tag, const char* name) {
    return *static_cast<T*>(check_udata<Ref>(L, idx, tag, name).p);
}
Plugin& check_plugin(lua_State* L, int idx) { return check<Plugin>(L, idx, kTagPlugin, "Plugin"); }
PluginToolbar& check_toolbar(lua_State* L, int idx) {
    return check<PluginToolbar>(L, idx, kTagPluginToolbar, "PluginToolbar");
}
PluginToolbarButton& check_button(lua_State* L, int idx) {
    return check<PluginToolbarButton>(L, idx, kTagPluginToolbarButton, "PluginToolbarButton");
}
PluginMouse& check_mouse(lua_State* L, int idx) { return check<PluginMouse>(L, idx, kTagPluginMouse, "PluginMouse"); }
PluginAction& check_action(lua_State* L, int idx) { return check<PluginAction>(L, idx, kTagPluginAction, "PluginAction"); }

void push_string(lua_State* L, std::string_view s) { lua_pushlstring(L, s.data(), s.size()); }

std::string_view check_sv(lua_State* L, int idx) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, idx, &n);
    return {s, n};
}
std::string_view opt_sv(lua_State* L, int idx) {
    size_t n = 0;
    const char* s = luaL_optlstring(L, idx, "", &n);
    return {s, n};
}

// ---------------------------------------------------------------- settings

// Settings are JSON-shaped (settings.hpp). A table becomes an array when its
// keys are exactly 1..n, and a string-keyed table otherwise; mixed keys,
// functions, userdata and cycles are refused with an error, as the
// reference engine refuses values it cannot store.
SettingValue to_setting(lua_State* L, int idx, int depth) {
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx)) {
        case LUA_TNIL: return {};
        case LUA_TBOOLEAN: return SettingValue(bool(lua_toboolean(L, idx)));
        case LUA_TNUMBER: {
            double d = lua_tonumber(L, idx);
            if (!std::isfinite(d)) luaL_error(L, "plugin settings cannot store inf or nan");
            return SettingValue(d);
        }
        case LUA_TSTRING: {
            size_t n = 0;
            const char* s = lua_tolstring(L, idx, &n);
            return SettingValue(std::string(s, n));
        }
        case LUA_TTABLE: break;
        default: luaL_error(L, "plugin settings cannot store a %s", luaL_typename(L, idx));
    }
    // The same limit the settings file reader has (and it stops cycles).
    if (depth >= 64) luaL_error(L, "plugin setting is nested too deeply");
    int len = lua_objlen(L, idx);
    int count = 0;
    bool string_keys = true;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        ++count;
        if (lua_type(L, -2) != LUA_TSTRING) string_keys = false;
        lua_pop(L, 1);
    }
    if (count == 0) return SettingValue(SettingArray{});
    if (count == len) {
        SettingArray a;
        a.reserve(size_t(len));
        for (int i = 1; i <= len; ++i) {
            lua_rawgeti(L, idx, i);
            a.push_back(to_setting(L, -1, depth + 1));
            lua_pop(L, 1);
        }
        return SettingValue(std::move(a));
    }
    if (!string_keys) luaL_error(L, "plugin setting tables must be arrays or have only string keys");
    SettingTable t;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        size_t n = 0;
        const char* k = lua_tolstring(L, -2, &n);  // a string key: no conversion happens
        t[std::string(k, n)] = to_setting(L, -1, depth + 1);
        lua_pop(L, 1);
    }
    return SettingValue(std::move(t));
}

void push_setting(lua_State* L, const SettingValue& v) {
    lua_checkstack(L, 4);
    std::visit(
        [&](const auto& x) {
            using T = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<T, std::monostate>) lua_pushnil(L);
            else if constexpr (std::is_same_v<T, bool>) lua_pushboolean(L, x);
            else if constexpr (std::is_same_v<T, double>) lua_pushnumber(L, x);
            else if constexpr (std::is_same_v<T, std::string>) push_string(L, x);
            else if constexpr (std::is_same_v<T, std::shared_ptr<SettingArray>>) {
                lua_createtable(L, int(x->size()), 0);
                for (size_t i = 0; i < x->size(); ++i) {
                    push_setting(L, (*x)[i]);
                    lua_rawseti(L, -2, int(i + 1));
                }
            } else {
                lua_createtable(L, 0, int(x->size()));
                for (const auto& [k, val] : *x) {
                    push_setting(L, val);
                    lua_setfield(L, -2, k.c_str());
                }
            }
        },
        v.data);
}

// ---------------------------------------------------------------- shared members

[[noreturn]] void not_supported(lua_State* L, const char* what) {
    luaL_error(L, "%s is not supported by GoBlocks yet", what);
}

// IsA for the plugin objects: their own class name and Instance, which is
// what the reference engine reports for them.
int is_a(lua_State* L, const char* class_name) {
    std::string_view want = check_sv(L, 2);
    lua_pushboolean(L, want == class_name || want == "Instance");
    return 1;
}

// ---------------------------------------------------------------- Plugin

int plugin_create_toolbar(lua_State* L) {
    Plugin& p = check_plugin(L, 1);
    std::string_view name = check_sv(L, 2);
    PluginToolbar& t = guarded(L, [&]() -> PluginToolbar& { return p.create_toolbar(name); });
    push_object(L, &t, kTagPluginToolbar);
    return 1;
}
int plugin_create_action(lua_State* L) {
    Plugin& p = check_plugin(L, 1);
    std::string_view id = check_sv(L, 2), text = check_sv(L, 3), tip = check_sv(L, 4), icon = opt_sv(L, 5);
    bool allow = lua_isnoneornil(L, 6) ? true : lua_toboolean(L, 6);
    PluginAction& a = guarded(L, [&]() -> PluginAction& { return p.create_plugin_action(id, text, tip, icon, allow); });
    push_object(L, &a, kTagPluginAction);
    return 1;
}
int plugin_get_setting(lua_State* L) {
    Plugin& p = check_plugin(L, 1);
    push_setting(L, p.get_setting(check_sv(L, 2)));
    return 1;
}
int plugin_set_setting(lua_State* L) {
    Plugin& p = check_plugin(L, 1);
    std::string_view key = check_sv(L, 2);
    SettingValue v = to_setting(L, 3, 0);
    guarded(L, [&] { p.set_setting(key, std::move(v)); });
    return 0;
}
int plugin_activate(lua_State* L) {
    Plugin& p = check_plugin(L, 1);
    bool exclusive = lua_toboolean(L, 2);
    guarded(L, [&] { p.activate(exclusive); });
    return 0;
}
int plugin_deactivate(lua_State* L) {
    Plugin& p = check_plugin(L, 1);
    guarded(L, [&] { p.deactivate(); });
    return 0;
}
int plugin_is_activated(lua_State* L) {
    lua_pushboolean(L, check_plugin(L, 1).is_activated());
    return 1;
}
int plugin_is_activated_exclusive(lua_State* L) {
    Plugin& p = check_plugin(L, 1);
    lua_pushboolean(L, p.is_activated() && p.exclusive_mouse());
    return 1;
}
int plugin_is_a(lua_State* L) {
    check_plugin(L, 1);
    return is_a(L, "Plugin");
}
int plugin_get_full_name(lua_State* L) {
    push_string(L, check_plugin(L, 1).id());
    return 1;
}
int plugin_get_mouse(lua_State* L) {
    push_object(L, &check_plugin(L, 1).mouse(), kTagPluginMouse);
    return 1;
}
int plugin_create_dock_widget(lua_State* L) { not_supported(L, "Plugin:CreateDockWidgetPluginGui"); }
int plugin_create_menu(lua_State* L) { not_supported(L, "Plugin:CreatePluginMenu"); }

const luaL_Reg kPluginMethods[] = {
    {"CreateToolbar", plugin_create_toolbar},
    {"CreatePluginAction", plugin_create_action},
    {"GetSetting", plugin_get_setting},
    {"SetSetting", plugin_set_setting},
    {"Activate", plugin_activate},
    {"Deactivate", plugin_deactivate},
    {"IsActivated", plugin_is_activated},
    {"IsActivatedWithExclusiveMouse", plugin_is_activated_exclusive},
    {"IsA", plugin_is_a},
    {"GetFullName", plugin_get_full_name},
    {"GetMouse", plugin_get_mouse},
    {"CreateDockWidgetPluginGui", plugin_create_dock_widget},
    {"CreateDockWidgetPluginGuiAsync", plugin_create_dock_widget},
    {"CreatePluginMenu", plugin_create_menu},
    {nullptr, nullptr}};

int plugin_index(lua_State* L) {
    Plugin& p = check_plugin(L, 1);
    std::string_view key = check_sv(L, 2);
    if (key == "Name") push_string(L, p.id());
    else if (key == "ClassName") lua_pushstring(L, "Plugin");
    // No keep-alive: the Plugin outlives its VM (see plugin_api.hpp).
    else if (key == "Deactivation") push_signal(L, "Deactivation", p.deactivation(), nullptr);
    else if (key == "Unloading") push_signal(L, "Unloading", p.unloading(), nullptr);
    else if (!push_method(L, 1, key)) member_error(L, key, "Plugin");
    return 1;
}
int plugin_newindex(lua_State* L) {
    check_plugin(L, 1);
    luaL_error(L, "%s cannot be assigned to", luaL_checkstring(L, 2));
}
int plugin_tostring(lua_State* L) {
    push_string(L, check_plugin(L, 1).id());
    return 1;
}

// ---------------------------------------------------------------- PluginToolbar

int toolbar_create_button(lua_State* L) {
    PluginToolbar& t = check_toolbar(L, 1);
    std::string_view id = check_sv(L, 2), tip = opt_sv(L, 3), icon = opt_sv(L, 4), text = opt_sv(L, 5);
    PluginToolbarButton& b =
        guarded(L, [&]() -> PluginToolbarButton& { return t.create_button(id, tip, icon, text); });
    push_object(L, &b, kTagPluginToolbarButton);
    return 1;
}
int toolbar_is_a(lua_State* L) {
    check_toolbar(L, 1);
    return is_a(L, "PluginToolbar");
}
const luaL_Reg kToolbarMethods[] = {{"CreateButton", toolbar_create_button}, {"IsA", toolbar_is_a}, {nullptr, nullptr}};

int toolbar_index(lua_State* L) {
    PluginToolbar& t = check_toolbar(L, 1);
    std::string_view key = check_sv(L, 2);
    if (key == "Name") push_string(L, t.name());
    else if (key == "ClassName") lua_pushstring(L, "PluginToolbar");
    else if (!push_method(L, 1, key)) member_error(L, key, "PluginToolbar");
    return 1;
}
int toolbar_newindex(lua_State* L) {
    check_toolbar(L, 1);
    luaL_error(L, "%s cannot be assigned to", luaL_checkstring(L, 2));
}
int toolbar_tostring(lua_State* L) {
    push_string(L, check_toolbar(L, 1).name());
    return 1;
}

// ---------------------------------------------------------------- PluginToolbarButton

int button_set_active(lua_State* L) {
    PluginToolbarButton& b = check_button(L, 1);
    bool active = lua_toboolean(L, 2);
    guarded(L, [&] { b.set_active(active); });
    return 0;
}
int button_is_a(lua_State* L) {
    check_button(L, 1);
    return is_a(L, "PluginToolbarButton");
}
const luaL_Reg kButtonMethods[] = {{"SetActive", button_set_active}, {"IsA", button_is_a}, {nullptr, nullptr}};

int button_index(lua_State* L) {
    PluginToolbarButton& b = check_button(L, 1);
    std::string_view key = check_sv(L, 2);
    if (key == "Name") push_string(L, b.id());
    else if (key == "ClassName") lua_pushstring(L, "PluginToolbarButton");
    else if (key == "Enabled") lua_pushboolean(L, b.enabled());
    else if (key == "Icon") push_string(L, b.icon());
    else if (key == "ClickableWhenViewportHidden") lua_pushboolean(L, b.clickable_when_viewport_hidden());
    else if (key == "Click") push_signal(L, "Click", b.click(), nullptr);
    else if (!push_method(L, 1, key)) member_error(L, key, "PluginToolbarButton");
    return 1;
}
int button_newindex(lua_State* L) {
    PluginToolbarButton& b = check_button(L, 1);
    std::string_view key = check_sv(L, 2);
    // Setters only notify the host's ui_changed, whose handlers are the
    // editor's; guarded in case one throws.
    if (key == "Enabled") {
        bool v = lua_toboolean(L, 3);
        guarded(L, [&] { b.set_enabled(v); });
    } else if (key == "Icon") {
        std::string v(check_sv(L, 3));
        guarded(L, [&] { b.set_icon(std::move(v)); });
    } else if (key == "ClickableWhenViewportHidden") {
        bool v = lua_toboolean(L, 3);
        guarded(L, [&] { b.set_clickable_when_viewport_hidden(v); });
    } else {
        luaL_error(L, "%s cannot be assigned to", luaL_checkstring(L, 2));
    }
    return 0;
}
int button_tostring(lua_State* L) {
    push_string(L, check_button(L, 1).id());
    return 1;
}

// ---------------------------------------------------------------- PluginAction

int action_is_a(lua_State* L) {
    check_action(L, 1);
    return is_a(L, "PluginAction");
}
const luaL_Reg kActionMethods[] = {{"IsA", action_is_a}, {nullptr, nullptr}};

int action_index(lua_State* L) {
    PluginAction& a = check_action(L, 1);
    std::string_view key = check_sv(L, 2);
    if (key == "Name") push_string(L, a.action_id());
    else if (key == "ClassName") lua_pushstring(L, "PluginAction");
    else if (key == "ActionId") push_string(L, a.full_id());
    else if (key == "Text") push_string(L, a.text());
    else if (key == "StatusTip") push_string(L, a.status_tip());
    else if (key == "AllowBinding") lua_pushboolean(L, a.allow_binding());
    else if (key == "Enabled") lua_pushboolean(L, a.enabled());
    else if (key == "Triggered") push_signal(L, "Triggered", a.triggered(), nullptr);
    else if (!push_method(L, 1, key)) member_error(L, key, "PluginAction");
    return 1;
}
int action_newindex(lua_State* L) {
    PluginAction& a = check_action(L, 1);
    std::string_view key = check_sv(L, 2);
    if (key == "Enabled") {
        bool v = lua_toboolean(L, 3);
        guarded(L, [&] { a.set_enabled(v); });
    } else {
        luaL_error(L, "%s cannot be assigned to", luaL_checkstring(L, 2));
    }
    return 0;
}
int action_tostring(lua_State* L) {
    push_string(L, check_action(L, 1).action_id());
    return 1;
}

// ---------------------------------------------------------------- PluginMouse

int mouse_is_a(lua_State* L) {
    check_mouse(L, 1);
    std::string_view want = check_sv(L, 2);
    lua_pushboolean(L, want == "PluginMouse" || want == "Mouse" || want == "Instance");
    return 1;
}
const luaL_Reg kMouseMethods[] = {{"IsA", mouse_is_a}, {nullptr, nullptr}};

int mouse_index(lua_State* L) {
    PluginMouse& m = check_mouse(L, 1);
    std::string_view key = check_sv(L, 2);
    const MouseState& st = m.state();
    // Lower-case hit and target are the deprecated spellings old plugins use.
    if (key == "Hit" || key == "hit") push_cframe(L, st.hit);
    else if (key == "Target" || key == "target") push_instance(L, st.target.lock().get());
    else if (key == "X") lua_pushnumber(L, st.x);
    else if (key == "Y") lua_pushnumber(L, st.y);
    else if (key == "ViewSizeX") lua_pushnumber(L, st.view_size_x);
    else if (key == "ViewSizeY") lua_pushnumber(L, st.view_size_y);
    else if (key == "UnitRay") push_udata(L, kTagRay, Ray{st.ray_origin, st.ray_direction});
    else if (key == "Origin") push_cframe(L, st.origin);
    else if (key == "TargetSurface") push_enum_item(L, "NormalId", st.target_surface);
    else if (key == "TargetFilter") push_instance(L, m.target_filter().get());
    else if (key == "Icon") push_string(L, m.icon());
    else if (key == "Name") lua_pushstring(L, "PluginMouse");
    else if (key == "ClassName") lua_pushstring(L, "PluginMouse");
    // No keep-alive: the mouse belongs to the Plugin, which outlives its VM.
    else if (key == "Button1Down") push_signal(L, "Button1Down", m.button1_down(), nullptr);
    else if (key == "Button1Up") push_signal(L, "Button1Up", m.button1_up(), nullptr);
    else if (key == "Button2Down") push_signal(L, "Button2Down", m.button2_down(), nullptr);
    else if (key == "Button2Up") push_signal(L, "Button2Up", m.button2_up(), nullptr);
    else if (key == "Move") push_signal(L, "Move", m.move(), nullptr);
    else if (key == "WheelForward") push_signal(L, "WheelForward", m.wheel_forward(), nullptr);
    else if (key == "WheelBackward") push_signal(L, "WheelBackward", m.wheel_backward(), nullptr);
    else if (key == "Idle") push_signal(L, "Idle", m.idle(), nullptr);
    else if (key == "KeyDown" || key == "keyDown") push_signal(L, "KeyDown", m.key_down(), nullptr);
    else if (key == "KeyUp") push_signal(L, "KeyUp", m.key_up(), nullptr);
    else if (key == "DragEnter") not_supported(L, "PluginMouse.DragEnter");
    else if (!push_method(L, 1, key)) member_error(L, key, "PluginMouse");
    return 1;
}
int mouse_newindex(lua_State* L) {
    PluginMouse& m = check_mouse(L, 1);
    std::string_view key = check_sv(L, 2);
    if (key == "TargetFilter") {
        Instance* f = lua_isnil(L, 3) ? nullptr : &check_instance(L, 3);
        m.set_target_filter(f ? f->shared_from_this() : nullptr);
    } else if (key == "Icon") {
        m.set_icon(std::string(check_sv(L, 3)));
    } else {
        luaL_error(L, "%s cannot be assigned to", luaL_checkstring(L, 2));
    }
    return 0;
}
int mouse_tostring(lua_State* L) {
    check_mouse(L, 1);
    lua_pushstring(L, "PluginMouse");
    return 1;
}

}  // namespace

void install_plugin_api(ScriptVM& vm, Plugin& plugin) {
    lua_State* L = vm.state();
    // typeof() gives "Instance" for all of these, as scripts written for the
    // reference engine expect; ClassName and IsA tell them apart.
    static const luaL_Reg plugin_meta[] = {
        {"__index", plugin_index}, {"__newindex", plugin_newindex}, {"__tostring", plugin_tostring}, {nullptr, nullptr}};
    static const luaL_Reg toolbar_meta[] = {
        {"__index", toolbar_index}, {"__newindex", toolbar_newindex}, {"__tostring", toolbar_tostring}, {nullptr, nullptr}};
    static const luaL_Reg button_meta[] = {
        {"__index", button_index}, {"__newindex", button_newindex}, {"__tostring", button_tostring}, {nullptr, nullptr}};
    static const luaL_Reg action_meta[] = {
        {"__index", action_index}, {"__newindex", action_newindex}, {"__tostring", action_tostring}, {nullptr, nullptr}};
    define_type(L, kTagPlugin, "Instance", plugin_meta, kPluginMethods);
    define_type(L, kTagPluginToolbar, "Instance", toolbar_meta, kToolbarMethods);
    define_type(L, kTagPluginToolbarButton, "Instance", button_meta, kButtonMethods);
    define_type(L, kTagPluginAction, "Instance", action_meta, kActionMethods);
    static const luaL_Reg mouse_meta[] = {
        {"__index", mouse_index}, {"__newindex", mouse_newindex}, {"__tostring", mouse_tostring}, {nullptr, nullptr}};
    define_type(L, kTagPluginMouse, "Instance", mouse_meta, kMouseMethods);

    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kObjectCache);
    vm.set_context(&plugin);
    install_service_api(L);

    // The globals table is frozen by the sandbox; `plugin` is added the same
    // way ScriptVM adds _G, by unfreezing it for one write.
    lua_setreadonly(L, LUA_GLOBALSINDEX, false);
    push_object(L, &plugin, kTagPlugin);
    lua_setglobal(L, "plugin");
    lua_setreadonly(L, LUA_GLOBALSINDEX, true);
}

// Only plugin VMs set a context (see install_plugin_api), so a non-null
// context is always a Plugin.
Plugin* current_plugin(lua_State* L) { return static_cast<Plugin*>(ScriptVM::from(L).context()); }

}  // namespace goblocks
