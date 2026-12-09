// Selection and ChangeHistoryService for Luau. The services are ordinary
// instances in the DataModel (game:GetService finds them); their methods and
// events reach the C++ Selection and the plugin's ChangeHistoryService
// through the plugin that owns the running VM.
//
// Plugin Security: the methods and events are registered only in plugin
// VMs (install_plugin_api), so a play-mode script cannot even find them.
// require_plugin() is a second check in case that ever changes.
#include <lua.h>
#include <lualib.h>

#include <string>
#include <vector>

#include "engine/plugins/plugin.hpp"
#include "engine/plugins/plugin_host.hpp"
#include "engine/script/bindings.hpp"
#include "engine/script/luau_util.hpp"
#include "engine/script/signals.hpp"
#include "plugin_api.hpp"

namespace goblocks {
namespace {

using namespace script;

Plugin& require_plugin(lua_State* L, const char* member) {
    Plugin* p = current_plugin(L);
    if (!p) luaL_error(L, "%s needs Plugin Security: only plugins may call it", member);
    return *p;
}

Selection& require_selection(lua_State* L, const char* member) {
    Selection* s = require_plugin(L, member).host().selection();
    if (!s) luaL_error(L, "%s: no place is open", member);
    return *s;
}

// Reads an array of instances, as Set, Add and Remove take.
std::vector<std::shared_ptr<Instance>> check_instance_list(lua_State* L, int idx) {
    luaL_checktype(L, idx, LUA_TTABLE);
    std::vector<std::shared_ptr<Instance>> out;
    int n = lua_objlen(L, idx);
    out.reserve(size_t(n));
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, idx, i);
        Instance* inst = to_instance(L, -1);
        if (!inst) luaL_error(L, "the selection list may only hold instances (item %d is a %s)", i, luaL_typename(L, -1));
        out.push_back(inst->shared_from_this());
        lua_pop(L, 1);
    }
    return out;
}

// ---------------------------------------------------------------- Selection

int sel_get(lua_State* L) {
    auto list = require_selection(L, "Selection:Get").get();
    lua_createtable(L, int(list.size()), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        push_instance(L, list[i].get());
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}
int sel_set(lua_State* L) {
    Selection& s = require_selection(L, "Selection:Set");
    auto list = check_instance_list(L, 2);
    // SelectionChanged handlers are C++ too (the editor's); guard them.
    guarded(L, [&] { s.set(list); });
    return 0;
}
int sel_add(lua_State* L) {
    Selection& s = require_selection(L, "Selection:Add");
    auto list = check_instance_list(L, 2);
    guarded(L, [&] { s.add(list); });
    return 0;
}
int sel_remove(lua_State* L) {
    Selection& s = require_selection(L, "Selection:Remove");
    auto list = check_instance_list(L, 2);
    guarded(L, [&] { s.remove(list); });
    return 0;
}
const luaL_Reg kSelectionMethods[] = {
    {"Get", sel_get}, {"Set", sel_set}, {"Add", sel_add}, {"Remove", sel_remove}, {nullptr, nullptr}};

// ---------------------------------------------------------------- ChangeHistoryService

ChangeHistoryService& chs(lua_State* L, const char* member) { return require_plugin(L, member).change_history(); }

int chs_set_waypoint(lua_State* L) {
    ChangeHistoryService& c = chs(L, "ChangeHistoryService:SetWaypoint");
    std::string name = luaL_checkstring(L, 2);
    guarded(L, [&] { c.set_waypoint(name); });
    return 0;
}
int chs_undo(lua_State* L) {
    ChangeHistoryService& c = chs(L, "ChangeHistoryService:Undo");
    guarded(L, [&] { c.undo(); });
    return 0;
}
int chs_redo(lua_State* L) {
    ChangeHistoryService& c = chs(L, "ChangeHistoryService:Redo");
    guarded(L, [&] { c.redo(); });
    return 0;
}
// GetCanUndo/GetCanRedo return false, or true and the waypoint name.
int push_can(lua_State* L, const std::optional<std::string>& name) {
    lua_pushboolean(L, name.has_value());
    if (!name) return 1;
    lua_pushlstring(L, name->data(), name->size());
    return 2;
}
int chs_get_can_undo(lua_State* L) { return push_can(L, chs(L, "ChangeHistoryService:GetCanUndo").get_can_undo()); }
int chs_get_can_redo(lua_State* L) { return push_can(L, chs(L, "ChangeHistoryService:GetCanRedo").get_can_redo()); }
int chs_reset(lua_State* L) {
    chs(L, "ChangeHistoryService:ResetWaypoints").reset_waypoints();
    return 0;
}
int chs_set_enabled(lua_State* L) {
    ChangeHistoryService& c = chs(L, "ChangeHistoryService:SetEnabled");
    c.set_enabled(lua_toboolean(L, 2));
    return 0;
}
int chs_try_begin(lua_State* L) {
    ChangeHistoryService& c = chs(L, "ChangeHistoryService:TryBeginRecording");
    std::string name = luaL_checkstring(L, 2);
    std::string display = luaL_optstring(L, 3, "");
    auto id = guarded(L, [&] { return c.try_begin_recording(name, display); });
    if (id) lua_pushlstring(L, id->data(), id->size());
    else lua_pushnil(L);
    return 1;
}
int chs_finish(lua_State* L) {
    ChangeHistoryService& c = chs(L, "ChangeHistoryService:FinishRecording");
    std::string id = luaL_checkstring(L, 2);
    const api::EnumInfo* e = Reflection::get().find_enum("FinishRecordingOperation");
    EnumValue op{};
    if (!e || !resolve_enum(L, 3, *e, op)) luaL_argerrorL(L, 3, "expected Enum.FinishRecordingOperation");
    // The optional third argument (final options) carries nothing GoBlocks
    // uses yet; it is accepted and ignored.
    auto kind = op.value == 0 ? FinishRecording::Cancel : op.value == 1 ? FinishRecording::Commit : FinishRecording::Append;
    bool ok = guarded(L, [&] { return c.finish_recording(id, kind); });
    if (!ok) luaL_error(L, "FinishRecording: no recording in progress with identifier \"%s\"", id.c_str());
    return 0;
}
int chs_is_recording(lua_State* L) {
    ChangeHistoryService& c = chs(L, "ChangeHistoryService:IsRecordingInProgress");
    std::string id = luaL_optstring(L, 2, "");
    lua_pushboolean(L, c.is_recording_in_progress(id));
    return 1;
}
const luaL_Reg kChangeHistoryMethods[] = {
    {"SetWaypoint", chs_set_waypoint},
    {"Undo", chs_undo},
    {"Redo", chs_redo},
    {"GetCanUndo", chs_get_can_undo},
    {"GetCanRedo", chs_get_can_redo},
    {"ResetWaypoints", chs_reset},
    {"SetEnabled", chs_set_enabled},
    {"TryBeginRecording", chs_try_begin},
    {"FinishRecording", chs_finish},
    {"IsRecordingInProgress", chs_is_recording},
    {nullptr, nullptr}};

History& require_history(lua_State* L, const char* member) {
    History* h = require_plugin(L, member).host().history();
    if (!h) luaL_error(L, "%s: no place is open", member);
    return *h;
}

}  // namespace

void install_service_api(lua_State* L) {
    add_class_methods(L, "Selection", kSelectionMethods);
    add_class_methods(L, "ChangeHistoryService", kChangeHistoryMethods);

    // The C++ objects behind these events belong to the open place. Plugins
    // restart when the place changes (PluginHost::attach_place), so a VM
    // never outlives them and no keep-alive is needed.
    add_class_event(L, "Selection", "SelectionChanged", [](lua_State* L, const std::shared_ptr<Instance>&) {
        push_signal(L, "SelectionChanged", require_selection(L, "Selection.SelectionChanged").selection_changed(),
                    nullptr);
    });
    add_class_event(L, "ChangeHistoryService", "OnUndo", [](lua_State* L, const std::shared_ptr<Instance>&) {
        push_signal(L, "OnUndo", require_history(L, "ChangeHistoryService.OnUndo").undone(), nullptr);
    });
    add_class_event(L, "ChangeHistoryService", "OnRedo", [](lua_State* L, const std::shared_ptr<Instance>&) {
        push_signal(L, "OnRedo", require_history(L, "ChangeHistoryService.OnRedo").redone(), nullptr);
    });
    add_class_event(L, "ChangeHistoryService", "OnRecordingStarted", [](lua_State* L, const std::shared_ptr<Instance>&) {
        push_signal(L, "OnRecordingStarted",
                    require_history(L, "ChangeHistoryService.OnRecordingStarted").recording_started(), nullptr);
    });
    add_class_event(L, "ChangeHistoryService", "OnRecordingFinished", [](lua_State* L, const std::shared_ptr<Instance>&) {
        // A custom adapter: the operation becomes an EnumItem, and the
        // final-options dictionary the reference engine passes last is nil.
        History& h = require_history(L, "ChangeHistoryService.OnRecordingFinished");
        ConnectFn connect = [&h](EventHandler handler) {
            return h.recording_finished().connect(
                [handler](const std::string& name, const std::string& display, const std::string& id, FinishRecording op) {
                    handler([=](lua_State* L) {
                        lua_pushlstring(L, name.data(), name.size());
                        lua_pushlstring(L, display.data(), display.size());
                        lua_pushlstring(L, id.data(), id.size());
                        push_enum_item(L, "FinishRecordingOperation", int32_t(op == FinishRecording::Cancel ? 0
                                                                              : op == FinishRecording::Commit ? 1
                                                                                                              : 2));
                        lua_pushnil(L);
                        return 5;
                    });
                });
        };
        push_signal(L, "OnRecordingFinished", std::move(connect), nullptr);
    });
}

}  // namespace goblocks
