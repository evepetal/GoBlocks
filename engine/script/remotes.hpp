// RemoteEvent, UnreliableRemoteEvent and RemoteFunction as scripts see them
// (docs/design/0010-server-and-client-worlds.md). A script's Fire or
// Invoke call packs its arguments (PackRules::Remote) and hands them to the
// VM's remote sink; the embedder carries them to the other world's VM, a
// step later, and calls deliver_remote there. This module never sees the
// other world: Play's remote bus (engine/replication) moves the messages.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "engine/codec/packed.hpp"
#include "engine/core/instance.hpp"

namespace goblocks::script {

class ScriptVM;

// One message between the worlds.
struct RemoteCall {
    enum class To { Server, Client, AllClients };
    enum class Kind {
        Event,   // Fire*: args are the event's arguments
        Invoke,  // Invoke*: args are the arguments; `call` names the call
        Reply,   // the answer to Invoke `call`: its results, or when !ok
                 // one string, the error
    };
    To to = To::Server;
    Kind kind = Kind::Event;
    std::shared_ptr<Instance> remote;  // Event, Invoke: in the sender's world
    std::shared_ptr<Instance> player;  // sending to the client: the target; nullptr otherwise
    std::vector<codec::Packed> args;   // instances still point into the sender's world
    std::uint64_t call = 0;
    bool ok = true;
};
using RemoteSink = std::function<void(RemoteCall)>;

// Which side a VM plays for remotes. FireServer and InvokeServer work only
// on a client, the others only on the server, as in the reference engine.
// A VM with no sink (tests, plugins) refuses every Fire and Invoke call.
enum class RemoteSide { Server, Client };
void set_remote_sink(ScriptVM& vm, RemoteSide side, RemoteSink sink);

// Takes in a message from the other world. Instances in it must already
// point into vm's world (nil where it has none). Events fire OnServerEvent
// (player first) or OnClientEvent. Invokes run OnServerInvoke or
// OnClientInvoke and send a Reply through the sink when it returns.
// Replies resume the thread that invoked.
void deliver_remote(ScriptVM& vm, const RemoteCall& message);

// How long InvokeClient waits for the client before the call fails, so a
// client that never answers cannot hang the server. Our number: the
// reference engine gives none (research/datastores-remotes.md).
inline constexpr double kInvokeClientTimeout = 30.0;
// Fails every InvokeClient call older than kInvokeClientTimeout. Call once
// per step on the server VM.
void expire_remote_calls(ScriptVM& vm);

}  // namespace goblocks::script
