// The plugin global and its toolbars, buttons and actions. See plugin.hpp.
#include "plugin.hpp"

#include <algorithm>

#include "plugin_host.hpp"

namespace goblocks {

// ---------------------------------------------------------------- buttons

PluginToolbarButton::PluginToolbarButton(Plugin& owner, std::string id, std::string tooltip, std::string icon,
                                         std::string text)
    : owner_(owner), id_(std::move(id)), tooltip_(std::move(tooltip)), icon_(std::move(icon)), text_(std::move(text)) {}

void PluginToolbarButton::set_icon(std::string icon) {
    if (icon == icon_) return;
    icon_ = std::move(icon);
    owner_.notify_ui_changed();
}

void PluginToolbarButton::set_enabled(bool enabled) {
    if (enabled == enabled_) return;
    enabled_ = enabled;
    owner_.notify_ui_changed();
}

void PluginToolbarButton::set_active(bool active) {
    if (active == active_) return;
    active_ = active;
    owner_.notify_ui_changed();
}

void PluginToolbarButton::set_clickable_when_viewport_hidden(bool clickable) {
    if (clickable == clickable_when_viewport_hidden_) return;
    clickable_when_viewport_hidden_ = clickable;
    owner_.notify_ui_changed();
}

void PluginToolbarButton::press() {
    if (enabled_) click_.fire();
}

// ---------------------------------------------------------------- toolbars

PluginToolbarButton& PluginToolbar::create_button(std::string_view id, std::string_view tooltip,
                                                  std::string_view icon, std::string_view text) {
    if (id.empty()) throw PluginError("CreateButton needs a button id");
    for (const auto& b : buttons_)
        if (b->id() == id)
            throw PluginError("toolbar \"" + name_ + "\" already has a button with id \"" + std::string(id) + "\"");
    // The constructor is private, so make_unique cannot reach it.
    buttons_.push_back(std::unique_ptr<PluginToolbarButton>(new PluginToolbarButton(
        owner_, std::string(id), std::string(tooltip), std::string(icon), std::string(text.empty() ? id : text))));
    owner_.notify_ui_changed();
    return *buttons_.back();
}

// ---------------------------------------------------------------- actions

PluginAction::PluginAction(Plugin& owner, std::string id, std::string text, std::string tip, std::string icon,
                           bool allow)
    : owner_(owner),
      action_id_(std::move(id)),
      text_(std::move(text)),
      status_tip_(std::move(tip)),
      icon_(std::move(icon)),
      allow_binding_(allow) {}

std::string PluginAction::full_id() const { return owner_.id() + "/" + action_id_; }

void PluginAction::set_enabled(bool enabled) {
    if (enabled == enabled_) return;
    enabled_ = enabled;
    owner_.notify_ui_changed();
}

void PluginAction::trigger() {
    if (enabled_) triggered_.fire();
}

// ---------------------------------------------------------------- plugin

Plugin::Plugin(PluginHost& host, std::string id, std::filesystem::path settings_file, History* history)
    : host_(host), id_(std::move(id)), settings_(std::move(settings_file)), change_history_(history, id_) {}

Plugin::~Plugin() {
    // A destructor must not throw, and Deactivation runs plugin handlers.
    // The host deactivates before destroying, so this is only a backstop.
    try {
        if (host_.active_plugin() == this) host_.clear_active(this);
    } catch (...) {
    }
}

PluginToolbar& Plugin::create_toolbar(std::string_view name) {
    for (const auto& t : toolbars_)
        if (t->name() == name) return *t;
    toolbars_.push_back(std::unique_ptr<PluginToolbar>(new PluginToolbar(*this, std::string(name))));
    notify_ui_changed();
    return *toolbars_.back();
}

PluginAction& Plugin::create_plugin_action(std::string_view id, std::string_view text, std::string_view status_tip,
                                           std::string_view icon, bool allow_binding) {
    if (id.empty()) throw PluginError("CreatePluginAction needs an action id");
    for (const auto& a : actions_)
        if (a->action_id() == id) throw PluginError("plugin action \"" + std::string(id) + "\" already exists");
    actions_.push_back(std::unique_ptr<PluginAction>(new PluginAction(*this, std::string(id), std::string(text),
                                                                      std::string(status_tip), std::string(icon),
                                                                      allow_binding)));
    notify_ui_changed();
    return *actions_.back();
}

void Plugin::set_setting(std::string_view key, SettingValue value) {
    try {
        settings_.set(key, std::move(value));
    } catch (const std::exception& e) {
        throw PluginError(std::string("could not save plugin setting: ") + e.what());
    }
}

void Plugin::activate(bool exclusive_mouse) {
    exclusive_mouse_ = exclusive_mouse;
    host_.set_active(this, exclusive_mouse);
}

void Plugin::deactivate() {
    if (is_activated()) host_.clear_active(this);
}

bool Plugin::is_activated() const { return host_.active_plugin() == this; }

void Plugin::notify_ui_changed() { host_.ui_changed().fire(); }

}  // namespace goblocks
