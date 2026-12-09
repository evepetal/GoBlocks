// Finding, loading and unloading local plugins. See plugin_host.hpp.
#include "plugin_host.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>

namespace goblocks {

namespace fs = std::filesystem;

static std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Plugins call into code that throws things other than std::exception:
// the object model throws PropertyError, and a model loader may throw its
// own error type. Anything escaping the host could end in std::terminate
// (stop() runs from the destructor), so every call into plugin code is
// guarded with catch (...) and this turns the error into text.
static std::string current_error() {
    try {
        throw;
    } catch (const PropertyError& e) {  // first: it is also a std::exception
        return e.message;
    } catch (const std::exception& e) {
        return e.what();
    } catch (...) {
        return "unknown error";
    }
}

PluginHost::PluginHost(fs::path plugins_dir, fs::path state_dir)
    : plugins_dir_(std::move(plugins_dir)), state_dir_(std::move(state_dir)) {
    load_disabled();
}

PluginHost::~PluginHost() { unload_all(); }

void PluginHost::set_runner(PluginRunner* runner) {
    if (runner == runner_) return;
    // Plugins started by the old runner must be stopped by it.
    if (runner_) unload_all();
    runner_ = runner;
}

void PluginHost::set_model_loader(const std::string& extension, ModelLoader loader) {
    loaders_[lower(extension)] = std::move(loader);
}

void PluginHost::attach_place(std::shared_ptr<Instance> game, History* history, Selection* selection) {
    if (game == game_ && history == history_ && selection == selection_) return;
    std::vector<Entry*> running;
    for (auto& e : entries_)
        if (e->state == State::Running) running.push_back(e.get());
    // Stop first, while the old history is still attached, so recordings
    // plugins left open are cancelled in the place they belong to.
    for (auto it = running.rbegin(); it != running.rend(); ++it) stop(**it);
    game_ = std::move(game);
    history_ = history;
    selection_ = selection;
    for (Entry* e : running) start(*e);
    ui_changed_.fire();
}

bool PluginHost::is_plugin_file(const fs::path& p) const {
    const std::string name = p.filename().string();
    // Hidden files and editor backups ("Align.lua~") are not plugins.
    if (name.empty() || name[0] == '.' || name.back() == '~') return false;
    const std::string ext = lower(p.extension().string());
    return ext == ".lua" || ext == ".luau" || loaders_.count(ext);
}

std::vector<fs::path> PluginHost::scan() const {
    std::vector<fs::path> found;
    std::error_code ec;
    // The folder is flat, as in the reference editor: subfolders are a
    // plugin's own business (assets it reads), not more plugins.
    for (fs::directory_iterator it(plugins_dir_, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && is_plugin_file(it->path())) found.push_back(it->path());
    // Load order is by name so it is the same on every run.
    std::sort(found.begin(), found.end());
    return found;
}

PluginHost::Entry* PluginHost::find(const std::string& id) const {
    for (const auto& e : entries_)
        if (e->id == id) return e.get();
    return nullptr;
}

fs::path PluginHost::settings_file(const std::string& id) const {
    if (state_dir_.empty()) return {};
    return state_dir_ / "settings" / (id + ".json");
}

std::shared_ptr<Instance> PluginHost::read_plugin(const fs::path& p) const {
    const std::string ext = lower(p.extension().string());
    if (ext == ".lua" || ext == ".luau") {
        std::ifstream in(p, std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        if (!in && !in.eof()) throw std::runtime_error("could not read " + p.string());
        auto script = Instance::create("Script", Access::Engine);
        script->set("Name", p.stem().string(), Access::Engine);
        script->set("Source", ss.str(), Access::Engine);
        return script;
    }
    auto it = loaders_.find(ext);
    if (it == loaders_.end()) throw std::runtime_error("no reader for " + ext + " files");
    auto root = it->second(p);
    if (!root) throw std::runtime_error("the file holds no instances");
    return root;
}

void PluginHost::start(Entry& e) {
    // Only plugins waiting to start. A failed one stays failed until its
    // file changes or the user reloads it, rather than erroring on every
    // rescan.
    if (e.state != State::Unloaded) return;
    std::error_code ec;
    e.modified = fs::last_write_time(e.path, ec);
    e.error.clear();
    if (!runner_) {
        // Nothing can run plugins yet (the Luau runtime is not linked in).
        // Leave them listed so the user can see they were found.
        e.state = State::Unloaded;
        e.error = "no script runtime";
        return;
    }
    try {
        e.root = read_plugin(e.path);
        e.plugin = std::make_unique<Plugin>(*this, e.id, settings_file(e.id), history_);
        if (!e.plugin->settings().load_error().empty())
            say("Plugin " + e.id + ": settings were reset: " + e.plugin->settings().load_error(), MessageKind::Warning);
        e.state = State::Running;
        runner_->start(*e.plugin, e.root);
        say("Loaded plugin " + e.id, MessageKind::Info);
    } catch (...) {
        std::string error = current_error();
        // Undo whatever the plugin managed to set up before it failed, so a
        // half-started plugin leaves no toolbars or recordings behind.
        stop(e);
        e.state = State::Failed;
        e.error = std::move(error);
        say("Plugin " + e.id + " failed to load: " + e.error, MessageKind::Error);
    }
    ui_changed_.fire();
}

void PluginHost::stop(Entry& e) {
    if (e.plugin) {
        Plugin& p = *e.plugin;
        // Unloading first, while everything the plugin made still exists.
        // A throwing handler must not stop the unload.
        try {
            p.unloading().fire();
        } catch (...) {
            say("Plugin " + e.id + ": error while unloading: " + current_error(), MessageKind::Error);
        }
        if (runner_) {
            try {
                runner_->stop(p);
            } catch (...) {
                say("Plugin " + e.id + ": error while stopping: " + current_error(), MessageKind::Error);
            }
        }
        // Deactivation runs plugin handlers too.
        try {
            p.deactivate();
        } catch (...) {
            say("Plugin " + e.id + ": error while deactivating: " + current_error(), MessageKind::Error);
        }
        if (std::size_t n = p.change_history().cancel_open_recordings())
            say("Plugin " + e.id + " left " + std::to_string(n) + " recording(s) open; they were cancelled",
                MessageKind::Warning);
        e.plugin.reset();
    }
    e.root.reset();
    if (e.state == State::Running) e.state = State::Unloaded;
}

void PluginHost::load_all() {
    for (const fs::path& p : scan()) {
        std::string id = p.filename().string();
        if (!find(id)) {
            auto e = std::make_unique<Entry>();
            e->id = id;
            e->path = p;
            if (std::find(disabled_.begin(), disabled_.end(), id) != disabled_.end()) e->state = State::Disabled;
            entries_.push_back(std::move(e));
        }
    }
    for (auto& e : entries_) start(*e);
}

void PluginHost::rescan() {
    const auto files = scan();
    // Forget plugins whose file is gone.
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (std::find(files.begin(), files.end(), (*it)->path) == files.end()) {
            stop(**it);
            say("Removed plugin " + (*it)->id, MessageKind::Info);
            it = entries_.erase(it);
            ui_changed_.fire();
        } else {
            ++it;
        }
    }
    // Reload changed files, then pick up new ones.
    for (auto& e : entries_) {
        std::error_code ec;
        auto t = fs::last_write_time(e->path, ec);
        if (!ec && t != e->modified && e->state != State::Disabled) {
            stop(*e);
            e->state = State::Unloaded;
            start(*e);
        }
    }
    load_all();
}

void PluginHost::unload_all() {
    // Newest first, the reverse of load order.
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) stop(**it);
    ui_changed_.fire();
}

bool PluginHost::reload(const std::string& id) {
    Entry* e = find(id);
    if (!e || e->state == State::Disabled) return false;
    stop(*e);
    e->state = State::Unloaded;
    start(*e);
    return e->state == State::Running;
}

void PluginHost::set_enabled(const std::string& id, bool enabled) {
    auto it = std::find(disabled_.begin(), disabled_.end(), id);
    if (enabled && it != disabled_.end()) disabled_.erase(it);
    if (!enabled && it == disabled_.end()) disabled_.push_back(id);
    save_disabled();
    if (Entry* e = find(id)) {
        if (enabled && e->state == State::Disabled) {
            e->state = State::Unloaded;
            start(*e);
        } else if (!enabled && e->state != State::Disabled) {
            stop(*e);
            e->state = State::Disabled;
            e->error.clear();
            ui_changed_.fire();
        }
    }
}

void PluginHost::set_active(Plugin* plugin, bool /*exclusive_mouse*/) {
    if (active_ == plugin) return;
    Plugin* previous = active_;
    active_ = plugin;
    // The previous plugin hears about it after the switch, so if its
    // handler asks IsActivated() it already gets false. The editor hears
    // last, once the plugins agree on who is active.
    if (previous) previous->deactivation().fire();
    active_changed_.fire(active_);
}

void PluginHost::clear_active(Plugin* plugin) {
    if (active_ != plugin) return;
    active_ = nullptr;
    plugin->deactivation().fire();
    active_changed_.fire(nullptr);
}

void PluginHost::deactivate_active() {
    if (active_) clear_active(active_);
}

PluginMouse* PluginHost::active_mouse() const { return active_ ? &active_->mouse() : nullptr; }

bool PluginHost::mouse_event(MouseEvent event, const MouseState& state) {
    Plugin* p = active_;
    if (!p) return false;
    // Read before delivering: a handler may deactivate the plugin (a tool
    // that finishes on click), and the click it finished with was still
    // the plugin's.
    const bool exclusive = p->exclusive_mouse();
    p->mouse().deliver(event, state);
    return exclusive;
}

bool PluginHost::key_event(bool down, const std::string& key) {
    Plugin* p = active_;
    if (!p) return false;
    const bool exclusive = p->exclusive_mouse();
    p->mouse().deliver_key(down, key);
    return exclusive;
}

// The disabled list is a JSON array of plugin ids in <state>/plugins.json,
// under the key "disabled", leaving room for more host settings later.
void PluginHost::load_disabled() {
    if (state_dir_.empty()) return;
    std::ifstream in(state_dir_ / "plugins.json", std::ios::binary);
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    try {
        SettingValue v = from_json(ss.str());
        auto t = std::get_if<std::shared_ptr<SettingTable>>(&v.data);
        if (!t) return;
        auto it = (*t)->find("disabled");
        if (it == (*t)->end()) return;
        if (auto a = std::get_if<std::shared_ptr<SettingArray>>(&it->second.data))
            for (const auto& id : **a)
                if (auto s = std::get_if<std::string>(&id.data)) disabled_.push_back(*s);
    } catch (const std::exception&) {
        // A damaged file only means every plugin starts enabled.
    }
}

void PluginHost::save_disabled() {
    if (state_dir_.empty()) return;
    SettingArray ids(disabled_.begin(), disabled_.end());
    SettingTable t;
    t["disabled"] = SettingValue(std::move(ids));
    try {
        write_json_file(state_dir_ / "plugins.json", SettingValue(std::move(t)));
    } catch (const std::exception& e) {
        // The choice still holds for this session; say why it won't stick.
        output_.fire(std::string("Could not save the disabled plugins list: ") + e.what(), MessageKind::Warning);
    }
}

}  // namespace goblocks
