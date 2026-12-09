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

void RemoteBus::deliver(std::vector<RemoteMessage>& queue, const Replicator& replicator, bool to_server,
                        const Deliver& deliver) {
    std::vector<RemoteMessage> batch = std::move(queue);  // sends from handlers wait for the next call
    queue.clear();
    auto twin = [&](const Instance& i) {
        return to_server ? replicator.server_twin(i) : replicator.client_twin(i);
    };
    // A sender's instance may have been destroyed since it was sent; then
    // only its own shared_ptr here keeps it, and it has no twin anyway.
    auto move = [&](std::shared_ptr<Instance>& i) {
        Instance* there = i ? twin(*i) : nullptr;
        i = there ? there->shared_from_this() : nullptr;
    };
    for (RemoteMessage& m : batch) {
        if (m.kind != RemoteMessage::Kind::Reply) {
            move(m.remote);
            if (!m.remote) continue;
            if (to_server) {
                move(m.player);
                if (!m.player) continue;  // the player left
            } else {
                m.player = nullptr;
            }
        }
        for (auto& a : m.args) move_instances(a, twin);
        deliver(m);
    }
}

void RemoteBus::deliver_to_server(const Replicator& r, const Deliver& d) { deliver(to_server_, r, true, d); }
void RemoteBus::deliver_to_client(const Replicator& r, const Deliver& d) { deliver(to_client_, r, false, d); }

}  // namespace goblocks::replication
