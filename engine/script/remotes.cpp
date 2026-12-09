// RemoteEvent, UnreliableRemoteEvent and RemoteFunction: Fire and Invoke
// methods, their events and callbacks. See remotes.hpp.
#include "remotes.hpp"

#include <lua.h>
#include <lualib.h>

#include <map>
#include <set>
#include <string>

#include "luau_util.hpp"
#include "pack.hpp"
#include "script_vm.hpp"
#include "signals.hpp"

namespace goblocks::script {

using RemoteSignal = Signal<const ArgPusher&>;

struct RemoteState {
    bool has_sink = false;
    RemoteSide side = RemoteSide::Server;
    RemoteSink sink;
    // One signal per remote and event, keyed by "<id>/<event>". Ids, not
    // pointers: a freed remote's address can be reused by a new one.
    std::map<std::string, std::shared_ptr<RemoteSignal>> signals;
    // Events that arrived before anything connected, by the same key. The
    // reference engine keeps them for the first handler, so a client that
    // connects late still gets what the server sent at join.
    std::map<std::string, std::vector<ArgPusher>> waiting;
    std::set<std::string> warned;  // keys whose overflow was reported

    // Invoke calls this VM made that wait for a reply, by call number.
    struct Waiting {
        int thread_ref;   // lua_ref pinning the waiting thread
        double deadline;  // scheduler time; 0 = waits for ever (InvokeServer)
    };
    std::map<std::uint64_t, Waiting> calls;
    std::uint64_t next_call = 1;
    // Invokes that arrived before their callback was set, by "<id>/<name>".
    std::map<std::string, std::vector<RemoteCall>> unanswered;
};

namespace {

// Most events or invokes kept for a remote nobody listens to; later ones
// are dropped with a warning. The number is ours.
constexpr size_t kMaxWaiting = 256;

RemoteState& state(ScriptVM& vm) {
    if (!vm.remote_state()) vm.remote_state() = std::make_shared<RemoteState>();
    return *vm.remote_state();
}

std::string key_of(const Instance& remote, const char* name) { return remote.id().to_string() + "/" + name; }

std::shared_ptr<RemoteSignal> signal_of(ScriptVM& vm, const Instance& remote, const char* event) {
    std::shared_ptr<RemoteSignal>& s = state(vm).signals[key_of(remote, event)];
    if (!s) s = std::make_shared<RemoteSignal>();
    return s;
}

// Reports once per key that a queue is full.
void overflow(ScriptVM& vm, const std::string& key, const char* what, const Instance& remote) {
    if (state(vm).warned.insert(key).second)
        vm.output(OutputKind::Warning, std::string("Too many ") + what + " for " + full_name(remote) +
                                           " with nothing to answer them; later ones are dropped");
}

// Packs the values from index `first` to the top. Argument count is kept,
// trailing nils included (probe 07).
std::vector<codec::Packed> pack_from(lua_State* L, int first) {
    std::vector<codec::Packed> values;
    for (int i = first; i <= lua_gettop(L); ++i) values.push_back(pack(L, i, PackRules::Remote));
    return values;
}

// Hands a call to the sink, after the side check.
void send(lua_State* L, RemoteCall call, RemoteSide needed, const char* method) {
    RemoteState& s = state(ScriptVM::from(L));
    if (!s.has_sink) luaL_error(L, "%s needs Play's server and client worlds", method);
    if (s.side != needed)
        luaL_error(L, "%s can only be called from the %s", method, needed == RemoteSide::Client ? "client" : "server");
    s.sink(std::move(call));
}

std::shared_ptr<Instance> check_remote(lua_State* L) { return check_instance(L, 1).shared_from_this(); }

std::shared_ptr<Instance> check_player(lua_State* L, const char* method) {
    Instance* player = to_instance(L, 2);
    if (!player || !player->is_a("Player")) luaL_error(L, "%s: player argument must be a Player object", method);
    return player->shared_from_this();
}

// ---- RemoteEvent

int m_fire_server(lua_State* L) {
    RemoteCall call{RemoteCall::To::Server, RemoteCall::Kind::Event, check_remote(L), nullptr, pack_from(L, 2)};
    send(L, std::move(call), RemoteSide::Client, "FireServer");
    return 0;
}

int m_fire_client(lua_State* L) {
    auto player = check_player(L, "FireClient");
    RemoteCall call{RemoteCall::To::Client, RemoteCall::Kind::Event, check_remote(L), player, pack_from(L, 3)};
    send(L, std::move(call), RemoteSide::Server, "FireClient");
    return 0;
}

int m_fire_all_clients(lua_State* L) {
    RemoteCall call{RemoteCall::To::AllClients, RemoteCall::Kind::Event, check_remote(L), nullptr, pack_from(L, 2)};
    send(L, std::move(call), RemoteSide::Server, "FireAllClients");
    return 0;
}

void push_remote_event(lua_State* L, const std::shared_ptr<Instance>& remote, const char* event) {
    ScriptVM& vm = ScriptVM::from(L);
    std::shared_ptr<RemoteSignal> s = signal_of(vm, *remote, event);
    RemoteSignal* raw = s.get();
    std::shared_ptr<RemoteState> st = vm.remote_state();
    std::string key = key_of(*remote, event);
    ConnectFn connect = [raw, st, key](EventHandler handler) {
        Connection c = raw->connect([handler](const ArgPusher& args) { handler(args); });
        // The first handler gets what arrived before it.
        auto it = st->waiting.find(key);
        if (it != st->waiting.end()) {
            std::vector<ArgPusher> waiting = std::move(it->second);
            st->waiting.erase(it);
            for (const ArgPusher& args : waiting) raw->fire(args);
        }
        return c;
    };
    push_signal(L, event, std::move(connect), s);  // the signal value keeps the signal alive
}

void deliver_event(ScriptVM& vm, const RemoteCall& m) {
    const char* event = m.player ? "OnServerEvent" : "OnClientEvent";
    std::shared_ptr<RemoteSignal> s = signal_of(vm, *m.remote, event);
    InstanceRef from(m.player);
    ArgPusher push = [args = m.args, from, has_player = bool(m.player)](lua_State* L) {
        int n = 0;
        if (has_player) {
            push_instance(L, from.get());
            ++n;
        }
        for (const codec::Packed& a : args) push_packed(L, a);
        return n + int(args.size());
    };
    if (s->connection_count() > 0) {
        s->fire(push);
        return;
    }
    std::string key = key_of(*m.remote, event);
    std::vector<ArgPusher>& waiting = state(vm).waiting[key];
    if (waiting.size() < kMaxWaiting) waiting.push_back(std::move(push));
    else overflow(vm, key, event, *m.remote);
}

// ---- RemoteFunction: the calling side

// Sends an Invoke and suspends the calling thread until the reply (or, for
// InvokeClient, the timeout) resumes it through invoke_cont.
int invoke(lua_State* L, RemoteCall call, RemoteSide needed, const char* method, double timeout) {
    if (!lua_isyieldable(L)) luaL_error(L, "%s must be called from a thread that can yield", method);
    ScriptVM& vm = ScriptVM::from(L);
    RemoteState& s = state(vm);
    call.kind = RemoteCall::Kind::Invoke;
    call.call = s.next_call++;
    std::uint64_t id = call.call;
    send(L, std::move(call), needed, method);  // raises before anything is recorded
    lua_settop(L, 0);  // invoke_cont finds only the resume values on the stack
    lua_pushthread(L);
    int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    s.calls[id] = {ref, timeout > 0 ? vm.scheduler().now() + timeout : 0};
    return lua_yield(L, 0);
}

// Resumed with (true, results...) or (false, message).
int invoke_cont(lua_State* L, int) {
    if (!lua_toboolean(L, 1)) {
        lua_remove(L, 1);
        lua_error(L);
    }
    lua_remove(L, 1);
    return lua_gettop(L);
}

int m_invoke_server(lua_State* L) {
    RemoteCall call{RemoteCall::To::Server, RemoteCall::Kind::Invoke, check_remote(L), nullptr, pack_from(L, 2)};
    return invoke(L, std::move(call), RemoteSide::Client, "InvokeServer", 0);
}

int m_invoke_client(lua_State* L) {
    auto player = check_player(L, "InvokeClient");
    RemoteCall call{RemoteCall::To::Client, RemoteCall::Kind::Invoke, check_remote(L), player, pack_from(L, 3)};
    return invoke(L, std::move(call), RemoteSide::Server, "InvokeClient", kInvokeClientTimeout);
}

// Resumes waiting call `id` with ok and the values pushed by `push` (which
// pushes onto the given thread and returns how many).
template <class Push>
void finish_call(ScriptVM& vm, std::uint64_t id, bool ok, Push push) {
    RemoteState& s = state(vm);
    auto it = s.calls.find(id);
    if (it == s.calls.end()) return;  // timed out already
    int ref = it->second.thread_ref;
    s.calls.erase(it);
    lua_State* main = vm.state();
    lua_getref(main, ref);
    lua_State* co = lua_tothread(main, -1);
    lua_pop(main, 1);
    lua_unref(main, ref);
    if (!co || lua_costatus(main, co) != LUA_COSUS || vm.run_stopped(co)) return;
    lua_pushboolean(co, ok);
    int n = push(co);
    vm.scheduler().resume(co, nullptr, n + 1);
}

// ---- RemoteFunction: the answering side

// Runs the callback for an Invoke and sends its results (or error) back.
void answer(ScriptVM& vm, const RemoteCall& m, const char* callback) {
    lua_State* main = vm.state();
    lua_State* co = lua_newthread(main);
    int pin = lua_ref(main, -1);  // until the scheduler pins it in resume
    lua_pop(main, 1);
    push_callback(co, *m.remote, callback);
    int nargs = 0;
    if (m.player) {
        push_instance(co, m.player.get());
        ++nargs;
    }
    for (const codec::Packed& a : m.args) push_packed(co, a);
    nargs += int(m.args.size());

    RemoteState& s = state(vm);
    RemoteCall reply;
    reply.to = s.side == RemoteSide::Server ? RemoteCall::To::Client : RemoteCall::To::Server;
    reply.kind = RemoteCall::Kind::Reply;
    reply.call = m.call;
    std::shared_ptr<RemoteState> st = vm.remote_state();
    vm.scheduler().on_finish(co, [st, reply](lua_State* done, int status) mutable {
        if (status == LUA_OK) {
            try {
                reply.args = pack_from(done, 1);
            } catch (...) {  // a return value the rules refuse (a cyclic table)
                reply.ok = false;
                const char* e = lua_tostring(done, -1);
                reply.args = {codec::Packed{std::string(e ? e : "could not send the return values")}};
            }
        } else {
            reply.ok = false;
            const char* e = status == TaskScheduler::kRunStopped ? nullptr : lua_tostring(done, -1);
            reply.args = {codec::Packed{std::string(e ? e : "the callback was stopped")}};
        }
        if (st->has_sink) st->sink(std::move(reply));
    });
    vm.scheduler().resume(co, nullptr, nargs);
    lua_unref(main, pin);
}

void deliver_invoke(ScriptVM& vm, const RemoteCall& m) {
    const char* callback = m.player ? "OnServerInvoke" : "OnClientInvoke";
    lua_State* main = vm.state();
    bool set = push_callback(main, *m.remote, callback);
    lua_pop(main, 1);
    if (set) {
        answer(vm, m, callback);
        return;
    }
    // Kept until a callback is set, as the reference engine does.
    std::string key = key_of(*m.remote, callback);
    std::vector<RemoteCall>& waiting = state(vm).unanswered[key];
    if (waiting.size() < kMaxWaiting) waiting.push_back(m);
    else overflow(vm, key, callback, *m.remote);
}

// A callback was set: answer what waited for it.
void callback_set(lua_State* L, const std::shared_ptr<Instance>& remote, const char* callback) {
    ScriptVM& vm = ScriptVM::from(L);
    RemoteState& s = state(vm);
    auto it = s.unanswered.find(key_of(*remote, callback));
    if (it == s.unanswered.end()) return;
    lua_State* main = vm.state();
    bool set = push_callback(main, *remote, callback);
    lua_pop(main, 1);
    if (!set) return;  // set to nil
    std::vector<RemoteCall> waiting = std::move(it->second);
    s.unanswered.erase(it);
    for (const RemoteCall& m : waiting) answer(vm, m, callback);
}

const luaL_Reg kEventMethods[] = {{"FireServer", m_fire_server},
                                  {"FireClient", m_fire_client},
                                  {"FireAllClients", m_fire_all_clients},
                                  {nullptr, nullptr}};

}  // namespace

void set_remote_sink(ScriptVM& vm, RemoteSide side, RemoteSink sink) {
    RemoteState& s = state(vm);
    s.has_sink = true;
    s.side = side;
    s.sink = std::move(sink);
}

void deliver_remote(ScriptVM& vm, const RemoteCall& m) {
    switch (m.kind) {
        case RemoteCall::Kind::Event: deliver_event(vm, m); break;
        case RemoteCall::Kind::Invoke: deliver_invoke(vm, m); break;
        case RemoteCall::Kind::Reply:
            finish_call(vm, m.call, m.ok, [&](lua_State* co) {
                for (const codec::Packed& a : m.args) push_packed(co, a);
                return int(m.args.size());
            });
            break;
    }
}

void expire_remote_calls(ScriptVM& vm) {
    RemoteState& s = state(vm);
    std::vector<std::uint64_t> expired;
    for (const auto& [id, w] : s.calls)
        if (w.deadline > 0 && vm.scheduler().now() >= w.deadline) expired.push_back(id);
    for (std::uint64_t id : expired)
        finish_call(vm, id, false, [](lua_State* co) {
            lua_pushstring(co, "InvokeClient timed out: the client did not answer within 30 seconds");
            return 1;
        });
}

void register_remote_api(lua_State* L) {
    add_class_methods(L, "BaseRemoteEvent", kEventMethods);
    add_class_event(L, "BaseRemoteEvent", "OnServerEvent",
                    [](lua_State* L, const std::shared_ptr<Instance>& i) { push_remote_event(L, i, "OnServerEvent"); });
    add_class_event(L, "BaseRemoteEvent", "OnClientEvent",
                    [](lua_State* L, const std::shared_ptr<Instance>& i) { push_remote_event(L, i, "OnClientEvent"); });
    add_class_method_k(L, "RemoteFunction", "InvokeServer", m_invoke_server, invoke_cont);
    add_class_method_k(L, "RemoteFunction", "InvokeClient", m_invoke_client, invoke_cont);
    add_class_callback(L, "RemoteFunction", "OnServerInvoke",
                       [](lua_State* L, const std::shared_ptr<Instance>& i) { callback_set(L, i, "OnServerInvoke"); });
    add_class_callback(L, "RemoteFunction", "OnClientInvoke",
                       [](lua_State* L, const std::shared_ptr<Instance>& i) { callback_set(L, i, "OnClientInvoke"); });
}

}  // namespace goblocks::script
