// Runs plugins on Luau: the PluginRunner that PluginHost uses in the editor.
//
// Each plugin gets its own ScriptVM. That keeps plugins from seeing each
// other's globals, lets one plugin's endless loop time out without touching
// the rest, and makes unloading simple: destroying the VM ends every thread
// the plugin started.
#pragma once

#include <map>
#include <memory>

#include "engine/plugins/plugin_host.hpp"
#include "engine/script/script_vm.hpp"

namespace goblocks {

class LuauPluginRunner : public PluginRunner {
public:
    // Plugin prints, warnings and errors go to `sink` (the Output panel).
    explicit LuauPluginRunner(script::OutputSink sink, script::VMLimits limits = {});
    ~LuauPluginRunner() override;

    // Makes the plugin's VM, installs `plugin`, and runs every enabled
    // Script in `root` (LocalScripts and ModuleScripts do not start by
    // themselves, as in the reference editor). Throws if a script fails
    // before its first yield, so the host marks the plugin failed.
    void start(Plugin& plugin, const std::shared_ptr<Instance>& root) override;
    void stop(Plugin& plugin) override;

    // Advances every plugin's task scheduler. The editor calls this once a
    // frame with its own clock, so task.wait works in plugins in edit mode.
    void step(double now);

    // The VM running `plugin`, or null. For tests and the debugger.
    script::ScriptVM* vm_for(const Plugin& plugin) const;

private:
    script::OutputSink sink_;
    script::VMLimits limits_;
    std::map<const Plugin*, std::unique_ptr<script::ScriptVM>> vms_;
};

}  // namespace goblocks
