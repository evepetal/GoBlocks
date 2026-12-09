// Runs the scripts of a place while it plays. It owns the place's ScriptVM,
// decides which Scripts and LocalScripts should run (should_run), starts
// them when play starts, and starts or stops them as the place changes:
// a script that arrives where scripts run starts, one that is disabled or
// leaves the place stops, and a change of RunContext restarts it.
// ModuleScripts never start by themselves; they run when required.
//
// Play runs one runner for the server world and one for the client world
// (Side). Side::Both lets one world play both sides, as tests do.
#pragma once

#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>

#include "engine/core/instance.hpp"
#include "script_vm.hpp"

namespace goblocks::script {

// Whether `script` should run where it is now, by the rules on the Creator
// Hub's "Script types and locations" page and the RunContext enum page:
//   - Scripts and LocalScripts must be enabled (Enabled on, Disabled off)
//     and inside `game`. Nothing runs from ServerStorage.
//   - A Script with RunContext Legacy runs in Workspace or
//     ServerScriptService.
//   - RunContext Server runs anywhere else on the server side; Client runs
//     anywhere the client can see (not ServerScriptService). The docs say
//     these run "regardless of placement" apart from those exceptions, so
//     a Client script in a Starter container runs there and again from the
//     player's copy, as the docs warn. Plugin never runs in a game.
//   - A LocalScript (always Legacy) runs in ReplicatedFirst and under the
//     local player's (Players.LocalPlayer) PlayerScripts, PlayerGui,
//     Backpack or character.
// Unverified: whether a running script stops when it is moved somewhere
// scripts do not run. GoBlocks keeps it running and only stops a script
// that is disabled or leaves the place (Destroy, Parent = nil).
//
// `side` says which world `game` is. Play runs a server world and a client
// world (docs/design/0010-server-and-client-worlds.md): the server runs
// Scripts with RunContext Legacy or Server, the client runs LocalScripts
// and RunContext Client. Both runs everything, for one world playing both
// sides (tests, and anything that has no client world). Side is declared in
// script_vm.hpp.
bool should_run(const Instance& script, const Instance& game, Side side = Side::Both);

class ScriptRunner {
public:
    // Watches `game` from now on. Nothing runs until start().
    // On the Server side, start() adds the player without making it the
    // local player. On the Client side start() adds no player: it arrives
    // from the server, and the caller sets Players.LocalPlayer before
    // start().
    ScriptRunner(std::shared_ptr<Instance> game, OutputSink sink, VMLimits limits = {}, Side side = Side::Both);
    ~ScriptRunner();
    ScriptRunner(const ScriptRunner&) = delete;
    ScriptRunner& operator=(const ScriptRunner&) = delete;

    // Queues every script that should run, in tree order, then adds the
    // local player, whose LocalScripts queue as it joins (server scripts
    // first, then the player, as in the reference engine), and starts the
    // queue.
    void start();

    // A played frame calls, in order: pre_render (client), pre_simulation,
    // the world's physics, then step. They fire RunService's events
    // (run_service.hpp).
    void pre_render(double dt);
    void pre_simulation(double dt);
    // Starts queued scripts, advances the script clock by dt seconds, fires
    // PostSimulation and Heartbeat, then resumes the threads whose wait is
    // over.
    void step(double dt);

    // Most scripts started in one start() or step(); the rest wait for the
    // next step. Bounds the work a burst of new scripts adds to one frame.
    static constexpr int kMaxStartsPerStep = 256;

    ScriptVM& vm() { return vm_; }
    // True while `script` has been started and not stopped (even if its
    // code has finished).
    bool running(const Instance* script) const { return vm_.has_run(script); }

private:
    void watch(Instance& inst);
    void unwatch(Instance& inst);
    // Starts or stops every script in the subtree to match should_run.
    void update(Instance& inst);
    void update_script(Instance& script);
    // Starts the scripts queued so far that should still run, up to
    // kMaxStartsPerStep.
    void start_queued();
    bool in_game(const Instance* inst) const;

    std::shared_ptr<Instance> game_;
    Side side_;
    ScriptVM vm_;
    bool started_ = false;
    double now_ = 0;
    std::unordered_map<Instance*, std::vector<Connection>> watched_;
    // Scripts waiting to start. A script is never started inside the event
    // that brought it in: that would run it on top of the native stack of
    // the script that moved it, and a script that moves or clones itself
    // would recurse until the stack overflows. The reference engine also
    // starts such a script later, not in the middle of the line that
    // parented it. Weak, so a queued script that is thrown away is freed.
    std::deque<std::weak_ptr<Instance>> queue_;
};

}  // namespace goblocks::script
