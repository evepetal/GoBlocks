#include "assemblies.hpp"

#include <algorithm>
#include <numeric>
#include <unordered_map>

#include "engine/geometry/cframe_math.hpp"

namespace goblocks::physics {

namespace {

bool get_bool(const Instance& i, const char* prop) {
    Value v = i.get(prop, Access::Engine);
    auto* b = std::get_if<bool>(&v);
    return b && *b;
}

int64_t get_int(const Instance& i, const char* prop) {
    Value v = i.get(prop, Access::Engine);
    if (auto* n = std::get_if<int64_t>(&v)) return *n;
    if (auto* d = std::get_if<double>(&v)) return static_cast<int64_t>(*d);
    return 0;
}

float largest_face_area(const Instance& part) {
    Value v = part.get("Size", Access::Engine);
    auto* s = std::get_if<Vector3>(&v);
    if (!s) return 0;
    return std::max({s->x * s->y, s->y * s->z, s->x * s->z});
}

// Union-find over part indices: the classic way to merge "connected by a
// link" into groups in near-linear time.
struct Groups {
    std::vector<size_t> up;
    explicit Groups(size_t n) : up(n) { std::iota(up.begin(), up.end(), size_t{0}); }
    size_t find(size_t i) {
        while (up[i] != i) i = up[i] = up[up[i]];
        return i;
    }
    void join(size_t a, size_t b) { up[find(a)] = find(b); }
};

}  // namespace

Instance* choose_root(const std::vector<Instance*>& parts) {
    Instance* best = nullptr;
    // Compare as a tuple: earlier fields win, later ones break ties.
    auto key = [](const Instance& p) {
        return std::tuple(get_bool(p, "Anchored"), !get_bool(p, "Massless"),
                          get_int(p, "RootPriority"), largest_face_area(p));
    };
    for (Instance* p : parts)
        if (!best || key(*p) > key(*best)) best = p;
    return best;
}

std::vector<Assembly> build_assemblies(const std::vector<Instance*>& parts,
                                       const std::vector<RigidLink>& links) {
    std::unordered_map<Instance*, size_t> index;
    for (size_t i = 0; i < parts.size(); ++i) index.emplace(parts[i], i);

    // Which links each part takes part in, and the groups they form.
    std::vector<std::vector<size_t>> links_of(parts.size());
    Groups groups(parts.size());
    for (size_t l = 0; l < links.size(); ++l) {
        auto a = index.find(links[l].part0), b = index.find(links[l].part1);
        if (a == index.end() || b == index.end() || a->second == b->second) continue;
        links_of[a->second].push_back(l);
        links_of[b->second].push_back(l);
        groups.join(a->second, b->second);
    }

    std::vector<std::vector<Instance*>> members;
    std::unordered_map<size_t, size_t> group_slot;
    for (size_t i = 0; i < parts.size(); ++i) {
        auto [it, fresh] = group_slot.emplace(groups.find(i), members.size());
        if (fresh) members.emplace_back();
        members[it->second].push_back(parts[i]);
    }

    std::vector<Assembly> out;
    out.reserve(members.size());
    for (const auto& group : members) {
        Assembly a;
        a.root = choose_root(group);
        a.anchored = std::any_of(group.begin(), group.end(),
                                 [](Instance* p) { return get_bool(*p, "Anchored"); });
        // Walk outwards from the root along links, placing each part
        // relative to the one it was reached from.
        std::unordered_map<Instance*, CFrame> placed{{a.root, CFrame{}}};
        a.parts.push_back(a.root);
        a.offsets.push_back(CFrame{});
        a.placed_by.push_back({});
        for (size_t next = 0; next < a.parts.size(); ++next) {
            Instance* from = a.parts[next];
            CFrame from_offset = a.offsets[next];
            for (size_t l : links_of[index.at(from)]) {
                const RigidLink& link = links[l];
                bool forward = link.part0 == from;
                Instance* to = forward ? link.part1 : link.part0;
                if (placed.count(to)) continue;
                CFrame step = forward ? link.offset : geometry::inverse(link.offset);
                CFrame to_offset = geometry::multiply(from_offset, step);
                placed.emplace(to, to_offset);
                a.parts.push_back(to);
                a.offsets.push_back(to_offset);
                a.placed_by.push_back({next, link.joint, forward});
            }
        }
        out.push_back(std::move(a));
    }
    return out;
}

}  // namespace goblocks::physics
