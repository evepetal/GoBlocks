#include "collision_groups.hpp"

#include <algorithm>
#include <cstdio>

#include "error.hpp"

namespace goblocks {

namespace {

// Our storage keeps one group per line, so a name may not hold a line break.
void check_name(std::string_view name) {
    if (name.empty()) throw Error("Collision group name cannot be empty");
    if (name.find_first_of("\r\n") != std::string_view::npos)
        throw Error("Collision group name cannot contain a line break");
}

}  // namespace

CollisionGroups::CollisionGroups() { groups_.push_back({0, ~0u, std::string(kDefault)}); }

CollisionGroups CollisionGroups::parse(std::string_view text) {
    CollisionGroups out;
    while (!text.empty()) {
        size_t end = text.find('\n');
        std::string line(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        int id = -1, name_at = 0;
        unsigned long mask = 0;
        if (std::sscanf(line.c_str(), "%d %lx %n", &id, &mask, &name_at) < 2 || name_at == 0) continue;
        std::string name = line.substr(static_cast<size_t>(name_at));
        if (id < 0 || id >= kMax || name.empty()) continue;
        if (id == 0) {
            out.groups_[0].mask = static_cast<uint32_t>(mask);
            continue;
        }
        bool taken = std::any_of(out.groups_.begin(), out.groups_.end(),
                                 [&](const CollisionGroup& g) { return g.id == id || g.name == name; });
        if (!taken) out.groups_.push_back({id, static_cast<uint32_t>(mask), name});
    }
    std::sort(out.groups_.begin(), out.groups_.end(),
              [](const CollisionGroup& a, const CollisionGroup& b) { return a.id < b.id; });
    // Masks must agree both ways; where they don't, the pair collides.
    for (auto& a : out.groups_)
        for (auto& b : out.groups_)
            if (out.collides(a.id, b.id) != out.collides(b.id, a.id)) {
                a.mask |= 1u << b.id;
                b.mask |= 1u << a.id;
            }
    return out;
}

std::string CollisionGroups::format() const {
    if (groups_.size() == 1 && groups_[0].mask == ~0u) return "";
    std::string out;
    char head[32];
    for (const auto& g : groups_) {
        std::snprintf(head, sizeof head, "%d %08x ", g.id, g.mask);
        out += head + g.name + "\n";
    }
    return out;
}

const CollisionGroup* CollisionGroups::find(std::string_view name) const {
    for (const auto& g : groups_)
        if (g.name == name) return &g;
    return nullptr;
}

int CollisionGroups::id_of(std::string_view name) const {
    const CollisionGroup* g = find(name);
    return g ? g->id : 0;
}

bool CollisionGroups::collides(int a, int b) const {
    for (const auto& g : groups_)
        if (g.id == a) return (g.mask >> b) & 1u;
    return true;
}

const CollisionGroup& CollisionGroups::must_find(std::string_view name) const {
    if (const CollisionGroup* g = find(name)) return *g;
    throw Error("Collision group \"" + std::string(name) + "\" is not registered");
}

void CollisionGroups::add(std::string_view name) {
    check_name(name);
    if (find(name)) return;
    int id = 0;
    while (std::any_of(groups_.begin(), groups_.end(), [&](const CollisionGroup& g) { return g.id == id; })) ++id;
    if (id >= kMax) throw Error("Cannot register more than " + std::to_string(kMax) + " collision groups");
    // A new group collides with everything, itself included.
    for (auto& g : groups_) g.mask |= 1u << id;
    groups_.push_back({id, ~0u, std::string(name)});
    std::sort(groups_.begin(), groups_.end(),
              [](const CollisionGroup& a, const CollisionGroup& b) { return a.id < b.id; });
}

void CollisionGroups::remove(std::string_view name) {
    if (name == kDefault) throw Error("Cannot unregister the Default collision group");
    auto it = std::find_if(groups_.begin(), groups_.end(), [&](const CollisionGroup& g) { return g.name == name; });
    if (it == groups_.end()) return;
    groups_.erase(it);  // add() resets the freed id's bit everywhere
}

void CollisionGroups::rename(std::string_view from, std::string_view to) {
    if (from == kDefault) throw Error("Cannot rename the Default collision group");
    check_name(to);
    const CollisionGroup& g = must_find(from);
    if (from == to) return;
    if (find(to)) throw Error("Collision group \"" + std::string(to) + "\" is already registered");
    const_cast<CollisionGroup&>(g).name = std::string(to);
}

void CollisionGroups::set_collidable(std::string_view a, std::string_view b, bool collide) {
    auto& ga = const_cast<CollisionGroup&>(must_find(a));
    auto& gb = const_cast<CollisionGroup&>(must_find(b));
    uint32_t bit_a = 1u << ga.id, bit_b = 1u << gb.id;
    if (collide) {
        ga.mask |= bit_b;
        gb.mask |= bit_a;
    } else {
        ga.mask &= ~bit_b;
        gb.mask &= ~bit_a;
    }
}

bool CollisionGroups::are_collidable(std::string_view a, std::string_view b) const {
    return collides(must_find(a).id, must_find(b).id);
}

}  // namespace goblocks
