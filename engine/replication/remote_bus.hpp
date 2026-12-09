// The loopback queue remotes travel on between Play's server world and
// client world (docs/design/0010-server-and-client-worlds.md). A message
// waits in its queue until the frame's delivery point, so a Fire call is
// never received in the frame it was sent. On delivery, every instance
// in the message is swapped for its twin in the receiving world, or nil
// where that world has none (Studio probe 07).
#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "engine/codec/packed.hpp"
#include "engine/core/instance.hpp"
#include "replicator.hpp"

namespace goblocks::replication {

struct RemoteMessage {
    std::shared_ptr<Instance> remote;  // the RemoteEvent, in the receiving world
    std::shared_ptr<Instance> player;  // to the server: who sent it; to the client: nullptr
    std::vector<codec::Packed> args;   // instances already in the receiving world
};
using Deliver = std::function<void(const RemoteMessage&)>;

class RemoteBus {
public:
    // Queue a message from the client world (FireServer). `player` is the
    // client's Player; remote and args point into the client world.
    void send_to_server(const Instance& remote, const Instance& player, std::vector<codec::Packed> args);
    // Queue a message from the server world (FireClient, FireAllClients).
    // With one client, both reach it; FireClient to another player is
    // dropped.
    void send_to_client(const Instance& remote, std::vector<codec::Packed> args);

    // Hands each queued message to `deliver`, oldest first, with its
    // instances moved into the receiving world. A message whose remote has
    // no twin there is dropped, as the receiver cannot see that remote.
    // Messages sent while delivering wait for the next call. The
    // replicator matches the twins.
    void deliver_to_server(const Replicator& replicator, const Deliver& deliver);
    void deliver_to_client(const Replicator& replicator, const Deliver& deliver);

private:
    // Instances stay as they were sent, in the sender's world, until
    // delivery; one destroyed in between arrives as nil.
    struct Queued {
        std::weak_ptr<Instance> remote;
        std::weak_ptr<Instance> player;
        std::vector<codec::Packed> args;
    };
    static void deliver(std::vector<Queued>& queue, const Replicator& replicator, bool to_server,
                        const Deliver& deliver);
    std::vector<Queued> to_server_;
    std::vector<Queued> to_client_;
};

}  // namespace goblocks::replication
