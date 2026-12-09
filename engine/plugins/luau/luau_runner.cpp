// Runs each plugin in its own Luau VM. See luau_runner.hpp.
#include "luau_runner.hpp"

#include <stdexcept>
#include <string>
#include <vector>

#include "plugin_api.hpp"

namespace goblocks {

LuauPluginRunner::LuauPluginRunner(script::OutputSink sink, script::VMLimits limits)
    : sink_(std::move(sink)), limits_(limits) {}

LuauPluginRunner::~LuauPluginRunner() = default;

static void collect_scripts(const std::shared_ptr<Instance>& inst, std::vector<std::shared_ptr<Instance>>& out) {
    if (inst->is_a("Script") && !inst->is_a("LocalScript")) out.push_back(inst);
    for (const auto& c : inst->children()) collect_scripts(c, out);
}

// Makes sure game has the Studio services plugins use, so GetService finds
// them instead of creating them mid-script. Made with history off (opening
// a plugin is not an undoable edit) and Archivable off (place files must
// not store them, as the reference engine's files do not).
static void ensure_services(Instance& game, History* history) {
    const bool was_enabled = history && history->enabled();
    if (history) history->set_enabled(false);
    for (const char* cls : {"Selection", "ChangeHistoryService"}) {
        bool found = false;
        for (const auto& c : game.children()) found |= c->class_name() == cls;
        if (found) continue;
        auto s = Instance::create(cls, Access::Engine);
        s->set("Name", std::string(cls), Access::Engine);
        s->set("Archivable", false, Access::Engine);
        s->set_parent(&game);
    }
    if (history) history->set_enabled(was_enabled);
}

void LuauPluginRunner::start(Plugin& plugin, const std::shared_ptr<Instance>& root) {
    // With no place open, plugins still start, against an empty DataModel,
    // so their toolbars are there when the user opens one. The host restarts
    // them with the real place then.
    std::shared_ptr<Instance> game = plugin.host().game();
    if (!game) game = Instance::create("DataModel", Access::Engine);
    ensure_services(*game, plugin.host().history());

    auto vm = std::make_unique<script::ScriptVM>(game, sink_, limits_);
    install_plugin_api(*vm, plugin);
    script::ScriptVM& v = *vm;
    // Stored before running, so a script that yields and resumes later (a
    // task.wait at the top) still has its VM when step() comes round.
    vms_[&plugin] = std::move(vm);

    std::vector<std::shared_ptr<Instance>> scripts;
    collect_scripts(root, scripts);
    std::size_t failed = 0;
    for (const auto& s : scripts)
        if (!v.run_script(s)) ++failed;
    // The error itself is already in Output with its stack trace.
    if (failed)
        throw std::runtime_error(failed == 1 ? "a plugin script raised an error (see Output)"
                                             : std::to_string(failed) + " plugin scripts raised errors (see Output)");
}

void LuauPluginRunner::stop(Plugin& plugin) { vms_.erase(&plugin); }

void LuauPluginRunner::step(double now) {
    // A step may unload a plugin (a script calling something that ends up
    // in PluginHost); copy the list so erasing is safe.
    std::vector<script::ScriptVM*> vms;
    for (auto& [p, vm] : vms_) vms.push_back(vm.get());
    for (script::ScriptVM* vm : vms) {
        // Comparing addresses is safe: a VM freed during this loop cannot
        // have its address reused by a new one, because plugins only start
        // from PluginHost calls the editor makes outside step().
        bool alive = false;
        for (auto& [p, v] : vms_) alive |= v.get() == vm;
        if (alive) vm->step(now);
    }
}

script::ScriptVM* LuauPluginRunner::vm_for(const Plugin& plugin) const {
    auto it = vms_.find(&plugin);
    return it == vms_.end() ? nullptr : it->second.get();
}

}  // namespace goblocks
