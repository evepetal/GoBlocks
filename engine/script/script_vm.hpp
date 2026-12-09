// One Luau virtual machine running the scripts of one place. It owns the
// lua_State, applies the sandbox, enforces memory and time limits, and
// starts Script and ModuleScript instances. Everything a script can reach is
// installed here from the binding files (instance_api, globals, types/).
//
// Threading: a ScriptVM is used from one thread only (the engine's main
// loop). The editor creates one when play mode starts and drops it when play
// stops, so no script state survives into edit mode.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "engine/core/instance.hpp"
#include "bindings.hpp"
#include "scheduler.hpp"

struct lua_State;

namespace goblocks::script {

// What print, warn and script errors write to. The editor routes these to the
// Output panel; tests collect them.
enum class OutputKind { Print, Info, Warning, Error };
using OutputSink = std::function<void(OutputKind, std::string_view)>;

struct VMLimits {
    // All Luau allocations together. Past this, allocations fail and the
    // script that asked gets a "not enough memory" error. Memory the engine
    // allocates for a script (instances, property strings) is not counted;
    // a per-place cap on that is future work.
    size_t memory_bytes = size_t(1) << 30;
    // How long one resume may run before it is stopped with a timeout error,
    // so an endless loop cannot freeze the editor. A script that catches the
    // error gets one more second to run its handlers (kTimeoutGrace), so the
    // most a resume can run is timeout_seconds + 1.
    double timeout_seconds = 10.0;
};

class ScriptVM {
public:
    // `game` is the DataModel scripts see as `game`; the VM keeps it alive.
    ScriptVM(std::shared_ptr<Instance> game, OutputSink sink, VMLimits limits = {});
    ~ScriptVM();
    ScriptVM(const ScriptVM&) = delete;
    ScriptVM& operator=(const ScriptVM&) = delete;

    // Starts a Script or LocalScript: compiles its Source and runs it until it
    // finishes or first yields. Errors go to the output sink. Returns false if
    // the script failed to compile or raised an error before yielding.
    bool run_script(const std::shared_ptr<Instance>& script);

    // Runs a piece of code with no `script` global, as the command bar does.
    bool run_source(std::string_view source, std::string_view chunk_name = "Command");

    // Advances the clock to `now` (seconds since play started) and resumes
    // every thread whose wait has ended, then the deferred ones.
    void step(double now) { scheduler_.step(now); }

    // Writes a line to the output sink.
    void output(OutputKind kind, std::string_view text) const;

    lua_State* state() const { return L_; }
    TaskScheduler& scheduler() { return scheduler_; }
    const std::shared_ptr<Instance>& game() const { return game_; }
    size_t memory_used() const { return memory_used_; }

    // The VM that owns L (any thread of it).
    static ScriptVM& from(lua_State* L);

    // ---- used by the bindings ----

    // Compiles source into a new sandboxed thread, pushes that thread onto
    // L and returns it with the compiled function ready to resume. The
    // thread's private globals hold `script` (when not null). On a compile
    // error pushes the message instead and returns nullptr.
    lua_State* load(lua_State* L, std::string_view source, std::string_view chunk_name,
                    Instance* script);

    // Handlers connected by scripts check this token before calling into the
    // VM; it expires when the VM is destroyed (instances outlive it).
    std::weak_ptr<int> alive_token() const { return alive_; }
    // Remembers a connection made by a script so the VM can disconnect it
    // when it is destroyed.
    void track(Connection c);

    // Events added with add_class_event, by class name then event name.
    std::map<std::string, std::map<std::string, EventPusher, std::less<>>, std::less<>>& class_events() {
        return class_events_;
    }

    // A pointer the embedder can attach to this VM (the plugin host stores
    // its Plugin here) and read back from any binding through from(L).
    void set_context(void* context) { context_ = context; }
    void* context() const { return context_; }

    // How many event handlers are running inside one another (signals.cpp
    // limits it).
    int event_depth() const { return event_depth_; }
    void set_event_depth(int d) { event_depth_ = d; }

    // Seconds the time limit allows per resume (0 turns it off, for tests).
    void set_timeout(double seconds) { limits_.timeout_seconds = seconds; }

    // Starts the timeout clock for a top-level resume. Nested resumes share
    // the outer deadline.
    void begin_resume();
    void end_resume();

private:
    static void* allocate(void* ud, void* ptr, size_t old_size, size_t new_size);
    static void interrupt(lua_State* L, int gc);
    void install_globals();

    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    std::map<std::string, std::map<std::string, EventPusher, std::less<>>, std::less<>> class_events_;
    void* context_ = nullptr;
    int event_depth_ = 0;
    std::vector<Connection> connections_;
    std::shared_ptr<Instance> game_;
    OutputSink sink_;
    VMLimits limits_;
    size_t memory_used_ = 0;
    lua_State* L_ = nullptr;
    TaskScheduler scheduler_;
    int resume_depth_ = 0;
    double deadline_ = 0;     // lua_clock() value; 0 = no deadline running
    bool timed_out_ = false;  // the timeout fired during this resume
};

// Text used as a chunk name for an instance, e.g. "Workspace.Model.Script".
std::string full_name(const Instance& inst);

}  // namespace goblocks::script
