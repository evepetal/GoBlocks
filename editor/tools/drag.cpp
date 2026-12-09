// See drag.hpp.
#include "drag.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace goblocks::tools {

using render::cross;
using render::dot;
using render::kPi;
using render::length;
using render::normalize;

namespace {

// Roblox's smallest part size.
constexpr float kMinPartSize = 0.001f;

// The furthest one handle drag can move or grow a part. Near the horizon a
// small pointer move maps to a huge distance along the axis; this keeps a
// slip of the mouse from sending a part thousands of studs away.
constexpr float kMaxDragStuds = 2048;

float clamp_drag(float d) { return std::clamp(d, -kMaxDragStuds, kMaxDragStuds); }

int shape_of(const Instance& part) {
    if (!part.is_a("Part")) return 1;  // wedges, trusses, meshes: box-like for scaling
    try {
        Value v = part.get("Shape", Access::Engine);
        if (auto* e = std::get_if<EnumValue>(&v)) return e->value;
    } catch (const PropertyError&) {
    }
    return 1;
}

void write(Instance& part, const char* prop, Value v) {
    // The editor may move anything it can select, including Locked parts
    // picked in the Explorer, so it writes with engine access.
    part.set(prop, std::move(v), Access::Engine);
}

std::string number(float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", std::round(v * 1000) / 1000);
    return buf;
}

// The world-space outward normal of the face of `d` that `p` (a point on its
// surface) lies on. Blocks and wedges use the box face the point is nearest
// to, which is exact for blocks; balls use the direction from the centre.
Vec3 surface_normal(const render::PartDraw& d, Vec3 p) {
    Vec3 axes[3];
    for (int j = 0; j < 3; ++j) axes[j] = {d.rotation[j], d.rotation[3 + j], d.rotation[6 + j]};
    const Vec3 rel = p - d.position;
    if (d.shape == geometry::PartShape::Ball) return normalize(rel);
    int best = 0;
    float best_ratio = -1, sign = 1;
    for (int j = 0; j < 3; ++j) {
        const float half = std::max(component(d.size, j) * 0.5f, 1e-6f);
        const float local = dot(rel, axes[j]);
        if (std::fabs(local) / half > best_ratio) {
            best_ratio = std::fabs(local) / half;
            best = j;
            sign = local < 0 ? -1.0f : 1.0f;
        }
    }
    return axes[best] * sign;
}

const render::PartDraw* find_draw(const render::SceneParts& s, const Instance* src) {
    for (const auto* list : {&s.opaque, &s.transparent})
        for (const render::PartDraw& d : *list)
            if (d.source == src) return &d;
    return nullptr;
}

}  // namespace

void Drag::capture(const std::vector<Instance*>& targets) {
    parts_.clear();
    for (Instance* p : targets)
        parts_.push_back({p->weak_from_this(), part_cframe(*p), part_size(*p), shape_of(*p)});
    changed_ = false;
    angle_ = 0;
    last_amount_ = 0;
    last_offset_ = {};
}

bool Drag::begin(Handle handle, const TransformBox& box, const std::vector<Instance*>& targets,
                 const Instance* primary, const Ray& ray) {
    active_ = false;
    if (handle.kind == HandleKind::None || targets.empty()) return false;
    box_ = box;
    handle_ = handle;
    kind_ = handle.kind;
    free_ = false;
    primary_is_ball_ = primary && shape_of(*primary) == 0;
    const Vec3 centre = to_vec(box.frame.pos);
    const Vec3 axis = axis_of(box.frame, handle.axis);

    switch (handle.kind) {
        case HandleKind::Move:
            axis_ = axis;
            line_origin_ = centre;
            if (!closest_on_line(ray, line_origin_, axis_, &t0_)) return false;
            break;
        case HandleKind::Scale:
            axis_ = axis * float(handle.sign);
            line_origin_ = centre + axis_ * (component(box.size, handle.axis) * 0.5f);
            if (!closest_on_line(ray, line_origin_, axis_, &t0_)) return false;
            break;
        case HandleKind::Rotate: {
            axis_ = axis;
            Vec3 hit;
            if (!ray_plane(ray, centre, axis_, &hit)) return false;
            ring_start_ = ring_prev_ = normalize(hit - centre);
            if (length(hit - centre) < 1e-4f) return false;
            break;
        }
        case HandleKind::None:
            return false;
    }
    capture(targets);
    active_ = true;
    return true;
}

bool Drag::begin_free(const std::vector<Instance*>& targets, Vec3 grab, const Ray& ray,
                      const render::SceneParts* scene) {
    active_ = false;
    follow_ = false;
    if (targets.empty()) return false;
    Vec3 hit;
    if (!ray_plane(ray, grab, Vec3{0, 1, 0}, &hit)) return false;
    kind_ = HandleKind::Move;
    handle_ = {};
    free_ = true;
    grab_ = hit;
    if (scene) {
        // Copied once: nothing but the dragged parts moves during the drag.
        auto dragged = [&](const render::PartDraw& d) {
            return std::find(targets.begin(), targets.end(), d.source) != targets.end();
        };
        others_ = {};
        std::copy_if(scene->opaque.begin(), scene->opaque.end(), std::back_inserter(others_.opaque),
                     [&](const render::PartDraw& d) { return !dragged(d); });
        std::copy_if(scene->transparent.begin(), scene->transparent.end(), std::back_inserter(others_.transparent),
                     [&](const render::PartDraw& d) { return !dragged(d); });
        group_ = fit_box(targets, CFrame{});
        grab_from_centre_ = hit - to_vec(group_.frame.pos);
        follow_ = true;
    }
    capture(targets);
    active_ = true;
    return true;
}

bool Drag::update(const Ray& ray, const SnapSettings& settings, DragModifiers mods) {
    if (!active_) return false;
    const float move_step = settings.snap_move ? settings.move_step : 0;

    if (free_ && follow_) {
        // Land on whatever surface is under the pointer: the group's box
        // touches it on the face turned towards the surface's normal, and
        // slides along the surface keeping the clicked point under the
        // pointer. Over empty space it falls back to the horizontal plane.
        float dist = 0;
        if (const Instance* src = render::pick_part(others_, ray, &dist))
            if (const render::PartDraw* d = find_draw(others_, src)) {
                const Vec3 point = ray.origin + ray.direction * dist;
                const Vec3 n = surface_normal(*d, point);
                // How far the group's world box reaches along n from its centre.
                const Vec3 half = group_.size * 0.5f;
                const float reach = std::fabs(n.x) * half.x + std::fabs(n.y) * half.y + std::fabs(n.z) * half.z;
                const Vec3 centre0 = to_vec(group_.frame.pos);
                // Keep the clicked point under the pointer along the surface.
                const Vec3 along = grab_from_centre_ - n * dot(grab_from_centre_, n);
                Vec3 centre = point - along + n * reach;
                // Grid snap only on the axes the surface runs along; the
                // contact itself stays exact.
                if (std::fabs(n.x) < 0.5f) centre.x = snap(centre.x, move_step);
                if (std::fabs(n.y) < 0.5f) centre.y = snap(centre.y, move_step);
                if (std::fabs(n.z) < 0.5f) centre.z = snap(centre.z, move_step);
                const Vec3 offset = centre - centre0;
                last_offset_ = offset;
                return apply_move(offset);
            }
    }
    if (free_) {
        Vec3 hit;
        if (!ray_plane(ray, grab_, Vec3{0, 1, 0}, &hit)) return false;
        Vec3 offset = hit - grab_;
        offset = {clamp_drag(offset.x), 0, clamp_drag(offset.z)};
        offset = {snap(offset.x, move_step), 0, snap(offset.z, move_step)};
        last_offset_ = offset;
        return apply_move(offset);
    }

    switch (kind_) {
        case HandleKind::Move: {
            float t;
            if (!closest_on_line(ray, line_origin_, axis_, &t)) return false;
            const float delta = snap(clamp_drag(t - t0_), move_step);
            last_amount_ = delta;
            return apply_move(axis_ * delta);
        }
        case HandleKind::Scale: {
            float t;
            if (!closest_on_line(ray, line_origin_, axis_, &t)) return false;
            const float delta = snap(clamp_drag(t - t0_), move_step);
            last_amount_ = delta;
            // With snapping on, a part cannot be scaled below one step,
            // unless it already was smaller.
            const float extent = component(box_.size, handle_.axis);
            const float min_extent =
                move_step > 0 ? std::min(move_step, std::max(extent, kMinPartSize)) : kMinPartSize;
            return apply_scale(delta, mods, min_extent);
        }
        case HandleKind::Rotate: {
            const Vec3 centre = to_vec(box_.frame.pos);
            Vec3 hit;
            if (!ray_plane(ray, centre, axis_, &hit) || length(hit - centre) < 1e-4f) return false;
            const Vec3 now = normalize(hit - centre);
            // Add up the small turn since last frame, so dragging past half
            // a turn keeps going instead of flipping to the short way round.
            angle_ += std::atan2(dot(cross(ring_prev_, now), axis_), dot(ring_prev_, now));
            ring_prev_ = now;
            const float step = settings.snap_rotate ? settings.rotate_step * kPi / 180 : 0;
            const float angle = snap(angle_, step);
            last_amount_ = angle * 180 / kPi;
            return apply_rotate(angle);
        }
        case HandleKind::None:
            break;
    }
    return false;
}

bool Drag::apply_move(Vec3 offset) {
    bool wrote = false;
    for (const Start& s : parts_) {
        auto p = s.part.lock();
        if (!p) continue;
        CFrame cf = s.cframe;
        cf.pos = to_vector3(to_vec(cf.pos) + offset);
        write(*p, "CFrame", cf);
        wrote = true;
    }
    changed_ = length(offset) > 0;
    return wrote;
}

bool Drag::apply_rotate(float angle) {
    bool wrote = false;
    const Vec3 pivot = to_vec(box_.frame.pos);
    for (const Start& s : parts_) {
        auto p = s.part.lock();
        if (!p) continue;
        write(*p, "CFrame", angle == 0 ? s.cframe : rotate_about(s.cframe, pivot, axis_, angle));
        wrote = true;
    }
    changed_ = angle != 0;
    return wrote;
}

bool Drag::apply_scale(float delta, DragModifiers mods, float min_extent) {
    const int a = handle_.axis;
    const float extent = component(box_.size, a);
    if (extent <= 0) return false;
    // New extent of the box along the dragged axis: one side moves, or both
    // with Ctrl.
    const float grow = mods.ctrl ? 2 * delta : delta;
    const float new_extent = std::max(extent + grow, min_extent);
    const float k = new_extent / extent;
    last_amount_ = (new_extent - extent) / (mods.ctrl ? 2 : 1);

    // The point that stays put: the opposite face's centre, or the box
    // centre with Ctrl.
    const Vec3 centre = to_vec(box_.frame.pos);
    const Vec3 anchor = mods.ctrl ? centre : centre - axis_ * (extent * 0.5f);
    // A ball only makes sense scaled evenly, so it always scales like Shift.
    const bool uniform = mods.shift || primary_is_ball_;
    const Vec3 box_axes[3] = {axis_of(box_.frame, 0), axis_of(box_.frame, 1), axis_of(box_.frame, 2)};
    float factor[3] = {1, 1, 1};
    for (int b = 0; b < 3; ++b)
        if (b == a || uniform) factor[b] = k;

    bool wrote = false;
    for (const Start& s : parts_) {
        auto p = s.part.lock();
        if (!p) continue;
        // Position: stretch the part's offset from the anchor along each
        // scaled box axis.
        const Vec3 rel = to_vec(s.cframe.pos) - anchor;
        Vec3 pos = anchor;
        for (int b = 0; b < 3; ++b) pos += box_axes[b] * (dot(rel, box_axes[b]) * factor[b]);
        // Size: each of the part's own axes that lines up with a scaled box
        // axis grows by that axis's factor. Parts turned at an angle to the
        // box only move; stretching them would shear them.
        Vec3 size = s.size;
        float part_factor[3] = {1, 1, 1};
        for (int j = 0; j < 3; ++j)
            for (int b = 0; b < 3; ++b)
                if (std::fabs(dot(axis_of(s.cframe, j), box_axes[b])) > 0.999f) part_factor[j] = factor[b];
        // Keep round shapes round: whichever axis changed carries the
        // others that must match it.
        auto changed_factor = [&](int from, int to) {
            for (int j = from; j <= to; ++j)
                if (part_factor[j] != 1) return part_factor[j];
            return 1.0f;
        };
        if (s.shape == 0) {
            // Ball: all three axes.
            part_factor[0] = part_factor[1] = part_factor[2] = changed_factor(0, 2);
        } else if (s.shape == 2) {
            // Cylinder: its round cross-section is Y by Z.
            part_factor[1] = part_factor[2] = changed_factor(1, 2);
        }
        for (int j = 0; j < 3; ++j)
            set_component(size, j, std::max(component(s.size, j) * part_factor[j], kMinPartSize));
        CFrame cf = s.cframe;
        cf.pos = to_vector3(pos);
        write(*p, "Size", to_vector3(size));
        write(*p, "CFrame", cf);
        wrote = true;
    }
    changed_ = k != 1;
    return wrote;
}

void Drag::restore() {
    for (const Start& s : parts_)
        if (auto p = s.part.lock()) {
            write(*p, "Size", to_vector3(s.size));
            write(*p, "CFrame", s.cframe);
        }
    changed_ = false;
}

const char* Drag::step_name() const {
    if (free_) return "Drag";
    switch (kind_) {
        case HandleKind::Move: return "Move";
        case HandleKind::Scale: return "Scale";
        case HandleKind::Rotate: return "Rotate";
        case HandleKind::None: break;
    }
    return "";
}

std::string Drag::describe() const {
    if (free_) return "Drag " + number(last_offset_.x) + ", " + number(last_offset_.z) + " studs";
    switch (kind_) {
        case HandleKind::Move: return "Move " + number(last_amount_) + " studs";
        case HandleKind::Scale: return "Scale " + number(last_amount_) + " studs";
        case HandleKind::Rotate: return "Rotate " + number(last_amount_) + "\xC2\xB0";
        case HandleKind::None: break;
    }
    return "";
}

}  // namespace goblocks::tools
