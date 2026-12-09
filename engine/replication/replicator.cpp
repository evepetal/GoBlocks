#include "replicator.hpp"

#include "engine/core/reflection.hpp"

namespace goblocks::replication {

namespace {

// Gives every instance of `copy` the id of the instance at the same place
// in `original`. clone() keeps child order, so the trees line up.
void copy_ids(const Instance& original, Instance& copy) {
    copy.set_id(original.id());
    const auto& a = original.children();
    const auto& b = copy.children();
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) copy_ids(*a[i], *b[i]);
}

Instance* lookup(const std::unordered_map<InstanceId, std::weak_ptr<Instance>, InstanceIdHash>& by_id,
                 const InstanceId& id) {
    auto it = by_id.find(id);
    return it == by_id.end() ? nullptr : it->second.lock().get();
}

}  // namespace

bool server_only(const Instance& inst) {
    return inst.is_a("ServerStorage") || inst.is_a("ServerScriptService");
}

bool replicated(const Instance& inst, const Instance& server) {
    for (const Instance* i = &inst; i; i = i->parent()) {
        if (i == &server) return true;
        if (server_only(*i)) return false;
    }
    return false;  // not in this world
}

Replicator::Replicator(std::shared_ptr<Instance> server) : server_(std::move(server)) {
    client_ = server_->clone(Access::Engine);
    copy_ids(*server_, *client_);
    // Server-only containers leave the copy; references into them die
    // with them, which is what the client sees in the reference engine.
    std::vector<std::shared_ptr<Instance>> children = client_->children();
    for (const auto& c : children)
        if (server_only(*c)) c->set_parent(nullptr);
    index(*client_, client_by_id_);
    watch(*server_);
}

Replicator::~Replicator() {
    for (auto& [inst, connections] : watched_)
        for (Connection& c : connections) c.disconnect();
}

void Replicator::index(Instance& inst, IdIndex& by_id) {
    by_id[inst.id()] = inst.weak_from_this();
    for (const auto& c : inst.children()) index(*c, by_id);
}

void Replicator::remove_twin(Instance& c) {
    // Out of the index first: a client script may still hold the copy, and
    // if the server instance comes back it gets a fresh one.
    std::vector<Instance*> pending{&c};
    while (!pending.empty()) {
        Instance* i = pending.back();
        pending.pop_back();
        client_by_id_.erase(i->id());
        for (const auto& child : i->children()) pending.push_back(child.get());
    }
    c.set_parent(nullptr);
}

Instance* Replicator::client_twin(const Instance& server_inst) const { return lookup(client_by_id_, server_inst.id()); }
Instance* Replicator::server_twin(const Instance& client_inst) const { return lookup(server_by_id_, client_inst.id()); }

void Replicator::watch(Instance& inst) {
    if (watched_.count(&inst)) return;
    server_by_id_[inst.id()] = inst.weak_from_this();
    std::vector<Connection>& connections = watched_[&inst];
    connections.push_back(inst.child_added().connect([this](Instance* child) {
        if (!replicated(*child, *server_)) return;  // into a server-only container
        moved_.push_back({child->weak_from_this(), child->id()});
        watch(*child);
    }));
    connections.push_back(inst.child_removed().connect([this](Instance* child) {
        moved_.push_back({child->weak_from_this(), child->id()});
        if (!replicated(*child, *server_)) unwatch(*child);  // a move inside fires ChildAdded next
    }));
    Instance* self = &inst;
    connections.push_back(inst.changed().connect([this, self](const std::string& prop) {
        if (prop != "Parent") changes_.push_back({self->weak_from_this(), prop, false});
    }));
    connections.push_back(inst.attribute_changed().connect([this, self](const std::string& name) {
        changes_.push_back({self->weak_from_this(), name, true});
    }));
    for (const auto& child : inst.children())
        if (!server_only(*child)) watch(*child);
}

void Replicator::unwatch(Instance& inst) {
    for (const auto& child : inst.children()) unwatch(*child);
    auto it = watched_.find(&inst);
    if (it == watched_.end()) return;
    for (Connection& c : it->second) c.disconnect();
    watched_.erase(it);
}

Value Replicator::to_client(const Value& v) const {
    if (auto* ref = std::get_if<InstanceRef>(&v)) {
        Instance* target = ref->get();
        return InstanceRef{target ? client_twin(*target) : nullptr};
    }
    return v;
}

void Replicator::map_references(Instance& node, const Instance& copy_root) {
    const Reflection& r = Reflection::get();
    for (const api::PropInfo* p : r.properties(node.class_info())) {
        if (p->type != api::ValueType::Ref || std::string_view(p->name) == "Parent") continue;
        Value v = node.get(p->name, Access::Engine);
        auto* ref = std::get_if<InstanceRef>(&v);  // an empty reference reads as Nil
        Instance* target = ref ? ref->get() : nullptr;
        if (!target) continue;
        // clone() already pointed references inside the copy at the copy.
        bool inside = false;
        for (const Instance* i = target; i && !inside; i = i->parent()) inside = i == &copy_root;
        if (inside) continue;
        node.set(p->name, InstanceRef{client_twin(*target)}, Access::Engine);
    }
    for (const auto& c : node.children()) map_references(*c, copy_root);
}

void Replicator::apply_move(Instance& s) {
    Instance* c = client_twin(s);
    Instance* target = nullptr;
    if (s.parent() && replicated(s, *server_)) target = client_twin(*s.parent());
    if (!target) {
        if (c) remove_twin(*c);
        return;
    }
    if (c) {
        if (c->parent() != target) c->set_parent(target);
        return;
    }
    std::shared_ptr<Instance> copy = s.clone(Access::Engine);
    copy_ids(s, *copy);
    index(*copy, client_by_id_);
    map_references(*copy, *copy);
    copy->set_parent(target);
}

void Replicator::flush() {
    // Handlers fired below run on the client world; anything they do to the
    // server lands in fresh lists for the next flush.
    std::vector<Move> moved = std::move(moved_);
    std::vector<Change> changes = std::move(changes_);
    moved_.clear();
    changes_.clear();

    for (const Move& m : moved) {
        if (std::shared_ptr<Instance> s = m.inst.lock()) {
            apply_move(*s);
        } else if (Instance* c = lookup(client_by_id_, m.id)) {
            remove_twin(*c);  // destroyed on the server
        }
    }
    for (const Change& ch : changes) {
        std::shared_ptr<Instance> s = ch.inst.lock();
        Instance* c = s ? client_twin(*s) : nullptr;
        if (!c) continue;
        if (ch.attribute) c->set_attribute(ch.name, to_client(s->get_attribute(ch.name)));
        else c->set(ch.name, to_client(s->get(ch.name, Access::Engine)), Access::Engine);
    }
}

}  // namespace goblocks::replication
