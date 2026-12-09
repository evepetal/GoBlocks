// What one running plugin owns: the toolbars, buttons and actions it made,
// its settings, whether it is the active plugin, and its view of the undo
// history. This is the C++ side of the `plugin` global and of the
// PluginToolbar, PluginToolbarButton and PluginAction objects; the Luau
// binding wraps these classes and adds nothing but argument checking.
//
// The editor never draws anything from here directly in this module. The
// shell (editor/toolbar.cpp) walks PluginHost::plugins() each frame, shows
// every toolbar as a group in the Plugins ribbon tab, and calls press() or
// trigger() when the user clicks. That keeps engine/ free of UI code.
#pragma once

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "change_history.hpp"
#include "plugin_mouse.hpp"
#include "engine/core/signal.hpp"
#include "settings.hpp"

namespace goblocks {

class Plugin;
class PluginHost;

// A plugin did something the API refuses (duplicate button id, and so on).
// The Luau binding turns it into a script error.
struct PluginError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// PluginToolbarButton. Properties a plugin changes (Enabled, Icon, active
// state) tell the host so the shell can redraw.
class PluginToolbarButton {
public:
    const std::string& id() const { return id_; }
    const std::string& tooltip() const { return tooltip_; }
    const std::string& text() const { return text_; }
    // A Content string as the plugin gave it. Only local paths can ever
    // resolve (GoBlocks is offline); the shell shows a Lucide "puzzle" icon
    // for anything else, including "".
    const std::string& icon() const { return icon_; }
    bool enabled() const { return enabled_; }
    bool active() const { return active_; }  // SetActive: drawn as pressed
    bool clickable_when_viewport_hidden() const { return clickable_when_viewport_hidden_; }

    void set_icon(std::string icon);
    void set_enabled(bool enabled);
    void set_active(bool active);
    void set_clickable_when_viewport_hidden(bool clickable);

    // Click. Fired by press(), which the shell calls.
    Signal<>& click() { return click_; }
    // The user clicked the button. Does nothing while it is disabled.
    void press();

private:
    friend class PluginToolbar;
    PluginToolbarButton(Plugin& owner, std::string id, std::string tooltip, std::string icon, std::string text);

    Plugin& owner_;
    std::string id_, tooltip_, icon_, text_;
    bool enabled_ = true, active_ = false, clickable_when_viewport_hidden_ = false;
    Signal<> click_;
};

// PluginToolbar: a named group of buttons in the Plugins ribbon tab.
class PluginToolbar {
public:
    const std::string& name() const { return name_; }

    // CreateButton(id, tooltip, iconname, text). The text defaults to the id,
    // as in the reference engine. Throws PluginError if this toolbar already
    // has a button with that id.
    PluginToolbarButton& create_button(std::string_view id, std::string_view tooltip, std::string_view icon,
                                       std::string_view text = {});
    const std::vector<std::unique_ptr<PluginToolbarButton>>& buttons() const { return buttons_; }

private:
    friend class Plugin;
    PluginToolbar(Plugin& owner, std::string name) : owner_(owner), name_(std::move(name)) {}

    Plugin& owner_;
    std::string name_;
    std::vector<std::unique_ptr<PluginToolbarButton>> buttons_;
};

// PluginAction: a command the user can bind a shortcut to or pick from the
// editor's plugin actions list. The shell shows it; trigger() fires it.
class PluginAction {
public:
    // The plugin's own id ("MyAction"). Shortcut bindings store
    // full_id(), which is unique across plugins.
    const std::string& action_id() const { return action_id_; }
    std::string full_id() const;
    const std::string& text() const { return text_; }
    const std::string& status_tip() const { return status_tip_; }
    const std::string& icon() const { return icon_; }
    bool allow_binding() const { return allow_binding_; }
    bool enabled() const { return enabled_; }
    void set_enabled(bool enabled);

    Signal<>& triggered() { return triggered_; }
    // Fires Triggered unless the action is disabled.
    void trigger();

private:
    friend class Plugin;
    PluginAction(Plugin& owner, std::string id, std::string text, std::string tip, std::string icon, bool allow);

    Plugin& owner_;
    std::string action_id_, text_, status_tip_, icon_;
    bool allow_binding_ = true, enabled_ = true;
    Signal<> triggered_;
};

// The `plugin` global. Made by PluginHost when it loads a plugin and
// destroyed when it unloads, so everything here lives exactly as long as
// the plugin is running.
class Plugin {
public:
    Plugin(PluginHost& host, std::string id, std::filesystem::path settings_file, History* history);
    ~Plugin();
    Plugin(const Plugin&) = delete;
    Plugin& operator=(const Plugin&) = delete;

    // The plugin's id: its file name in the plugins folder ("Align.lua").
    const std::string& id() const { return id_; }
    PluginHost& host() const { return host_; }

    // CreateToolbar. GoBlocks returns the existing toolbar when a plugin
    // asks for a name twice, so its buttons stay in one group.
    PluginToolbar& create_toolbar(std::string_view name);
    const std::vector<std::unique_ptr<PluginToolbar>>& toolbars() const { return toolbars_; }

    // CreatePluginAction(actionId, text, statusTip, iconName, allowBinding).
    // Throws PluginError if this plugin already made one with that id.
    PluginAction& create_plugin_action(std::string_view id, std::string_view text, std::string_view status_tip,
                                       std::string_view icon = {}, bool allow_binding = true);
    const std::vector<std::unique_ptr<PluginAction>>& actions() const { return actions_; }

    // GetSetting / SetSetting, kept across sessions in this plugin's own
    // settings file. set_setting throws PluginError if it cannot be saved.
    SettingValue get_setting(std::string_view key) const { return settings_.get(key); }
    void set_setting(std::string_view key, SettingValue value);
    const PluginSettings& settings() const { return settings_; }

    // Activate / Deactivate / IsActivated. One plugin is active at a time:
    // activating this one deactivates the previous one, which then gets its
    // Deactivation event. The exclusive-mouse flag is kept for the viewport
    // (it routes mouse input to the active plugin's GetMouse()).
    void activate(bool exclusive_mouse);
    void deactivate();
    bool is_activated() const;
    bool exclusive_mouse() const { return exclusive_mouse_; }

    Signal<>& deactivation() { return deactivation_; }
    // Unloading: fired just before the plugin stops, while its toolbars
    // and connections still exist, so it can tidy up.
    Signal<>& unloading() { return unloading_; }

    // GetMouse. Events reach it only while this plugin is active.
    PluginMouse& mouse() { return mouse_; }

    // ChangeHistoryService for this plugin's calls (recordings belong to it).
    ChangeHistoryService& change_history() { return change_history_; }

    // Something the shell shows changed (a button, a toolbar, an action).
    void notify_ui_changed();

private:
    friend class PluginHost;

    PluginHost& host_;
    std::string id_;
    PluginSettings settings_;
    ChangeHistoryService change_history_;
    std::vector<std::unique_ptr<PluginToolbar>> toolbars_;
    std::vector<std::unique_ptr<PluginAction>> actions_;
    bool exclusive_mouse_ = false;
    PluginMouse mouse_;
    Signal<> deactivation_, unloading_;
};

}  // namespace goblocks
