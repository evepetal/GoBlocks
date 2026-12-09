// The Luau face of a plugin: the `plugin` global and the PluginToolbar,
// PluginToolbarButton and PluginAction objects it hands out. Each is a thin
// userdata over the C++ object in engine/plugins/plugin.hpp; all behaviour
// lives there.
//
// The objects are raw pointers on purpose. A plugin's ScriptVM is destroyed
// before its Plugin (PluginHost::stop calls the runner first), so a script
// can never hold one of these past the object's life.
#pragma once

struct lua_State;

namespace goblocks {

class Plugin;

namespace script {
class ScriptVM;
}

// Registers the plugin types in `vm` and sets the `plugin` global to
// `plugin`. Call once, right after creating the plugin's VM.
void install_plugin_api(script::ScriptVM& vm, Plugin& plugin);

// Adds the Selection and ChangeHistoryService methods and events
// (services_api.cpp). Called by install_plugin_api.
void install_service_api(lua_State* L);

// The plugin whose VM `L` belongs to, or null for a VM that is not a
// plugin's (play mode, the command bar). Bindings that need Plugin Security
// use this as the permission check.
Plugin* current_plugin(lua_State* L);

}  // namespace goblocks
