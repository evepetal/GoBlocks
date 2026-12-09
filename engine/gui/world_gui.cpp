// BillboardGuis and SurfaceGuis: interfaces placed in the 3D world. Each is
// laid out on its own canvas by build_layer; this file works out the
// canvas size and where it goes. Rules and guesses:
// docs/design/0032-world-gui.md.
#include <algorithm>
#include <cmath>
#include <variant>

#include "engine/core/instance.hpp"
#include "gui_layout.hpp"

namespace goblocks::gui {

namespace {

// Enum values from api/enums.gbapi.
constexpr int32_t kRight = 0, kTop = 1, kBack = 2, kLeft = 3, kBottom = 4;  // NormalId; 5 is Front
constexpr int32_t kPixelsPerStud = 1;                                        // SurfaceGuiSizingMode
// How far a SurfaceGui sits off its face, so it wins the depth test against
// the face it is drawn on.
constexpr float kSurfaceLift = 0.01f;

template <typename T>
T get_or(const Instance& inst, const char* prop, T fallback) {
    try {
        Value v = inst.get(prop, Access::Engine);
        if (auto* p = std::get_if<T>(&v)) return *p;
    } catch (const PropertyError&) {
        // Not a property of this class: keep the fallback.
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

Vector3 operator+(Vector3 a, Vector3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vector3 operator-(Vector3 a, Vector3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vector3 operator*(Vector3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float length(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

// A CFrame's rotation applied to a vector (rot is row-major: world = R * local).
Vector3 rotate(const CFrame& cf, Vector3 v) {
    const auto& r = cf.rot;
    return {r[0] * v.x + r[1] * v.y + r[2] * v.z, r[3] * v.x + r[4] * v.y + r[5] * v.z,
            r[6] * v.x + r[7] * v.y + r[8] * v.z};
}

// What a world interface sits on: a part's frame and size, or a point
// (an Attachment) with no size.
struct Seat {
    CFrame frame;
    Vector3 size;
};

bool seat_of(const Instance* target, Seat* out) {
    if (!target) return false;
    if (target->is_a("BasePart")) {
        out->frame = get_or<CFrame>(*target, "CFrame", {});
        out->size = get_or<Vector3>(*target, "Size", {4, 1, 2});
        return true;
    }
    if (target->is_a("Attachment")) {
        Seat part;
        if (!seat_of(target->parent(), &part)) return false;
        const CFrame local = get_or<CFrame>(*target, "CFrame", {});
        out->frame = part.frame;
        out->frame.pos = part.frame.pos + rotate(part.frame, local.pos);
        out->size = {};
        return true;
    }
    if (target->is_a("Model")) {  // its PrimaryPart (a guess: the docs do not say)
        const InstanceRef primary = get_or<InstanceRef>(*target, "PrimaryPart", {});
        return seat_of(primary.get(), out);
    }
    return false;
}

// Adornee if set, else the parent.
bool seat_for(const Instance& layer, Seat* out) {
    const InstanceRef adornee = get_or<InstanceRef>(layer, "Adornee", {});
    return seat_of(adornee ? adornee.get() : layer.parent(), out);
}

// A SurfaceGui covers one face of its part. Canvas x runs to the right and
// y downwards as someone outside the face sees it; on Top and Bottom the
// canvas top is towards the part's Front (a guess, to check in Studio).
bool place_surface(Instance& layer, const Seat& seat, WorldGui* out) {
    const int32_t face = get_or<EnumValue>(layer, "Face", EnumValue{nullptr, 5}).value;
    const Vector3 s = seat.size;
    // In the part's own axes: the face's outward normal, its right and up
    // directions, and its width and height in studs.
    Vector3 normal, right, up;
    float w = 0, h = 0;
    switch (face) {
        case kRight: normal = {1, 0, 0}, right = {0, 0, -1}, up = {0, 1, 0}, w = s.z, h = s.y; break;
        case kLeft: normal = {-1, 0, 0}, right = {0, 0, 1}, up = {0, 1, 0}, w = s.z, h = s.y; break;
        case kTop: normal = {0, 1, 0}, right = {1, 0, 0}, up = {0, 0, -1}, w = s.x, h = s.z; break;
        case kBottom: normal = {0, -1, 0}, right = {-1, 0, 0}, up = {0, 0, -1}, w = s.x, h = s.z; break;
        case kBack: normal = {0, 0, 1}, right = {1, 0, 0}, up = {0, 1, 0}, w = s.x, h = s.y; break;
        default: normal = {0, 0, -1}, right = {-1, 0, 0}, up = {0, 1, 0}, w = s.x, h = s.y; break;  // Front
    }
    if (w <= 0 || h <= 0) return false;
    Vector2 canvas = get_or<Vector2>(layer, "CanvasSize", {800, 600});
    if (get_or<EnumValue>(layer, "SizingMode", {}).value == kPixelsPerStud) {
        const float pps = std::max(1.0f, number(layer, "PixelsPerStud", 50));
        canvas = {w * pps, h * pps};
    }
    if (canvas.x <= 0 || canvas.y <= 0) return false;
    // ZOffset nudges one SurfaceGui in front of another on the same face.
    const float lift = kSurfaceLift * (1 + std::max(0.0f, number(layer, "ZOffset", 0)));
    const Vector3 n = rotate(seat.frame, normal), r = rotate(seat.frame, right), u = rotate(seat.frame, up);
    const float depth = face == kRight || face == kLeft ? s.x : face == kTop || face == kBottom ? s.y : s.z;
    const Vector3 centre = seat.frame.pos + n * (depth / 2 + lift);
    out->canvas = canvas;
    out->origin = centre - r * (w / 2) + u * (h / 2);
    out->axis_x = r * (w / canvas.x);
    out->axis_y = u * (-h / canvas.y);
    return true;
}

// A BillboardGui hangs from a point near its part and faces the camera.
// Size is studs for its scale and GUI pixels for its offset.
bool place_billboard(Instance& layer, const Seat& seat, const WorldView& view, WorldGui* out) {
    const Vector3 so = get_or<Vector3>(layer, "StudsOffset", {});
    const Vector3 world = get_or<Vector3>(layer, "StudsOffsetWorldSpace", {});
    // ExtentsOffset is meant in units of the part's extents; taken as studs
    // here (a guess).
    const Vector3 eo = get_or<Vector3>(layer, "ExtentsOffset", {});
    const Vector3 eo_world = get_or<Vector3>(layer, "ExtentsOffsetWorldSpace", {});
    out->anchor = seat.frame.pos + view.right * (so.x + eo.x) + view.up * (so.y + eo.y) +
                  view.back * (so.z + eo.z) + world + eo_world;
    const float distance = length(out->anchor - view.eye);
    const float max_distance = number(layer, "MaxDistance", INFINITY);
    if (max_distance > 0 && distance > max_distance) return false;
    if (distance <= 0) return false;
    const UDim2 size = get_or<UDim2>(layer, "Size", {});
    const float stud = view.pixels_per_stud / distance;  // GUI pixels per stud at the anchor
    out->canvas = {size.x.scale * stud + float(size.x.offset), size.y.scale * stud + float(size.y.offset)};
    if (out->canvas.x <= 0 || out->canvas.y <= 0) return false;
    // SizeOffset moves it by a share of its own size, y upwards (a guess).
    const Vector2 shift = get_or<Vector2>(layer, "SizeOffset", {});
    out->pivot = {out->canvas.x * (0.5f - shift.x), out->canvas.y * (0.5f + shift.y)};
    out->billboard = true;
    return true;
}

// Every enabled BillboardGui and SurfaceGui under `inst`, not looking inside
// other interfaces.
// shortcut: walks the whole Workspace every frame; keep a list of world
// interfaces up to date with the tree if this shows up in the profiler.
void collect(const Instance& inst, std::vector<Instance*>* out) {
    for (const auto& c : inst.children()) {
        if (c->is_a("BillboardGui") || c->is_a("SurfaceGui")) {
            if (get_or<bool>(*c, "Enabled", true)) out->push_back(c.get());
        } else if (!c->is_a("LayerCollector")) {
            collect(*c, out);
        }
    }
}

}  // namespace

std::vector<WorldGui> build_world_gui(const std::vector<const Instance*>& roots, const WorldView& view,
                                      TextEngine* text, ImageCache* images) {
    std::vector<Instance*> layers;
    for (const Instance* root : roots)
        if (root) collect(*root, &layers);
    std::vector<WorldGui> out;
    for (Instance* layer : layers) {
        Seat seat;
        if (!seat_for(*layer, &seat)) continue;
        WorldGui w;
        const bool placed = layer->is_a("BillboardGui") ? place_billboard(*layer, seat, view, &w)
                                                         : place_surface(*layer, seat, &w);
        if (!placed) continue;
        w.always_on_top = get_or<bool>(*layer, "AlwaysOnTop", false);
        const Vector3 middle = w.billboard ? w.anchor
                                           : w.origin + w.axis_x * (w.canvas.x / 2) + w.axis_y * (w.canvas.y / 2);
        w.distance = length(middle - view.eye);
        w.list = build_layer(*layer, w.canvas, text, images);
        out.push_back(std::move(w));
    }
    // Far to near, so nearer ones blend over farther ones; AlwaysOnTop ones
    // after all the others, so they cover them too.
    std::stable_sort(out.begin(), out.end(), [](const WorldGui& a, const WorldGui& b) {
        if (a.always_on_top != b.always_on_top) return b.always_on_top;
        return a.distance > b.distance;
    });
    return out;
}

}  // namespace goblocks::gui
