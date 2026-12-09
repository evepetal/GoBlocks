// RemoteEvent and UnreliableRemoteEvent: FireServer, FireClient,
// FireAllClients, OnServerEvent and OnClientEvent. See remotes.hpp.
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
};

// Most events kept for a remote nobody listens to; later ones are dropped
// with a warning. The number is ours.
constexpr size_t kMaxWaiting = 256;

namespace {

RemoteState& state(ScriptVM& vm) {
    if (!vm.remote_state()) vm.remote_state() = std::make_shared<RemoteState>();
    return *vm.remote_state();
}

std::string key_of(const Instance& remote, const char* event) { return remote.id().to_string() + "/" + event; }

std::shared_ptr<RemoteSignal> signal_of(ScriptVM& vm, const Instance& remote, const char* event) {
    std::shared_ptr<RemoteSignal>& s = state(vm).signals[key_of(remote, event)];
    if (!s) s = std::make_shared<RemoteSignal>();
    return s;
}

// Packs the arguments from index `first` on. Argument count is kept,
// trailing nils included (probe 07).
std::vector<codec::Packed> pack_args(lua_State* L, int first) {
    std::vector<codec::Packed> args;
    for (int i = first; i <= lua_gettop(L); ++i) args.push_back(pack(L, i, PackRules::Remote));
    return args;
}

// Hands a call to the sink, after the side check.
void send(lua_State* L, RemoteCall call, RemoteSide needed, const char* method) {
    RemoteState& s = state(ScriptVM::from(L));
    if (!s.has_sink) luaL_error(L, "%s needs Play's server and client worlds", method);
    if (s.side != needed)
        luaL_error(L, "%s can only be called from the %s", method, needed == RemoteSide::Client ? "client" : "server");
    s.sink(std::move(call));
}

std::shared_ptr<Instance> check_remote(lua_State* L) {
    Instance& self = check_instance(L, 1);
    return self.shared_from_this();
}

int m_fire_server(lua_State* L) {
    RemoteCall call{RemoteCall::To::Server, check_remote(L), nullptr, pack_args(L, 2)};
    send(L, std::move(call), RemoteSide::Client, "FireServer");
    return 0;
}

int m_fire_client(lua_State* L) {
    Instance* player = to_instance(L, 2);
    if (!player || !player->is_a("Player")) luaL_error(L, "FireClient: player argument must be a Player object");
    RemoteCall call{RemoteCall::To::Client, check_remote(L), player->shared_from_this(), pack_args(L, 3)};
    send(L, std::move(call), RemoteSide::Server, "FireClient");
    return 0;
}

int m_fire_all_clients(lua_State* L) {
    RemoteCall call{RemoteCall::To::AllClients, check_remote(L), nullptr, pack_args(L, 2)};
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

const luaL_Reg kMethods[] = {{"FireServer", m_fire_server},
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

void deliver_remote(ScriptVM& vm, const std::shared_ptr<Instance>& remote, const std::shared_ptr<Instance>& player,
                    const std::vector<codec::Packed>& args) {
    const char* event = player ? "OnServerEvent" : "OnClientEvent";
    std::shared_ptr<RemoteSignal> s = signal_of(vm, *remote, event);
    InstanceRef from(player);
    ArgPusher push = [args, from, has_player = bool(player)](lua_State* L) {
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
    std::vector<ArgPusher>& waiting = state(vm).waiting[key_of(*remote, event)];
    if (waiting.size() < kMaxWaiting) waiting.push_back(std::move(push));
    else if (state(vm).warned.insert(key_of(*remote, event)).second)
        vm.output(OutputKind::Warning, std::string("Too many ") + event + " events for " + full_name(*remote) +
                                           " with nothing connected; later ones are dropped");
}

void register_remote_api(lua_State* L) {
    add_class_methods(L, "BaseRemoteEvent", kMethods);
    add_class_event(L, "BaseRemoteEvent", "OnServerEvent",
                    [](lua_State* L, const std::shared_ptr<Instance>& i) { push_remote_event(L, i, "OnServerEvent"); });
    add_class_event(L, "BaseRemoteEvent", "OnClientEvent",
                    [](lua_State* L, const std::shared_ptr<Instance>& i) { push_remote_event(L, i, "OnClientEvent"); });
}

}  // namespace goblocks::script
