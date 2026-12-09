// Server-to-client replication inside one Play session
// (docs/design/0010-server-and-client-worlds.md).
//
// Play runs a server world and a client world. The client world starts as
// a copy of the server world without its server-only containers, and every
// copy keeps the InstanceId of its server twin, so an id names the same
// object on both sides. The Replicator watches the server world and copies
// its changes to the client world once per frame, in flush(). Nothing goes
// back: a change made on the client stays there until the server changes
// the same thing again, as in the reference engine.
//
// One thread only (the engine's main loop).
#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/core/instance.hpp"
#include "engine/core/instance_id.hpp"

namespace goblocks::replication {

// True for the containers the client never sees: ServerStorage and
// ServerScriptService.
bool server_only(const Instance& inst);

// True when inst is in `server` and not inside a server-only container.
bool replicated(const Instance& inst, const Instance& server);

class Replicator {
public:
    // Makes the client world from `server` and starts watching the server.
    explicit Replicator(std::shared_ptr<Instance> server);
    ~Replicator();
    Replicator(const Replicator&) = delete;
    Replicator& operator=(const Replicator&) = delete;

    const std::shared_ptr<Instance>& client() const { return client_; }

    // Copies every server change since the last flush to the client:
    // instances added, moved and removed first, in the order they
    // happened, then property and attribute values.
    void flush();

    // The client twin of a server instance, or the server twin of a
    // client instance (by id). nullptr when the other side has none.
    Instance* client_twin(const Instance& server_inst) const;
    Instance* server_twin(const Instance& client_inst) const;

private:
    void watch(Instance& inst);
    void unwatch(Instance& inst);
    // Records inst and its descendants in an id index.
    using IdIndex = std::unordered_map<InstanceId, std::weak_ptr<Instance>, InstanceIdHash>;
    static void index(Instance& inst, IdIndex& by_id);
    // Points every reference in a new client copy that leads out of the
    // copy at the client twin (nil where the client has none).
    void map_references(Instance& node, const Instance& copy_root);
    Value to_client(const Value& v) const;
    void apply_move(Instance& server_inst);
    // Detaches a client copy whose server twin left the replicated tree.
    void remove_twin(Instance& client_inst);

    std::shared_ptr<Instance> server_;
    std::shared_ptr<Instance> client_;
    IdIndex server_by_id_;
    IdIndex client_by_id_;
    std::unordered_map<Instance*, std::vector<Connection>> watched_;

    // Changes waiting for flush. Server instances are held weakly: one
    // destroyed before the flush only needs its twin removed.
    struct Move {
        std::weak_ptr<Instance> inst;
        InstanceId id;  // kept for an instance destroyed before the flush
    };
    std::vector<Move> moved_;  // ChildAdded / ChildRemoved, in order
    struct Change {
        std::weak_ptr<Instance> inst;
        std::string name;
        bool attribute;
    };
    std::vector<Change> changes_;
};

}  // namespace goblocks::replication
