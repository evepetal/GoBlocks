// Turns the Workspace tree into draw lists. See scene.hpp.
#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <variant>

#include "engine/characters/body_skin.hpp"
#include "engine/core/instance.hpp"
#include "engine/modeling/operation_data.hpp"
#include "engine/modeling/solid_modeling.hpp"

namespace goblocks::render {

namespace {

Vec3 to_vec(const goblocks::Vector3& v) { return {v.x, v.y, v.z}; }

template <typename T>
T get_or(const Instance& inst, const char* prop, T fallback) {
    try {
        Value v = inst.get(prop, Access::Engine);
        if (auto* p = std::get_if<T>(&v)) return *p;
    } catch (const PropertyError&) {
    }
    return fallback;
}

float number(const Instance& inst, const char* prop, float fallback) {
    try {
        Value v = inst.get(prop, Access::Engine);
        if (auto* d = std::get_if<double>(&v)) return float(*d);
        if (auto* i = std::get_if<int64_t>(&v)) return float(*i);
    } catch (const PropertyError&) {
    }
    return fallback;
}

PartShape shape_of(const Instance& part) {
    if (part.is_a("WedgePart")) return PartShape::Wedge;
    if (part.is_a("CornerWedgePart")) return PartShape::CornerWedge;
    if (part.is_a("Part")) {
        const int v = get_or<EnumValue>(part, "Shape", EnumValue{"PartType", 1}).value;
        if (v >= 0 && v < kPartShapeCount) return PartShape(v);
    }
    // Trusses, meshes and unions are drawn as their boxes until their own
    // geometry lands (trusses and meshes later in M1, unions in M4).
    return PartShape::Block;
}

void collect(const Instance& root, SceneParts& out, MeshCache* meshes) {
    // An explicit stack rather than recursion, so a very deep tree cannot
    // run out of call stack.
    std::vector<const Instance*> stack{&root};
    while (!stack.empty()) {
        const Instance& node = *stack.back();
        stack.pop_back();
        for (const auto& child : node.children()) {
            const Instance& c = *child;
            stack.push_back(&c);  // parts can hold parts, and Models hold everything
            PartDraw d;
            if (!read_part(c, meshes, &d)) continue;
            (d.transparency > 0 ? out.transparent : out.opaque).push_back(d);
        }
    }
}

// World-space half extents of a rotated box, for bounds and the grid.
Vec3 world_half_extents(const std::array<float, 9>& r, Vec3 size) {
    const Vec3 h = size * 0.5f;
    return {std::abs(r[0]) * h.x + std::abs(r[1]) * h.y + std::abs(r[2]) * h.z,
            std::abs(r[3]) * h.x + std::abs(r[4]) * h.y + std::abs(r[5]) * h.z,
            std::abs(r[6]) * h.x + std::abs(r[7]) * h.y + std::abs(r[8]) * h.z};
}

}  // namespace

bool read_part(const Instance& c, MeshCache* meshes, PartDraw* out, Detail detail) {
    if (!c.is_a("BasePart")) return false;
    PartDraw& d = *out;
    d = PartDraw{};
    d.source = &c;
    d.shape = shape_of(c);
    const CFrame cf = get_or<CFrame>(c, "CFrame", CFrame{});
    d.position = to_vec(cf.pos);
    d.rotation = cf.rot;
    d.size = part_render_size(d.shape, to_vec(get_or<goblocks::Vector3>(c, "Size", {4, 1, 2})));
    const Color3 col = get_or<Color3>(c, "Color", Color3{0.64f, 0.64f, 0.65f});
    d.color = {col.r, col.g, col.b};
    d.transparency = std::clamp(number(c, "Transparency", 0), 0.0f, 1.0f);
    d.reflectance = std::clamp(number(c, "Reflectance", 0), 0.0f, 1.0f);
    d.material = get_or<EnumValue>(c, "Material", EnumValue{"Material", 256}).value;
    d.cast_shadow = get_or<bool>(c, "CastShadow", true);
    if (c.is_a("SpawnLocation")) d.mark = TopMark::Spawn;
    if (meshes && c.is_a("PartOperation")) {
        d.mesh = meshes->get(c, detail);
        if (d.mesh) d.color = {1, 1, 1};  // the mesh carries the colours
    }
    if (const characters::BodySkin* skin = characters::find_body_skin(c)) {
        // Share ownership with the engine-data slot, so the skin outlives
        // this draw even if the part is given another one.
        d.skin = std::shared_ptr<const characters::BodySkin>(c.engine_data(), skin);
        read_skin_pose(c, &d);
    }
    if (c.is_a("NegateOperation")) {
        // As in Studio: a see-through red, so it reads as a cutter.
        d.color = {1.0f, 0.35f, 0.35f};
        d.transparency = std::max(d.transparency, 0.5f);
    }
    // Fully transparent parts draw nothing (their children still can).
    return d.transparency < 1;
}

bool read_skin_pose(const Instance& part, PartDraw* d) {
    if (!d->skin) return false;
    // The bones are found by name among the part's siblings; a part outside
    // any rig has no siblings to find, so every bone stays put.
    const Instance* rig = part.parent() ? part.parent() : &part;
    const std::vector<CFrame> moves = characters::bone_moves(*d->skin, part, *rig);
    std::vector<BoneMove> rows(moves.size());
    for (size_t b = 0; b < moves.size(); ++b) {
        const auto& r = moves[b].rot;
        const goblocks::Vector3 p = moves[b].pos;
        rows[b] = {r[0], r[1], r[2], p.x, r[3], r[4], r[5], p.y, r[6], r[7], r[8], p.z};
    }
    if (rows == d->bone_moves) return false;
    d->bone_moves = std::move(rows);
    return true;
}

void part_box(const PartDraw& d, Vec3* lo, Vec3* hi) {
    const Vec3 half = world_half_extents(d.rotation, d.size);
    *lo = d.position - half;
    *hi = d.position + half;
}

Vec3 part_render_size(PartShape shape, Vec3 size) {
    switch (shape) {
        case PartShape::Ball: {
            const float d = std::min({size.x, size.y, size.z});
            return {d, d, d};
        }
        case PartShape::Cylinder: {
            const float d = std::min(size.y, size.z);
            return {size.x, d, d};
        }
        default: return size;
    }
}

SceneParts collect_parts(const Instance& workspace, MeshCache* meshes) {
    SceneParts out;
    collect(workspace, out, meshes);
    if (meshes) meshes->end_frame();
    return out;
}

Detail detail_for(int32_t render_fidelity, float distance, Detail current) {
    constexpr int32_t kPrecise = 1, kPerformance = 2;  // Enum.RenderFidelity
    if (render_fidelity == kPrecise) return Detail::Full;
    // Automatic, and any value we do not know, uses the documented distances.
    const float medium_from = render_fidelity == kPerformance ? 125 : 250;
    const float low_from = render_fidelity == kPerformance ? 250 : 500;
    auto level_at = [&](float d) {
        return d < medium_from ? Detail::Full : d < low_from ? Detail::Medium : Detail::Low;
    };
    const Detail plain = level_at(distance);
    if (plain == current) return current;
    // Look again as if the part were kDetailMargin studs closer to where it
    // is now: it only moves once it is that far past the boundary.
    const bool coarser = int(plain) > int(current);
    return level_at(coarser ? distance - kDetailMargin : distance + kDetailMargin);
}

double detail_tolerance(Detail detail, Vec3 part_size) {
    double studs = detail == Detail::Low ? 1.0 : detail == Detail::Medium ? 0.25 : 0.0;
    // Measured: a twentieth keeps a ball union within 15% of its volume.
    const double cap = 0.05 * double(length(part_size));
    return std::min(studs, cap);
}

float distance_to_box(Vec3 p, Vec3 lo, Vec3 hi) {
    const Vec3 nearest{std::clamp(p.x, lo.x, hi.x), std::clamp(p.y, lo.y, hi.y), std::clamp(p.z, lo.z, hi.z)};
    return length(p - nearest);
}

std::shared_ptr<const geometry::Mesh> MeshCache::get(const Instance& part, Detail detail) {
    const auto data = modeling::operation_data(part);
    const goblocks::Vector3 size = get_or<goblocks::Vector3>(part, "Size", {4, 1, 2});
    const Color3 color = get_or<Color3>(part, "Color", Color3{});
    const std::vector<float> key = {size.x, size.y, size.z, color.r, color.g, color.b,
                                    float(get_or<bool>(part, "UsePartColor", false)),
                                    number(part, "SmoothingAngle", 0)};
    Entry& e = entries_[&part];
    e.used = true;
    const bool changed = e.key != key || e.data != data;
    if (changed) {
        e.key = key;
        e.data = data;
        e.meshes = {};  // let go first, so unshared old meshes can expire
        e.built = {};
    }
    // Each level needs the one above it (to tell whether simplifying helped),
    // so build from Full down to the level asked for.
    const int level = std::clamp(int(detail), 0, kDetailCount - 1);
    for (int l = 0; l <= level; ++l)
        if (!e.built[l]) build(part, e, l);
    if (changed) prune_shared();  // the part's old settings may have left empty slots
    return e.meshes[level];
}

void MeshCache::build(const Instance& part, Entry& e, int level) {
    e.built[level] = true;
    std::vector<float> slot_key = e.key;
    slot_key.push_back(float(level));
    std::weak_ptr<const geometry::Mesh>* slot = e.data ? &shared_[{e.data.get(), slot_key}] : nullptr;
    if (slot) {
        e.meshes[level] = slot->lock();
        if (e.meshes[level]) return;  // a copy of this union built it already
    }

    const goblocks::Vector3 size = get_or<goblocks::Vector3>(part, "Size", {4, 1, 2});
    const double tolerance = detail_tolerance(Detail(level), to_vec(size));
    const std::shared_ptr<const geometry::Mesh> finer = level > 0 ? e.meshes[level - 1] : nullptr;
    if (level > 0 && (!finer || tolerance <= 0)) {
        e.meshes[level] = finer;  // nothing to simplify
    } else {
        auto mesh = modeling::mesh_for(part, tolerance);
        if (!mesh) e.meshes[level] = nullptr;
        else if (finer && mesh->triangle_count() >= finer->triangle_count()) e.meshes[level] = finer;
        else e.meshes[level] = std::make_shared<const geometry::Mesh>(std::move(*mesh));
    }
    if (slot) *slot = e.meshes[level];
}

void MeshCache::forget(const Instance* part) {
    entries_.erase(part);
    prune_shared();
}

void MeshCache::prune_shared() {
    for (auto it = shared_.begin(); it != shared_.end();) {
        if (it->second.expired()) it = shared_.erase(it);
        else ++it;
    }
}

void MeshCache::end_frame() {
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (!it->second.used) it = entries_.erase(it);
        else it->second.used = false, ++it;
    }
    prune_shared();
}

GridPlane find_grid_plane(const Instance& workspace) {
    GridPlane g;
    const Instance* base = workspace.find_first_child("Baseplate");
    if (!base || !base->is_a("BasePart")) return g;
    const CFrame cf = get_or<CFrame>(*base, "CFrame", CFrame{});
    const Vec3 half = world_half_extents(cf.rot, to_vec(get_or<goblocks::Vector3>(*base, "Size", {4, 1, 2})));
    g.y = cf.pos.y + half.y;
    g.min_x = cf.pos.x - half.x;
    g.max_x = cf.pos.x + half.x;
    g.min_z = cf.pos.z - half.z;
    g.max_z = cf.pos.z + half.z;
    return g;
}

SceneLighting read_lighting(const Instance* lighting) {
    SceneLighting l;
    if (!lighting) return l;
    const Color3 a = get_or<Color3>(*lighting, "Ambient", Color3{0.27f, 0.27f, 0.27f});
    const Color3 o = get_or<Color3>(*lighting, "OutdoorAmbient", Color3{0.27f, 0.27f, 0.27f});
    l.ambient = {a.r, a.g, a.b};
    l.outdoor_ambient = {o.r, o.g, o.b};
    l.brightness = number(*lighting, "Brightness", 3);
    l.global_shadows = get_or<bool>(*lighting, "GlobalShadows", true);
    // ClockTime 6 is sunrise in the east (+X), 12 is noon, 18 sunset in the
    // west. The sun's path leans toward +Z so noon light is not straight down.
    const float clock = number(*lighting, "ClockTime", 14);
    const float t = (clock - 6) / 12 * kPi;
    Vec3 sun{std::cos(t), std::sin(t), 0.45f};
    if (sun.y < 0.05f) sun.y = 0.05f;  // keep some light at night until the moon lands
    l.sun_direction = normalize(sun);
    return l;
}

const Instance* pick_part(const SceneParts& parts, const Ray& ray, float* hit_distance) {
    const Instance* best = nullptr;
    float best_t = std::numeric_limits<float>::max();
    auto test = [&](const PartDraw& d) {
        // Slab test in the part's own space: rotate the ray by the
        // transpose of the part's rotation.
        const auto& r = d.rotation;
        const Vec3 rel = ray.origin - d.position;
        const Vec3 o{r[0] * rel.x + r[3] * rel.y + r[6] * rel.z, r[1] * rel.x + r[4] * rel.y + r[7] * rel.z,
                     r[2] * rel.x + r[5] * rel.y + r[8] * rel.z};
        const Vec3 v = ray.direction;
        const Vec3 dir{r[0] * v.x + r[3] * v.y + r[6] * v.z, r[1] * v.x + r[4] * v.y + r[7] * v.z,
                       r[2] * v.x + r[5] * v.y + r[8] * v.z};
        float t0 = 0, t1 = best_t;
        const float oa[3] = {o.x, o.y, o.z}, da[3] = {dir.x, dir.y, dir.z},
                    ha[3] = {d.size.x / 2, d.size.y / 2, d.size.z / 2};
        for (int i = 0; i < 3; ++i) {
            if (std::abs(da[i]) < 1e-8f) {
                if (std::abs(oa[i]) > ha[i]) return;
                continue;
            }
            float a = (-ha[i] - oa[i]) / da[i], b = (ha[i] - oa[i]) / da[i];
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a);
            t1 = std::min(t1, b);
            if (t0 > t1) return;
        }
        best_t = t0;
        best = d.source;
    };
    for (const PartDraw& d : parts.opaque) test(d);
    for (const PartDraw& d : parts.transparent) test(d);
    if (best && hit_distance) *hit_distance = best_t;
    return best;
}

bool bounding_sphere(const std::vector<const Instance*>& parts, Vec3* centre, float* radius) {
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    bool any = false;
    auto add = [&](const Instance& p) {
        const CFrame cf = get_or<CFrame>(p, "CFrame", CFrame{});
        const Vec3 half = world_half_extents(cf.rot, to_vec(get_or<goblocks::Vector3>(p, "Size", {4, 1, 2})));
        const Vec3 c = to_vec(cf.pos);
        lo = {std::min(lo.x, c.x - half.x), std::min(lo.y, c.y - half.y), std::min(lo.z, c.z - half.z)};
        hi = {std::max(hi.x, c.x + half.x), std::max(hi.y, c.y + half.y), std::max(hi.z, c.z + half.z)};
        any = true;
    };
    for (const Instance* p : parts) {
        if (!p) continue;
        if (p->is_a("BasePart")) add(*p);
        // A selected Model focuses on everything inside it.
        std::vector<const Instance*> stack{p};
        while (!stack.empty()) {
            const Instance* i = stack.back();
            stack.pop_back();
            for (const auto& ch : i->children()) {
                if (ch->is_a("BasePart")) add(*ch);
                stack.push_back(ch.get());
            }
        }
    }
    if (!any) return false;
    *centre = (lo + hi) * 0.5f;
    *radius = length(hi - lo) * 0.5f;
    return true;
}

}  // namespace goblocks::render
