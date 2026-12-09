// The plugin host: finds plugins in the local plugins folder, loads them,
// unloads and reloads them, and is what the editor talks to about plugins.
//
// A plugin is one file in the plugins folder, as in the reference editor:
//
//   Align.lua / Align.luau      one Script holding the file's text
//   Tools.gbmx, Tools.rbxmx...  a model whose Scripts are the plugin
//
// Model files are read by whichever loader the editor registers for their
// extension (set_model_loader), so this module does not depend on the file
// format code. Running the scripts is the job of a PluginRunner (the Luau
// runtime). The host never touches the network: there is no plugin store,
// no installing by id and no updates; a plugin is a file the user put in
// the folder.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "engine/core/instance.hpp"
#include "plugin.hpp"
#include "selection.hpp"

namespace goblocks {

// Runs a plugin's scripts. The Luau runtime implements this; tests use a
// fake. start() may throw (a syntax error, say): the host then marks the
// plugin failed and unloads what it had made so far.
class PluginRunner {
public:
    virtual ~PluginRunner() = default;
    // `plugin` is the `plugin` global; `root` is the plugin's instance tree
    // (a Script for .lua files). Scripts that should run are the Scripts in
    // `root` (and `root` itself) whose Enabled is true.
    virtual void start(Plugin& plugin, const std::shared_ptr<Instance>& root) = 0;
    // Stops every thread and connection the plugin's scripts own.
    virtual void stop(Plugin& plugin) = 0;
};

// Reads a model file into an instance tree. Throws on failure; the message
// is shown to the user.
using ModelLoader = std::function<std::shared_ptr<Instance>(const std::filesystem::path&)>;

class PluginHost {
public:
    enum class State {
        Unloaded,  // known but not running (not loaded yet, or stopped)
        Running,
        Failed,    // see error
        Disabled,  // the user turned it off
    };

    // What the host knows about one plugin file, running or not. This is
    // what a Manage Plugins panel lists.
    struct Entry {
        std::string id;  // file name
        std::filesystem::path path;
        std::filesystem::file_time_type modified{};
        State state = State::Unloaded;
        std::string error;
        std::unique_ptr<Plugin> plugin;          // only while Running
        std::shared_ptr<Instance> root;          // only while Running
    };

    enum class MessageKind { Info, Warning, Error };

    // `plugins_dir` is the folder scanned for plugins; `state_dir` is where
    // plugin settings and the list of disabled plugins are kept. Either may
    // not exist yet. Nothing is loaded until load_all().
    PluginHost(std::filesystem::path plugins_dir, std::filesystem::path state_dir);
    ~PluginHost();
    PluginHost(const PluginHost&) = delete;
    PluginHost& operator=(const PluginHost&) = delete;

    const std::filesystem::path& plugins_dir() const { return plugins_dir_; }

    // The runner must outlive the host or be cleared with nullptr (which
    // unloads every plugin first).
    void set_runner(PluginRunner* runner);
    // Registers a reader for model files ending in `extension` (".gbmx").
    void set_model_loader(const std::string& extension, ModelLoader loader);

    // The open place: its DataModel (what plugins see as `game`), undo
    // history and selection. Any may be null when no place is open.
    // Running plugins are restarted, as the reference editor runs plugins
    // per place: nothing a plugin holds can then point into the old place.
    // Call attach_place(nullptr, nullptr, nullptr) before destroying a
    // place's History or Selection: the host keeps pointers.
    void attach_place(std::shared_ptr<Instance> game, History* history, Selection* selection);
    const std::shared_ptr<Instance>& game() const { return game_; }
    History* history() const { return history_; }
    Selection* selection() const { return selection_; }

    // Scans the folder and loads every enabled plugin.
    void load_all();
    // Scans again: loads new files, reloads changed ones, unloads and forgets
    // removed ones. The editor calls this when its window regains focus and
    // from a "Reload plugins" command.
    void rescan();
    void unload_all();
    // Stops and starts one plugin again, reading its file afresh.
    bool reload(const std::string& id);
    // Turns a plugin off or on and remembers the choice across sessions.
    void set_enabled(const std::string& id, bool enabled);

    const std::vector<std::unique_ptr<Entry>>& plugins() const { return entries_; }
    Entry* find(const std::string& id) const;

    // The active plugin (plugin:Activate), or null.
    Plugin* active_plugin() const { return active_; }

    // ---- Tool activation ----
    // An active plugin is a tool, like the editor's own Select or Move: at
    // most one tool is in use. When a plugin activates, active_changed fires
    // and the editor drops its own tool; when the user picks an editor
    // tool, the editor calls deactivate_active(), and the plugin gets its
    // Deactivation event.
    Signal<Plugin*>& active_changed() { return active_changed_; }
    void deactivate_active();

    // ---- Mouse input from the viewport ----
    // Delivers a viewport mouse event to the active plugin's PluginMouse.
    // Returns true when the plugin took the mouse exclusively
    // (Activate(true)), in which case the editor's own tools ignore the
    // event; with Activate(false) both the plugin and the editor see it.
    // Returns false when no plugin is active.
    bool mouse_event(MouseEvent event, const MouseState& state);
    // Key presses while the viewport has focus, for the deprecated
    // KeyDown/KeyUp events. Same return rule as mouse_event.
    bool key_event(bool down, const std::string& key);
    // The active plugin's mouse, so the viewport can read TargetFilter
    // before picking and Icon to choose the cursor. Null if none is active.
    PluginMouse* active_mouse() const;

    // Something the shell draws changed: a plugin loaded or unloaded, or a
    // toolbar, button or action was added or changed. The shell can redraw
    // every frame anyway; this is for anything that caches.
    Signal<>& ui_changed() { return ui_changed_; }
    // Lines for the Output panel ("Loaded plugin Align.lua", errors).
    Signal<const std::string&, MessageKind>& output() { return output_; }

    // True for file names the host treats as plugins with the loaders it has
    // now. Used by the scan and by tests.
    bool is_plugin_file(const std::filesystem::path& p) const;

private:
    friend class Plugin;
    void set_active(Plugin* plugin, bool exclusive_mouse);
    void clear_active(Plugin* plugin);

    std::vector<std::filesystem::path> scan() const;
    void start(Entry& e);
    void stop(Entry& e);
    std::shared_ptr<Instance> read_plugin(const std::filesystem::path& p) const;
    std::filesystem::path settings_file(const std::string& id) const;
    void load_disabled();
    void save_disabled();
    void say(const std::string& text, MessageKind kind) { output_.fire(text, kind); }

    std::filesystem::path plugins_dir_, state_dir_;
    PluginRunner* runner_ = nullptr;
    std::map<std::string, ModelLoader> loaders_;
    std::shared_ptr<Instance> game_;
    History* history_ = nullptr;
    Selection* selection_ = nullptr;
    std::vector<std::unique_ptr<Entry>> entries_;
    std::vector<std::string> disabled_;
    Plugin* active_ = nullptr;
    Signal<> ui_changed_;
    Signal<Plugin*> active_changed_;
    Signal<const std::string&, MessageKind> output_;
};

}  // namespace goblocks
