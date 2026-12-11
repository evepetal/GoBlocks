// Turns the Workspace tree into draw lists. See scene.hpp.
#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <variant>

#include "engine/characters/body_skin.hpp"
#include "engine/core/instance.hpp"
#include "engine/core/lighting.hpp"
#include "engine/core/material_variants.hpp"
#include "engine/geometry/mesh_file.hpp"
#include "engine/modeling/operation_data.hpp"
#include "engine/modeling/solid_modeling.hpp"

namespace goblocks::render {

namespace {

Vec3 to_vec(const goblocks::Vector3& v) { return {v.x, v.y, v.z}; }

// The SurfaceAppearance a MeshPart is drawn with: its first child of that
// class. Studio draws them on MeshParts only.
const Instance* surface_appearance(const Instance& part) {
    if (!part.is_a("MeshPart")) return nullptr;
    for (const auto& c : part.children())
        if (c->is_a("SurfaceAppearance")) return c.get();
    return nullptr;
}

// The place's MaterialService, found from any instance in it; null outside
// a place or before a script asks for the service.
const Instance* material_service_of(const Instance& inst) {
    const Instance* root = &inst;
    while (root->parent()) root = root->parent();
    for (const auto& c : root->children())
        if (c->is_a("MaterialService")) return c.get();
    return nullptr;
}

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
    // Trusses are drawn as their boxes until their own geometry lands.
    // Unions and meshes get their own mesh from MeshCache instead.
    return PartShape::Block;
}

// ---- MeshParts and SpecialMeshes (docs/design/0027-mesh-import.md) ----

// How a part with a mesh of its own (other than a union) is drawn: a base
// mesh stretched per axis by `scale`, moved by `offset` and tinted.
struct MeshLook {
    bool any = false;  // false: the part has no MeshPart mesh or SpecialMesh
    std::shared_ptr<const geometry::MeshFile> file;  // the file mesh, when it is one
    int mesh_type = -1;  // Enum.MeshType of a SpecialMesh; -1 for a MeshPart
    goblocks::Vector3 scale{1, 1, 1}, offset;
    Color3 tint{1, 1, 1};
};

// Enum.MeshType values.
enum MeshType { kHead = 0, kTorso = 1, kWedgeMesh = 2, kSphere = 3, kCylinderMesh = 4, kFileMesh = 5, kCornerWedgeMesh = 11 };

// The first FileMesh or SpecialMesh child, as Studio uses.
const Instance* mesh_child(const Instance& part) {
    for (const auto& c : part.children())
        if (c->is_a("FileMesh")) return c.get();
    return nullptr;
}

MeshLook mesh_look(const Instance& part) {
    MeshLook look;
    const Color3 color = get_or<Color3>(part, "Color", Color3{0.64f, 0.64f, 0.65f});
    look.tint = color;
    if (part.is_a("MeshPart")) {
        // A MeshPart draws its own mesh, stretched to fill Size.
        look.file = geometry::find_mesh_file(get_or<std::string>(part, "MeshId", ""));
        look.any = look.file != nullptr;
        if (look.any) {
            const goblocks::Vector3 size = get_or<goblocks::Vector3>(part, "Size", {4, 1, 2});
            auto ratio = [](float want, float have) { return have > 0 ? want / have : 1.0f; };
            look.scale = {ratio(size.x, look.file->size.x), ratio(size.y, look.file->size.y),
                          ratio(size.z, look.file->size.z)};
        }
        return look;
    }
    const Instance* m = mesh_child(part);
    if (!m) return look;
    look.any = true;
    look.mesh_type = m->is_a("SpecialMesh") ? get_or<EnumValue>(*m, "MeshType", EnumValue{"MeshType", 0}).value : kFileMesh;
    look.offset = get_or<goblocks::Vector3>(*m, "Offset", {});
    const goblocks::Vector3 scale = get_or<goblocks::Vector3>(*m, "Scale", {1, 1, 1});
    const goblocks::Vector3 vc = get_or<goblocks::Vector3>(*m, "VertexColor", {1, 1, 1});
    look.tint = {color.r * vc.x, color.g * vc.y, color.b * vc.z};
    if (look.mesh_type == kFileMesh) {
        // A file mesh keeps its own size, times Scale; Size does not stretch it.
        look.file = geometry::find_mesh_file(get_or<std::string>(*m, "MeshId", ""));
        look.any = look.file != nullptr;
        look.scale = scale;
    } else {
        // The built-in shapes fill Size, times Scale.
        const goblocks::Vector3 size = get_or<goblocks::Vector3>(part, "Size", {4, 1, 2});
        look.scale = {size.x * scale.x, size.y * scale.y, size.z * scale.z};
    }
    return look;
}

// The mesh a MeshLook draws, in the part's frame in studs.
geometry::Mesh build_look_mesh(const MeshLook& look) {
    geometry::Mesh m;
    if (look.file) {
        m = look.file->mesh;
    } else {
        // Shapes at size 1, stretched below. Studio's Head is a rounded
        // upright cylinder; a plain upright cylinder stands in for it.
        // Torso and the deprecated ramps draw as bricks.
        PartShape shape = PartShape::Block;
        switch (look.mesh_type) {
            case kHead:
            case kCylinderMesh: shape = PartShape::Cylinder; break;
            case kSphere: shape = PartShape::Ball; break;
            case kWedgeMesh: shape = PartShape::Wedge; break;
            case kCornerWedgeMesh: shape = PartShape::CornerWedge; break;
            default: break;
        }
        m = geometry::make_part_mesh(shape, goblocks::Vector3{1, 1, 1});
        if (look.mesh_type == kHead) {
            // Stand the cylinder up: a quarter turn about Z takes X to Y.
            auto turn = [](goblocks::Vector3& v) { v = {-v.y, v.x, v.z}; };
            for (auto& p : m.positions) turn(p);
            for (auto& n : m.normals) turn(n);
        }
    }
    const goblocks::Vector3 s = look.scale;
    // Normals of a stretched surface are divided by the stretch, not
    // multiplied, then made unit length again. A tiny floor keeps a flat
    // (zero) axis from dividing by zero.
    auto safe = [](float v) { return std::abs(v) < 1e-6f ? (v < 0 ? -1e-6f : 1e-6f) : v; };
    for (auto& p : m.positions) p = {p.x * s.x + look.offset.x, p.y * s.y + look.offset.y, p.z * s.z + look.offset.z};
    for (auto& n : m.normals) {
        const Vec3 v = normalize(Vec3{n.x / safe(s.x), n.y / safe(s.y), n.z / safe(s.z)});
        n = {v.x, v.y, v.z};
    }
    for (auto& c : m.colors) c = {c.r * look.tint.r, c.g * look.tint.g, c.b * look.tint.b};
    // A negative scale on one (or three) axes mirrors the mesh, turning its
    // triangles inside out: swap two corners of each back.
    if (s.x * s.y * s.z < 0)
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) std::swap(m.indices[i + 1], m.indices[i + 2]);
    return m;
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
    if (const Instance* look = surface_appearance(c)) {
        // A MeshPart's own maps, on its UVs; they win over any variant.
        auto maps = std::make_shared<SurfaceMaps>();
        maps->color = get_or<std::string>(*look, "ColorMap", "");
        maps->normal = get_or<std::string>(*look, "NormalMap", "");
        maps->roughness = get_or<std::string>(*look, "RoughnessMap", "");
        maps->metalness = get_or<std::string>(*look, "MetalnessMap", "");
        maps->studs_per_tile = 0;
        maps->alpha_mode = get_or<EnumValue>(*look, "AlphaMode", EnumValue{"AlphaMode", 0}).value;
        const Color3 tint = get_or<Color3>(*look, "Color", Color3{1, 1, 1});
        maps->tint = {tint.r, tint.g, tint.b};
        maps->pixelated = get_or<EnumValue>(*look, "ResampleMode", EnumValue{"ResamplerMode", 0}).value == 1;
        d.surface = std::move(maps);
    } else if (const Instance* service = material_service_of(c))
        if (const Instance* v = part_material_variant(*service, c)) {
            auto maps = std::make_shared<SurfaceMaps>();
            maps->color = get_or<std::string>(*v, "ColorMap", "");
            maps->normal = get_or<std::string>(*v, "NormalMap", "");
            maps->roughness = get_or<std::string>(*v, "RoughnessMap", "");
            maps->metalness = get_or<std::string>(*v, "MetalnessMap", "");
            maps->studs_per_tile = std::max(number(*v, "StudsPerTile", 10), 10.0f);  // the probe's minimum
            d.surface = std::move(maps);
        }
    if (c.is_a("SpawnLocation")) d.mark = TopMark::Spawn;
    if (meshes && (c.is_a("PartOperation") || c.is_a("MeshPart") || mesh_child(c))) {
        d.mesh = meshes->get(c, detail);
        if (d.mesh) d.color = {1, 1, 1};  // the mesh carries the colours
        if (d.mesh && !c.is_a("PartOperation")) {
            // A SpecialMesh can be bigger than its part, or moved off it by
            // Offset: grow the box culling and picking use to cover it.
            Vec3 half = d.size * 0.5f;
            for (const auto& p : d.mesh->positions)
                half = {std::max(half.x, std::abs(p.x)), std::max(half.y, std::abs(p.y)), std::max(half.z, std::abs(p.z))};
            d.size = half * 2.0f;
        }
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
        d.cast_shadow = false;  // a cutter, not a solid
    }
    // Studio casts a full shadow up to a cutoff and none past it, never a
    // faded one (the project research notes, TransparencyShadows).
    if (d.transparency >= kShadowCutoff) d.cast_shadow = false;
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
    std::shared_ptr<const void> data = modeling::operation_data(part);
    const goblocks::Vector3 size = get_or<goblocks::Vector3>(part, "Size", {4, 1, 2});
    const Color3 color = get_or<Color3>(part, "Color", Color3{});
    std::vector<float> key = {size.x, size.y, size.z, color.r, color.g, color.b,
                              float(get_or<bool>(part, "UsePartColor", false)),
                              number(part, "SmoothingAngle", 0)};
    if (!data) {
        // A MeshPart or a part with a SpecialMesh: the file mesh is the
        // shared geometry, and how it is stretched and tinted is the key.
        const MeshLook look = mesh_look(part);
        if (!look.any) {
            entries_.erase(&part);
            return nullptr;
        }
        data = look.file;
        key.insert(key.end(), {1, float(look.mesh_type), look.scale.x, look.scale.y, look.scale.z, look.offset.x,
                               look.offset.y, look.offset.z, look.tint.r, look.tint.g, look.tint.b});
    }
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
    // shortcut: MeshParts and SpecialMeshes are drawn at full detail at
    // every level; simplify them like unions once RenderFidelity is settled.
    const bool look_mesh = !modeling::operation_data(part);
    if (look_mesh) {
        e.meshes[level] = level > 0 ? finer : std::make_shared<const geometry::Mesh>(build_look_mesh(mesh_look(part)));
    } else if (level > 0 && (!finer || tolerance <= 0)) {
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

namespace {

Vec3 rgb(const Instance& inst, const char* prop, Vec3 fallback) {
    const Color3 c = get_or<Color3>(inst, prop, Color3{fallback.x, fallback.y, fallback.z});
    return {c.r, c.g, c.b};
}

float clamped(const Instance& inst, const char* prop, float fallback, float lo, float hi) {
    const float v = number(inst, prop, fallback);
    return v >= lo ? (v <= hi ? v : hi) : lo;  // NaN becomes lo
}

const Instance* child_of_class(const Instance& parent, const char* class_name) {
    for (const auto& c : parent.children())
        if (c->is_a(class_name)) return c.get();
    return nullptr;
}

float smooth(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

}  // namespace

SceneLighting read_lighting(const Instance* lighting) {
    SceneLighting l;
    if (!lighting) return l;
    l.ambient = rgb(*lighting, "Ambient", l.ambient);
    l.outdoor_ambient = rgb(*lighting, "OutdoorAmbient", l.outdoor_ambient);
    l.color_shift_top = rgb(*lighting, "ColorShift_Top", l.color_shift_top);
    l.color_shift_bottom = rgb(*lighting, "ColorShift_Bottom", l.color_shift_bottom);
    l.brightness = number(*lighting, "Brightness", 3);
    l.exposure = std::exp2(clamped(*lighting, "ExposureCompensation", 0, -5, 5));
    l.shadow_softness = clamped(*lighting, "ShadowSoftness", 0.2f, 0, 1);
    l.global_shadows = get_or<bool>(*lighting, "GlobalShadows", true);

    const float clock = number(*lighting, "ClockTime", 14);
    const float latitude = number(*lighting, "GeographicLatitude", 0);
    const goblocks::Vector3 sun = sun_direction(clock, latitude), moon = moon_direction(clock, latitude);
    l.sun = {sun.x, sun.y, sun.z};
    l.moon = {moon.x, moon.y, moon.z};
    // Daylight fades in while the sun climbs from just below the horizon
    // to just above it. The part light follows the sun by day and the moon
    // by night, dimming to nothing at the swap so the shadows never jump.
    l.day = smooth(-0.1f, 0.1f, l.sun.y);
    if (l.day >= 0.5f) {
        // Noon and sunrise colours, linear (sRGB 255,248,230 and 255,158,97).
        const Vec3 white{1.0f, 0.935f, 0.79f}, low{1.0f, 0.35f, 0.12f};
        const float high = smooth(0.0f, 0.4f, l.sun.y);
        l.sun_direction = l.sun;
        l.light_color = (low + (white - low) * high) * ((l.day - 0.5f) * 2);
    } else {
        l.sun_direction = l.moon;
        // Pale blue moonlight, about a third as strong as the sun.
        l.light_color = Vec3{0.27f, 0.35f, 0.69f} * (0.35f * (0.5f - l.day) * 2);
    }
    if (l.sun_direction.y < 0.05f) {  // a light below the ground (polar night): keep it just above
        l.sun_direction.y = 0.05f;
        l.sun_direction = normalize(l.sun_direction);
    }

    if (const Instance* sky = child_of_class(*lighting, "Sky")) {
        l.celestial_bodies = get_or<bool>(*sky, "CelestialBodiesShown", true);
        l.sun_angular_size = clamped(*sky, "SunAngularSize", 21, 0, 60);
        l.moon_angular_size = clamped(*sky, "MoonAngularSize", 11, 0, 60);
        l.star_count = int(clamped(*sky, "StarCount", 3000, 0, 5000));
    }
    if (const Instance* air = child_of_class(*lighting, "Atmosphere")) {
        l.has_atmosphere = true;
        SceneAtmosphere& a = l.atmosphere;
        a.density = clamped(*air, "Density", 0.395f, 0, 1);
        a.offset = clamped(*air, "Offset", 0, 0, 1);
        a.haze = clamped(*air, "Haze", 0, 0, 10);
        a.glare = clamped(*air, "Glare", 0, 0, 10);
        a.start_distance = clamped(*air, "StartDistance", 0, 0, 1e9f);
        a.color = rgb(*air, "Color", a.color);
        a.decay = rgb(*air, "Decay", a.decay);
    } else {
        l.fog_color = rgb(*lighting, "FogColor", l.fog_color);
        l.fog_start = number(*lighting, "FogStart", 0);
        l.fog_end = number(*lighting, "FogEnd", 100000);
        l.fog = l.fog_end < 100000 && l.fog_end > l.fog_start;  // the default end means no fog
    }
    return l;
}

PostEffects read_post_effects(const Instance* lighting, const Instance* camera) {
    PostEffects e;
    for (const Instance* holder : {lighting, camera}) {
        if (!holder) continue;
        for (const auto& c : holder->children()) {
            if (!c->is_a("PostEffect") || !get_or<bool>(*c, "Enabled", true)) continue;
            const Instance& x = *c;
            if (x.is_a("BloomEffect") && !e.bloom) {
                e.bloom = true;
                e.bloom_intensity = clamped(x, "Intensity", 0.4f, 0, 1e3f);
                e.bloom_size = clamped(x, "Size", 24, 0, 1e3f);
                e.bloom_threshold = clamped(x, "Threshold", 0.95f, 0, 1e3f);
            } else if (x.is_a("BlurEffect") && !e.blur) {
                e.blur = true;
                e.blur_size = clamped(x, "Size", 24, 0, 1e3f);
            } else if (x.is_a("ColorCorrectionEffect") && !e.color_correction) {
                e.color_correction = true;
                e.brightness = clamped(x, "Brightness", 0, -10, 10);
                e.contrast = clamped(x, "Contrast", 0, -10, 10);
                e.saturation = clamped(x, "Saturation", 0, -10, 10);
                e.tint = rgb(x, "TintColor", e.tint);
            } else if (x.is_a("DepthOfFieldEffect") && !e.depth_of_field) {
                e.depth_of_field = true;
                e.focus_distance = clamped(x, "FocusDistance", 0.05f, 0, 500);
                e.in_focus_radius = clamped(x, "InFocusRadius", 10, -500, 500);
                e.near_intensity = clamped(x, "NearIntensity", 0.75f, 0, 1);
                e.far_intensity = clamped(x, "FarIntensity", 0.75f, 0, 1);
            } else if (x.is_a("SunRaysEffect") && !e.sun_rays) {
                e.sun_rays = true;
                e.sun_rays_intensity = clamped(x, "Intensity", 0.25f, 0, 1e3f);
                e.sun_rays_spread = clamped(x, "Spread", 1, 0, 1e3f);
            }
        }
    }
    return e;
}

// ---- Picking ---------------------------------------------------------------
//
// pick_part works in each part's own frame, where the part's box is centred
// on the origin with its sides along the axes. The five plain shapes are all
// convex, so a ray is inside one over a single stretch, from `enter` to
// `exit` studs along it. The stretch starts as the whole ray and every
// surface of the shape cuts it shorter; when nothing is left, the ray misses.

namespace {

struct Stretch {
    float enter = 0;
    float exit = 0;
    // Outward direction of the surface the ray came in through, in the
    // part's frame and not unit length. Stays zero while `enter` is still
    // the ray's own start, which means the ray began inside the shape.
    Vec3 normal{};
};

// A ray that runs this close to parallel with a surface never crosses it.
constexpr float kParallel = 1e-8f;

// Keeps the part of the stretch behind a flat surface: the points p with
// dot(outward, p) <= offset. Returns false when nothing is left.
bool cut_by_plane(Stretch& s, Vec3 origin, Vec3 dir, Vec3 outward, float offset) {
    const float height = dot(outward, origin) - offset;  // above the surface when positive
    const float climb = dot(outward, dir);               // how fast the ray rises above it
    if (std::abs(climb) < kParallel) return height <= 0;
    const float t = -height / climb;
    if (climb < 0) {
        if (t > s.enter) {
            s.enter = t;
            s.normal = outward;
        }
    } else {
        s.exit = std::min(s.exit, t);
    }
    return s.enter <= s.exit;
}

// Keeps the part of the stretch inside the box with the given half sizes.
bool cut_by_box(Stretch& s, Vec3 origin, Vec3 dir, Vec3 half) {
    return cut_by_plane(s, origin, dir, {1, 0, 0}, half.x) && cut_by_plane(s, origin, dir, {-1, 0, 0}, half.x) &&
           cut_by_plane(s, origin, dir, {0, 1, 0}, half.y) && cut_by_plane(s, origin, dir, {0, -1, 0}, half.y) &&
           cut_by_plane(s, origin, dir, {0, 0, 1}, half.z) && cut_by_plane(s, origin, dir, {0, 0, -1}, half.z);
}

// Keeps the part of the stretch inside a round surface of the given radius
// about the origin: a sphere, or with `along_x` a tube around the X axis
// (X is then left out of every distance).
//
// The usual quadratic formula subtracts two huge, nearly equal numbers when
// the camera is far from a small part, and the answer drowns in rounding
// error. So this finds the point of the ray nearest the centre first (two
// numbers of the part's own size) and steps back from it to the surface.
bool cut_by_round(Stretch& s, Vec3 origin, Vec3 dir, float radius, bool along_x) {
    const double ox = along_x ? 0.0 : origin.x, oy = origin.y, oz = origin.z;
    const double dx = along_x ? 0.0 : dir.x, dy = dir.y, dz = dir.z;
    const double speed2 = dx * dx + dy * dy + dz * dz;  // 1 for a sphere; less for a slanted ray and a tube
    const double r2 = double(radius) * radius;
    if (speed2 < 1e-12) return ox * ox + oy * oy + oz * oz <= r2;  // straight down the tube: in or out for good
    const double nearest_t = -(ox * dx + oy * dy + oz * dz) / speed2;
    const double nx = ox + nearest_t * dx, ny = oy + nearest_t * dy, nz = oz + nearest_t * dz;
    const double inside2 = r2 - (nx * nx + ny * ny + nz * nz);
    if (inside2 < 0) return false;  // the nearest point is outside: the ray passes by
    const double half_chord = std::sqrt(inside2 / speed2);
    const float enter = float(nearest_t - half_chord), exit = float(nearest_t + half_chord);
    if (enter > s.enter) {
        s.enter = enter;
        // The surface points straight out from the centre (or the axis).
        s.normal = {float(nx - half_chord * dx), float(ny - half_chord * dy), float(nz - half_chord * dz)};
    }
    s.exit = std::min(s.exit, exit);
    return s.enter <= s.exit;
}

// Where a ray meets one of the five plain shapes (the shape rules are in
// engine/geometry/primitives.hpp). `size` is the part's render size.
bool cut_by_shape(Stretch& s, PartShape shape, Vec3 size, Vec3 origin, Vec3 dir) {
    const Vec3 half = size * 0.5f;
    if (!cut_by_box(s, origin, dir, half)) return false;
    switch (shape) {
        case PartShape::Ball: return cut_by_round(s, origin, dir, half.x, false);
        case PartShape::Cylinder: return cut_by_round(s, origin, dir, half.y, true);
        case PartShape::Wedge:
            // The slope runs from the bottom front edge (y = -half.y,
            // z = -half.z) to the top back edge, so the solid is where
            // y / half.y <= z / half.z.
            return cut_by_plane(s, origin, dir, {0, half.z, -half.y}, 0);
        case PartShape::CornerWedge:
            // A pyramid on the bottom face with its tip at (+x, +y, -z).
            // Two of its sides are the box's own +x and -z faces; the other
            // two lean in from the bottom's -x edge and +z edge to the tip:
            // y / half.y <= x / half.x and y / half.y <= -z / half.z.
            return cut_by_plane(s, origin, dir, {-half.y, half.x, 0}, 0) &&
                   cut_by_plane(s, origin, dir, {0, half.z, half.y}, 0);
        default: return true;  // Block
    }
}

// The nearest triangle of a union's mesh that the ray crosses within
// [0, max_t), from either side. Tried only after the ray is known to cross
// the union's box, so most unions in a scene are never looped over.
bool nearest_triangle(const geometry::Mesh& mesh, Vec3 origin, Vec3 dir, float max_t, float* hit_t, Vec3* normal) {
    // Let a ray that runs exactly along an edge between two triangles count
    // as inside one of them, so it cannot slip between.
    constexpr float kEdge = 1e-6f;
    bool any = false;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Vec3 a = to_vec(mesh.positions[mesh.indices[i]]);
        const Vec3 ab = to_vec(mesh.positions[mesh.indices[i + 1]]) - a;
        const Vec3 ac = to_vec(mesh.positions[mesh.indices[i + 2]]) - a;
        // Moller-Trumbore: write the crossing point as a + u * ab + v * ac
        // and solve for u, v and the distance t in one go.
        const Vec3 p = cross(dir, ac);
        const float det = dot(ab, p);
        if (std::abs(det) < 1e-12f) continue;  // edge-on, or a triangle with no area
        const Vec3 from_a = origin - a;
        const float u = dot(from_a, p) / det;
        if (u < -kEdge || u > 1 + kEdge) continue;
        const Vec3 q = cross(from_a, ab);
        const float v = dot(dir, q) / det;
        if (v < -kEdge || u + v > 1 + kEdge) continue;
        const float t = dot(ac, q) / det;
        if (t < 0 || t >= max_t) continue;
        max_t = t;
        *hit_t = t;
        *normal = cross(ab, ac);  // outward: triangles wind counter-clockwise seen from outside
        any = true;
    }
    return any;
}

}  // namespace

const Instance* pick_part(const SceneParts& parts, const Ray& ray, float* hit_distance, Vec3* hit_normal) {
    const Instance* best = nullptr;
    float best_t = std::numeric_limits<float>::max();
    Vec3 best_normal{};
    auto test = [&](const PartDraw& d) {
        // Into the part's own frame: rotate by the transpose of its rotation.
        const auto& r = d.rotation;
        const Vec3 rel = ray.origin - d.position;
        const Vec3 o{r[0] * rel.x + r[3] * rel.y + r[6] * rel.z, r[1] * rel.x + r[4] * rel.y + r[7] * rel.z,
                     r[2] * rel.x + r[5] * rel.y + r[8] * rel.z};
        const Vec3 v = ray.direction;
        const Vec3 dir{r[0] * v.x + r[3] * v.y + r[6] * v.z, r[1] * v.x + r[4] * v.y + r[7] * v.z,
                       r[2] * v.x + r[5] * v.y + r[8] * v.z};
        // Only what is nearer than the best hit so far matters.
        Stretch s;
        s.exit = best_t;
        if (d.mesh && !d.skin) {
            // A union: its box first, then its triangles. Start the
            // triangle test where the ray enters the box, so its numbers
            // are the size of the part however far away the camera is.
            if (!cut_by_box(s, o, dir, d.size * 0.5f)) return;
            float t = 0;
            Vec3 n;
            if (!nearest_triangle(*d.mesh, o + dir * s.enter, dir, s.exit - s.enter, &t, &n)) return;
            s.enter += t;
            s.normal = dot(n, dir) > 0 ? -n : n;  // seen from inside: face the viewer
        } else if (d.skin) {
            // A jointed body part bends with its bones on the GPU; its
            // box is close enough for clicking on it.
            if (!cut_by_box(s, o, dir, d.size * 0.5f)) return;
        } else if (!cut_by_shape(s, d.shape, d.size, o, dir)) {
            return;
        }
        best_t = s.enter;
        best = d.source;
        // Back to the world. A ray that starts inside the part has no
        // surface to report, so it gets the direction back to the viewer.
        const Vec3 n = s.normal;
        best_normal = dot(n, n) > 0 ? normalize(Vec3{r[0] * n.x + r[1] * n.y + r[2] * n.z, r[3] * n.x + r[4] * n.y + r[5] * n.z,
                                                     r[6] * n.x + r[7] * n.y + r[8] * n.z})
                                    : -ray.direction;
    };
    for (const PartDraw& d : parts.opaque) test(d);
    for (const PartDraw& d : parts.transparent) test(d);
    if (best && hit_distance) *hit_distance = best_t;
    if (best && hit_normal) *hit_normal = best_normal;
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

bool read_emitter(const Instance& c, EmitterDraw* out) {
    const Instance* parent = c.parent();
    if (!c.is_a("ParticleEmitter") || !parent) return false;
    EmitterDraw& e = *out;
    e = EmitterDraw{};
    e.source = &c;
    if (parent->is_a("BasePart")) {
        const CFrame cf = get_or<CFrame>(*parent, "CFrame", CFrame{});
        e.position = to_vec(cf.pos);
        e.rotation = cf.rot;
        e.half_size = to_vec(get_or<goblocks::Vector3>(*parent, "Size", {4, 1, 2})) * 0.5f;
    } else if (parent->is_a("Attachment")) {
        // The attachment's CFrame is relative to its part; a loose one is in the world.
        const CFrame a = get_or<CFrame>(*parent, "CFrame", CFrame{});
        CFrame p;
        if (const Instance* part = parent->parent(); part && part->is_a("BasePart"))
            p = get_or<CFrame>(*part, "CFrame", CFrame{});
        const auto& r = p.rot;
        e.position = to_vec(p.pos) + Vec3{r[0] * a.pos.x + r[1] * a.pos.y + r[2] * a.pos.z,
                                          r[3] * a.pos.x + r[4] * a.pos.y + r[5] * a.pos.z,
                                          r[6] * a.pos.x + r[7] * a.pos.y + r[8] * a.pos.z};
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col)
                e.rotation[row * 3 + col] = r[row * 3] * a.rot[col] + r[row * 3 + 1] * a.rot[3 + col] +
                                            r[row * 3 + 2] * a.rot[6 + col];
    } else {
        return false;
    }
    auto enum_of = [&](const char* name, int32_t fallback) {
        return get_or<EnumValue>(c, name, EnumValue{nullptr, fallback}).value;
    };
    e.enabled = get_or<bool>(c, "Enabled", true);
    e.rate = number(c, "Rate", 20);
    e.lifetime = get_or<NumberRange>(c, "Lifetime", e.lifetime);
    e.speed = get_or<NumberRange>(c, "Speed", e.speed);
    e.rotation_range = get_or<NumberRange>(c, "Rotation", e.rotation_range);
    e.rot_speed = get_or<NumberRange>(c, "RotSpeed", e.rot_speed);
    const goblocks::Vector2 spread = get_or<goblocks::Vector2>(c, "SpreadAngle", {});
    e.spread_x = spread.x;
    e.spread_y = spread.y;
    e.emission_direction = enum_of("EmissionDirection", 1);
    e.shape = enum_of("Shape", 0);
    e.shape_in_out = enum_of("ShapeInOut", 0);
    e.shape_style = enum_of("ShapeStyle", 0);
    e.shape_partial = number(c, "ShapePartial", 1);
    e.acceleration = to_vec(get_or<goblocks::Vector3>(c, "Acceleration", {}));
    e.drag = number(c, "Drag", 0);
    e.locked_to_part = get_or<bool>(c, "LockedToPart", false);
    e.time_scale = number(c, "TimeScale", 1);
    e.size = get_or<NumberSequence>(c, "Size", e.size);
    e.transparency = get_or<NumberSequence>(c, "Transparency", e.transparency);
    e.color = get_or<ColorSequence>(c, "Color", e.color);
    e.brightness = number(c, "Brightness", 1);
    e.light_emission = number(c, "LightEmission", 0);
    e.z_offset = number(c, "ZOffset", 0);
    e.orientation = enum_of("Orientation", 0);
    return true;
}

}  // namespace goblocks::render
