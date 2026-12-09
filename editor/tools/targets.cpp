// See targets.hpp.
#include "targets.hpp"

#include <algorithm>
#include <unordered_set>

namespace goblocks::tools {

namespace {

template <typename T>
T get_or(const Instance& inst, const char* prop, T fallback) {
    try {
        Value v = inst.get(prop, Access::Engine);
        if (auto* p = std::get_if<T>(&v)) return *p;
    } catch (const PropertyError&) {
    }
    return fallback;
}

// Adds inst (if it is a part) and every part under it. An explicit stack,
// so a very deep tree cannot overflow the call stack.
void add_parts(Instance* root, std::vector<Instance*>& out, std::unordered_set<Instance*>& seen) {
    std::vector<Instance*> stack{root};
    while (!stack.empty()) {
        Instance* i = stack.back();
        stack.pop_back();
        if (i->is_a("BasePart") && seen.insert(i).second) out.push_back(i);
        // Push in reverse so children come out in tree order.
        const auto& kids = i->children();
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) stack.push_back(it->get());
    }
}

}  // namespace

CFrame part_cframe(const Instance& part) { return get_or<CFrame>(part, "CFrame", CFrame{}); }
Vec3 part_size(const Instance& part) { return to_vec(get_or<goblocks::Vector3>(part, "Size", {4, 1, 2})); }

std::vector<Instance*> collect_targets(const std::vector<Instance*>& selection) {
    std::vector<Instance*> out;
    std::unordered_set<Instance*> seen;
    for (Instance* s : selection)
        if (s) add_parts(s, out, seen);
    return out;
}

Instance* primary_part(const std::vector<Instance*>& selection, const std::vector<Instance*>& targets) {
    for (auto it = selection.rbegin(); it != selection.rend(); ++it) {
        Instance* s = *it;
        if (!s) continue;
        if (s->is_a("BasePart")) return s;
        if (s->is_a("Model")) {
            Value v = s->get("PrimaryPart", Access::Engine);
            if (auto* ref = std::get_if<InstanceRef>(&v)) {
                Instance* pp = ref->get();
                if (pp && std::find(targets.begin(), targets.end(), pp) != targets.end()) return pp;
            }
        }
        // Otherwise the first part found under the last selected item.
        std::vector<Instance*> parts;
        std::unordered_set<Instance*> seen;
        add_parts(s, parts, seen);
        if (!parts.empty()) return parts.front();
    }
    return targets.empty() ? nullptr : targets.front();
}

TransformBox fit_box(const std::vector<Instance*>& targets, const CFrame& orientation) {
    const Vec3 ax[3] = {axis_of(orientation, 0), axis_of(orientation, 1), axis_of(orientation, 2)};
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const Instance* p : targets) {
        const CFrame cf = part_cframe(*p);
        const Vec3 half = part_size(*p) * 0.5f;
        const Vec3 c = to_vec(cf.pos);
        const Vec3 pa[3] = {axis_of(cf, 0), axis_of(cf, 1), axis_of(cf, 2)};
        for (int i = 0; i < 3; ++i) {
            // Projection of the part's centre on this axis, plus how far its
            // box reaches along it.
            const float centre = render::dot(c, ax[i]);
            const float reach = std::fabs(render::dot(pa[0], ax[i])) * half.x +
                                std::fabs(render::dot(pa[1], ax[i])) * half.y +
                                std::fabs(render::dot(pa[2], ax[i])) * half.z;
            lo[i] = std::min(lo[i], centre - reach);
            hi[i] = std::max(hi[i], centre + reach);
        }
    }
    TransformBox box;
    box.frame.rot = orientation.rot;
    if (targets.empty()) return box;
    Vec3 centre{};
    for (int i = 0; i < 3; ++i) centre += ax[i] * ((lo[i] + hi[i]) * 0.5f);
    box.frame.pos = to_vector3(centre);
    box.size = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
    return box;
}

}  // namespace goblocks::tools
