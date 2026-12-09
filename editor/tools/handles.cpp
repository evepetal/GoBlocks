// See handles.hpp.
#include "handles.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace goblocks::tools {

using render::cross;
using render::dot;
using render::kPi;
using render::length;
using render::normalize;

namespace {

// Sizes in screen pixels. Picked to read clearly at Studio-like scale
// without covering small parts.
constexpr float kGapPx = 6;          // space between a box face and its handle
constexpr float kArrowPx = 56;       // arrow length
constexpr float kArrowHeadPx = 14;   // arrowhead length
constexpr float kScaleStemPx = 22;   // stem from face to ball centre
constexpr float kBallPx = 7;         // scale ball radius
constexpr float kRingGapPx = 14;     // ring radius beyond the box's bounding sphere
constexpr int kRingSegments = 72;
constexpr float kPickPx = 8;         // how close the pointer must be

// Axis colours: X red, Y green, Z blue, the convention of most 3D tools.
constexpr uint32_t kAxisColor[3] = {rgba(226, 74, 74), rgba(92, 196, 92), rgba(74, 134, 236)};
constexpr uint32_t kHotColor = rgba(255, 214, 80);

Vec2 sub(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
float len2(Vec2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }

}  // namespace

bool ViewInfo::project(Vec3 world, Vec2* screen) const {
    const float depth = dot(world - camera->position(), camera->look_vector());
    if (depth < camera->near_z) return false;
    const render::Mat4 vp = camera->projection(aspect()) * camera->view();
    const Vec3 ndc = render::transform_point(vp, world);
    screen->x = x + (ndc.x + 1) * 0.5f * width;
    screen->y = y + (1 - ndc.y) * 0.5f * height;
    return true;
}

Ray ViewInfo::ray(Vec2 s) const {
    const float nx = (s.x - x) / width * 2 - 1;
    const float ny = 1 - (s.y - y) / height * 2;
    return camera->ray(nx, ny, aspect());
}

float ViewInfo::stud_per_pixel(Vec3 world) const {
    const float depth = std::max(dot(world - camera->position(), camera->look_vector()), camera->near_z);
    const float half_fov = camera->fov_y_degrees * kPi / 360.0f;
    return 2 * depth * std::tan(half_fov) / std::max(height, 1.0f);
}

float distance_to_segment(Vec2 p, Vec2 a, Vec2 b) {
    const Vec2 ab = sub(b, a), ap = sub(p, a);
    const float l = ab.x * ab.x + ab.y * ab.y;
    const float t = l > 0 ? std::clamp((ap.x * ab.x + ap.y * ab.y) / l, 0.0f, 1.0f) : 0.0f;
    return len2(sub(p, Vec2{a.x + ab.x * t, a.y + ab.y * t}));
}

std::vector<HandleShape> layout_handles(HandleKind kind, const TransformBox& box, const ViewInfo& view) {
    std::vector<HandleShape> out;
    if (kind == HandleKind::None || !view.camera) return out;
    if (kind == HandleKind::Transform) {
        // Rings first: hit_test lets the later of two equally near handles
        // win, so where an arrow crosses a ring the arrow is picked.
        out = layout_handles(HandleKind::Rotate, box, view);
        for (HandleShape& arrow : layout_handles(HandleKind::Move, box, view)) out.push_back(std::move(arrow));
        return out;
    }
    const Vec3 centre = to_vec(box.frame.pos);
    const float px = view.stud_per_pixel(centre);

    if (kind == HandleKind::Rotate) {
        const float radius = length(box.size) * 0.5f + kRingGapPx * px;
        for (int a = 0; a < 3; ++a) {
            HandleShape s;
            s.handle = {HandleKind::Rotate, a, 1};
            s.direction = axis_of(box.frame, a);
            s.base = s.tip = centre;
            // Two axes spanning the ring's plane.
            const Vec3 u = axis_of(box.frame, (a + 1) % 3), v = axis_of(box.frame, (a + 2) % 3);
            s.visible = true;
            for (int i = 0; i <= kRingSegments; ++i) {
                const float t = float(i) / kRingSegments * 2 * kPi;
                Vec2 p;
                if (!view.project(centre + (u * std::cos(t) + v * std::sin(t)) * radius, &p)) {
                    s.visible = false;
                    break;
                }
                s.screen.push_back(p);
            }
            if (!s.visible) s.screen.clear();
            out.push_back(std::move(s));
        }
        return out;
    }

    const float reach = kind == HandleKind::Move ? kArrowPx : kScaleStemPx;
    for (int a = 0; a < 3; ++a)
        for (int sign : {1, -1}) {
            HandleShape s;
            s.handle = {kind, a, sign};
            s.direction = axis_of(box.frame, a) * float(sign);
            const float half = component(box.size, a) * 0.5f;
            s.base = centre + s.direction * (half + kGapPx * px);
            s.tip = s.base + s.direction * (reach * px);
            Vec2 b, t;
            s.visible = view.project(s.base, &b) && view.project(s.tip, &t);
            if (s.visible) s.screen = {b, t};
            out.push_back(std::move(s));
        }
    return out;
}

Handle hit_test(const std::vector<HandleShape>& shapes, Vec2 pointer) {
    Handle best;
    float best_d = kPickPx;
    for (const HandleShape& s : shapes) {
        if (!s.visible || s.screen.empty()) continue;
        float d = std::numeric_limits<float>::max();
        switch (s.handle.kind) {
            case HandleKind::Move:
                d = distance_to_segment(pointer, s.screen[0], s.screen[1]);
                break;
            case HandleKind::Scale:
                // The ball, with a little slack around it.
                d = std::max(0.0f, len2(sub(pointer, s.screen[1])) - kBallPx);
                break;
            case HandleKind::Rotate:
                for (size_t i = 0; i + 1 < s.screen.size(); ++i)
                    d = std::min(d, distance_to_segment(pointer, s.screen[i], s.screen[i + 1]));
                break;
            case HandleKind::None:
            case HandleKind::Transform:
                break;
        }
        if (d <= best_d) {
            best_d = d;
            best = s.handle;
        }
    }
    return best;
}

void draw_handles(const std::vector<HandleShape>& shapes, Handle hot, Overlay& out) {
    for (const HandleShape& s : shapes) {
        if (!s.visible || s.screen.empty()) continue;
        const bool is_hot = s.handle == hot;
        const uint32_t color = is_hot ? kHotColor : kAxisColor[s.handle.axis];
        const float thick = is_hot ? 3.5f : 2.5f;
        switch (s.handle.kind) {
            case HandleKind::Move: {
                const Vec2 b = s.screen[0], t = s.screen[1];
                const Vec2 d = sub(t, b);
                const float l = len2(d);
                if (l < kArrowHeadPx * 0.5f) {
                    // Pointing almost straight at the viewer: a dot reads
                    // better than a squashed arrow.
                    out.circles.push_back({t, 6, color, true});
                    break;
                }
                const Vec2 u{d.x / l, d.y / l}, n{-u.y, u.x};
                const float head = std::min(kArrowHeadPx, l * 0.6f);
                const Vec2 neck{t.x - u.x * head, t.y - u.y * head};
                out.lines.push_back({b, neck, color, thick});
                out.triangles.push_back({t, Vec2{neck.x + n.x * head * 0.45f, neck.y + n.y * head * 0.45f},
                                         Vec2{neck.x - n.x * head * 0.45f, neck.y - n.y * head * 0.45f}, color});
                break;
            }
            case HandleKind::Scale:
                out.lines.push_back({s.screen[0], s.screen[1], color, thick * 0.7f});
                out.circles.push_back({s.screen[1], is_hot ? kBallPx + 1.5f : kBallPx, color, true});
                break;
            case HandleKind::Rotate:
                for (size_t i = 0; i + 1 < s.screen.size(); ++i)
                    out.lines.push_back({s.screen[i], s.screen[i + 1], color, thick});
                break;
            case HandleKind::None:
            case HandleKind::Transform:
                break;
        }
    }
}

void draw_box(const TransformBox& box, const ViewInfo& view, uint32_t color, float thickness, Overlay& out) {
    const Vec3 c = to_vec(box.frame.pos);
    const Vec3 h[3] = {axis_of(box.frame, 0) * (box.size.x * 0.5f), axis_of(box.frame, 1) * (box.size.y * 0.5f),
                       axis_of(box.frame, 2) * (box.size.z * 0.5f)};
    auto corner = [&](int i) {
        return c + h[0] * ((i & 1) ? 1.0f : -1.0f) + h[1] * ((i & 2) ? 1.0f : -1.0f) + h[2] * ((i & 4) ? 1.0f : -1.0f);
    };
    // Corners i and j share an edge when their indices differ in one bit.
    for (int i = 0; i < 8; ++i)
        for (int bit : {1, 2, 4}) {
            const int j = i | bit;
            if (j == i) continue;
            Vec2 a, b;
            if (view.project(corner(i), &a) && view.project(corner(j), &b)) out.lines.push_back({a, b, color, thickness});
        }
}

}  // namespace goblocks::tools
