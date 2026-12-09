// One Luau virtual machine running the scripts of one place. It owns the
// lua_State, applies the sandbox, enforces memory and time limits, and
// starts Script and ModuleScript instances. Everything a script can reach is
// installed here from the binding files (instance_api, globals, types/).
//
// Threading: a ScriptVM is used from one thread only (the engine's main
// loop). The editor creates one when play mode starts and drops it when play
// stops, so no script state survives into edit mode.
#pragma once

#include <cstdint>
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

namespace goblocks::datastore {
class LocalStore;
}

namespace goblocks::script {

struct RemoteState;      // remotes.cpp
struct RunServiceState;  // run_service.cpp
struct SoundState;       // sound_api.cpp
struct CollectionState;  // collection_service.cpp
struct AnimationState;   // animation_api.cpp

// Which world a VM plays in Play (docs/design/0010-server-and-client-worlds.md).
// Both: one world plays both sides (tests).
enum class Side { Both, Server, Client };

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

    // ---- Stopping scripts ----
    // Each run_script call starts one "run", numbered from 1. Every thread
    // the run starts (task.spawn, coroutines, event handlers it connects,
    // modules it requires first) carries that number, so stop_script can end
    // all of them at once, as the reference engine does when a script is
    // disabled or removed. Code with no script (the command bar) is run 0
    // and is never stopped.
    using RunId = std::uint32_t;

    // Ends every run of `script`: its waiting threads never resume and its
    // event connections are disconnected. A thread of it that is running
    // right now (a script disabling itself) finishes its current resume.
    // The pointer is only compared, never followed.
    void stop_script(const Instance* script);
    // True from run_script until stop_script, even after the script's code
    // has finished.
    bool has_run(const Instance* script) const;
    // The run a thread belongs to (0 for none).
    static RunId run_of(lua_State* L);
    // True when L belongs to a run that has been stopped.
    bool run_stopped(lua_State* L) const;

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
    // Remembers a connection made by the thread L so the VM can disconnect
    // it when L's script is stopped or the VM is destroyed.
    void track(lua_State* L, Connection c);

    // Events added with add_class_event, by class name then event name.
    std::map<std::string, std::map<std::string, EventPusher, std::less<>>, std::less<>>& class_events() {
        return class_events_;
    }

    // Callback members added with add_class_callback, by class name then
    // member name.
    std::map<std::string, std::map<std::string, CallbackSet, std::less<>>, std::less<>>& class_callbacks() {
        return class_callbacks_;
    }

    // A pointer the embedder can attach to this VM (the plugin host stores
    // its Plugin here) and read back from any binding through from(L).
    void set_context(void* context) { context_ = context; }
    void* context() const { return context_; }

    // Where DataStoreService reads and saves values (engine/datastore). The
    // editor gives a Play VM one that writes to a throwaway overlay. With
    // none (plugins, the edit-mode command bar), data store calls fail.
    void set_data_stores(std::shared_ptr<datastore::LocalStore> stores) { data_stores_ = std::move(stores); }
    datastore::LocalStore* data_stores() const { return data_stores_.get(); }

    // What Player:LoadCharacter calls: the editor gives Play's server VM one
    // that builds the player a new character (engine/characters/respawn.hpp).
    // With none (the client, plugins), LoadCharacter fails.
    std::function<void(Instance& player)>& character_loader() { return character_loader_; }

    // ParticleEmitter:Emit and :Clear reach the drawn particles through
    // these, since the particles live in engine/render, which this module
    // cannot include. The editor sets them on Play's VMs; without them the
    // calls do nothing (tests, plugins, the command bar).
    struct ParticleHooks {
        std::function<void(Instance& emitter, int count)> emit;
        std::function<void(Instance& emitter)> clear;
    };
    void set_particle_hooks(ParticleHooks hooks) { particle_hooks_ = std::move(hooks); }
    const ParticleHooks& particle_hooks() const { return particle_hooks_; }

    // RemoteEvent state: the sink, the side, and each remote's event
    // signals. Made by remotes.cpp on first use.
    std::shared_ptr<RemoteState>& remote_state() { return remote_state_; }
    std::shared_ptr<RunServiceState>& run_service_state() { return run_service_state_; }
    std::shared_ptr<CollectionState>& collection_state() { return collection_state_; }
    std::shared_ptr<AnimationState>& animation_state() { return animation_state_; }

    // Whether this VM runs a playing place, and for which side. A VM that
    // is not playing is the edit-mode command bar or a plugin. RunService's
    // IsClient, IsServer, IsRunning and IsEdit answer from these.
    void set_playing(Side side) {
        playing_ = true;
        side_ = side;
    }
    bool playing() const { return playing_; }
    Side side() const { return side_; }

    // Each Sound's event signals. Made by sound_api.cpp on first use.
    std::shared_ptr<SoundState>& sound_state() { return sound_state_; }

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

    // debug.profilebegin and debug.profileend: script zones in the frame
    // profiler (engine/profile). The VM counts the zones scripts have open,
    // so a stray profileend can never close a zone the engine opened around
    // the scripts, and any zone still open when the outermost resume ends
    // (a script that yields between begin and end) is closed there.
    // Labels longer than kMaxZoneLabel bytes are cut.
    void profile_begin(std::string_view label);
    void profile_end();
    static constexpr size_t kMaxZoneLabel = 256;

private:
    static void* allocate(void* ud, void* ptr, size_t old_size, size_t new_size);
    static void interrupt(lua_State* L, int gc);
    static void on_thread(lua_State* parent, lua_State* L);
    void install_globals();

    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    std::map<std::string, std::map<std::string, EventPusher, std::less<>>, std::less<>> class_events_;
    std::map<std::string, std::map<std::string, CallbackSet, std::less<>>, std::less<>> class_callbacks_;
    void* context_ = nullptr;
    std::shared_ptr<datastore::LocalStore> data_stores_;
    std::shared_ptr<RemoteState> remote_state_;
    std::shared_ptr<SoundState> sound_state_;
    std::function<void(Instance& player)> character_loader_;
    std::shared_ptr<RunServiceState> run_service_state_;
    std::shared_ptr<CollectionState> collection_state_;
    std::shared_ptr<AnimationState> animation_state_;
    bool playing_ = false;
    Side side_ = Side::Both;
    int event_depth_ = 0;
    struct Tracked {
        RunId run;
        Connection connection;
    };
    std::vector<Tracked> connections_;
    std::map<RunId, const Instance*> runs_;  // live runs; stopped ones are erased
    RunId next_run_ = 1;
    std::shared_ptr<Instance> game_;
    OutputSink sink_;
    ParticleHooks particle_hooks_;
    VMLimits limits_;
    size_t memory_used_ = 0;
    lua_State* L_ = nullptr;
    TaskScheduler scheduler_;
    int resume_depth_ = 0;
    double deadline_ = 0;     // lua_clock() value; 0 = no deadline running
    bool timed_out_ = false;  // the timeout fired during this resume
    int script_zones_ = 0;    // profiler zones scripts have open (profile_begin)
};

// Text used as a chunk name for an instance, e.g. "Workspace.Model.Script".
std::string full_name(const Instance& inst);

}  // namespace goblocks::script
