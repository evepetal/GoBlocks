// The loopback queue remotes travel on between Play's server world and
// client world (docs/design/0010-server-and-client-worlds.md). A message
// waits in its queue until the frame's delivery point, so a Fire or Invoke
// call is never received in the step it was sent. On delivery, every
// instance in the message is swapped for its twin in the receiving world,
// or nil where that world has none (Studio probe 07).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "engine/codec/packed.hpp"
#include "engine/core/instance.hpp"
#include "replicator.hpp"

namespace goblocks::replication {

struct RemoteMessage {
    enum class Kind { Event, Invoke, Reply };  // as script::RemoteCall::Kind
    Kind kind = Kind::Event;
    std::shared_ptr<Instance> remote;  // Event, Invoke; nullptr for a Reply
    std::shared_ptr<Instance> player;  // to the server: who sent it (not for a Reply)
    std::vector<codec::Packed> args;
    std::uint64_t call = 0;  // Invoke, Reply
    bool ok = true;          // Reply
};
using Deliver = std::function<void(const RemoteMessage&)>;

class RemoteBus {
public:
    // Queue a message. Its instances point into the sending world. With
    // one client, every message to the client reaches it.
    void send_to_server(RemoteMessage m) { to_server_.push_back(std::move(m)); }
    void send_to_client(RemoteMessage m) { to_client_.push_back(std::move(m)); }

    // Hands each queued message to `deliver`, oldest first, with its
    // instances moved into the receiving world. An Event or Invoke whose
    // remote (or sending player) has no twin there is dropped, as the
    // receiver cannot see it. Messages sent while delivering wait for the
    // next call. The replicator matches the twins.
    void deliver_to_server(const Replicator& replicator, const Deliver& deliver);
    void deliver_to_client(const Replicator& replicator, const Deliver& deliver);

private:
    static void deliver(std::vector<RemoteMessage>& queue, const Replicator& replicator, bool to_server,
                        const Deliver& deliver);
    std::vector<RemoteMessage> to_server_;
    std::vector<RemoteMessage> to_client_;
};

}  // namespace goblocks::replication
