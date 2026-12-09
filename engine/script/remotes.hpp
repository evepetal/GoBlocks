// RemoteEvent and UnreliableRemoteEvent as scripts see them
// (docs/design/0010-server-and-client-worlds.md). A script's Fire call
// packs its arguments (PackRules::Remote) and hands them to the VM's
// remote sink; the embedder carries them to the other world's VM, a frame
// later, and calls deliver_remote there. This module never sees the other
// world: Play's remote bus (engine/replication) moves the messages.
#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "engine/codec/packed.hpp"
#include "engine/core/instance.hpp"

namespace goblocks::script {

class ScriptVM;

// One Fire call, as it leaves the sending VM.
struct RemoteCall {
    enum class To { Server, Client, AllClients };
    To to = To::Server;
    std::shared_ptr<Instance> remote;  // in the sender's world
    std::shared_ptr<Instance> player;  // FireClient's target; nullptr otherwise
    std::vector<codec::Packed> args;   // instances still point into the sender's world
};
using RemoteSink = std::function<void(RemoteCall)>;

// Which side a VM plays for remotes. FireServer works only on a client,
// FireClient and FireAllClients only on the server, as in the reference
// engine. A VM with no sink (tests, plugins) refuses every Fire call.
enum class RemoteSide { Server, Client };
void set_remote_sink(ScriptVM& vm, RemoteSide side, RemoteSink sink);

// Fires the remote's event in vm: OnServerEvent(player, args...) when
// `player` is set, otherwise OnClientEvent(args...). Instances in args
// must already point into vm's world (nil where it has none).
void deliver_remote(ScriptVM& vm, const std::shared_ptr<Instance>& remote, const std::shared_ptr<Instance>& player,
                    const std::vector<codec::Packed>& args);

}  // namespace goblocks::script
