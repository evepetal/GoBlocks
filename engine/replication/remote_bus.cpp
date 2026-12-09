#include "remote_bus.hpp"

namespace goblocks::replication {

namespace {

// Swaps every instance in p for its twin in the receiving world, or nil.
template <class Twin>
void move_instances(codec::Packed& p, const Twin& twin) {
    if (auto* v = std::get_if<Value>(&p.data)) {
        if (auto* ref = std::get_if<InstanceRef>(v)) {
            Instance* there = ref->get() ? twin(*ref->get()) : nullptr;
            if (there) *ref = InstanceRef(there);
            else p.data = Nil{};
        }
    } else if (auto* t = std::get_if<codec::PackedTable>(&p.data)) {
        for (auto& item : t->array) move_instances(item, twin);
        // In a table, a field whose instance is missing disappears (probe 07).
        std::erase_if(t->fields, [&](auto& field) {
            move_instances(field.second, twin);
            return std::holds_alternative<Nil>(field.second.data);
        });
    }
}

}  // namespace

void RemoteBus::send_to_server(const Instance& remote, const Instance& player, std::vector<codec::Packed> args) {
    to_server_.push_back({std::const_pointer_cast<Instance>(remote.shared_from_this()),
                          std::const_pointer_cast<Instance>(player.shared_from_this()), std::move(args)});
}

void RemoteBus::send_to_client(const Instance& remote, std::vector<codec::Packed> args) {
    to_client_.push_back({std::const_pointer_cast<Instance>(remote.shared_from_this()), {}, std::move(args)});
}

void RemoteBus::deliver(std::vector<Queued>& queue, const Replicator& replicator, bool to_server,
                        const Deliver& deliver) {
    std::vector<Queued> batch = std::move(queue);  // sends from handlers wait for the next call
    queue.clear();
    auto twin = [&](const Instance& i) {
        return to_server ? replicator.server_twin(i) : replicator.client_twin(i);
    };
    for (Queued& q : batch) {
        std::shared_ptr<Instance> sent_remote = q.remote.lock();
        Instance* remote = sent_remote ? twin(*sent_remote) : nullptr;
        if (!remote) continue;
        RemoteMessage m;
        m.remote = remote->shared_from_this();
        if (to_server) {
            std::shared_ptr<Instance> sent_player = q.player.lock();
            Instance* player = sent_player ? twin(*sent_player) : nullptr;
            if (!player) continue;  // the player left
            m.player = player->shared_from_this();
        }
        for (auto& a : q.args) move_instances(a, twin);
        m.args = std::move(q.args);
        deliver(m);
    }
}

void RemoteBus::deliver_to_server(const Replicator& r, const Deliver& d) { deliver(to_server_, r, true, d); }
void RemoteBus::deliver_to_client(const Replicator& r, const Deliver& d) { deliver(to_client_, r, false, d); }

}  // namespace goblocks::replication
