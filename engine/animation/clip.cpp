#include "clip.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "engine/formats/files.hpp"
#include "engine/formats/format_error.hpp"

namespace goblocks::animation {

namespace {

// PoseEasingStyle values (api/enums.gbapi).
enum Style : int32_t { Linear = 0, Constant = 1, Elastic = 2, Cubic = 3, Bounce = 4, CubicV2 = 5 };
enum Direction : int32_t { In = 0, Out = 1, InOut = 2 };

template <class T>
T read(const Instance& i, const char* prop, T fallback) {
    Value v = i.get(prop, Access::Engine);
    if (auto* x = std::get_if<T>(&v)) return *x;
    return fallback;
}

int32_t read_enum(const Instance& i, const char* prop, int32_t fallback) {
    Value v = i.get(prop, Access::Engine);
    if (auto* e = std::get_if<EnumValue>(&v)) return e->value;
    return fallback;
}

void read_poses(const Instance& parent, double time, Clip& clip) {
    for (const auto& child : parent.children()) {
        if (!child->is_a("Pose")) continue;
        if (read<double>(*child, "Weight", 1) != 0) {
            clip.joints[child->name()].push_back({time, read<CFrame>(*child, "CFrame", {}),
                                                  read_enum(*child, "EasingStyle", Linear),
                                                  read_enum(*child, "EasingDirection", In)});
        }
        read_poses(*child, time, clip);
    }
}

// The "out" shape of each style: fast at the start, settling at the end.
// The In shape is this one turned round (1 - out(1 - x)).
double ease_out(int32_t style, double x) {
    switch (style) {
        case Constant: return 0;  // never reached: ease() holds the pose
        case Cubic:
        case CubicV2: return 1 - std::pow(1 - x, 3);
        case Elastic: {
            if (x <= 0 || x >= 1) return x;
            // A spring settling: overshoots, then rings down. Our own
            // constants: about one and a half wobbles, gone by the end.
            const double period = 0.3;
            return std::pow(2.0, -10 * x) * std::sin((x - period / 4) * (2 * std::numbers::pi) / period) + 1;
        }
        case Bounce: {
            // A ball dropped onto the target: a fall, then three smaller
            // bounces, each parabola a quarter the height of the last.
            const double g = 7.5625, w = 2.75;
            if (x < 1 / w) return g * x * x;
            if (x < 2 / w) { x -= 1.5 / w; return g * x * x + 0.75; }
            if (x < 2.5 / w) { x -= 2.25 / w; return g * x * x + 0.9375; }
            x -= 2.625 / w;
            return g * x * x + 0.984375;
        }
        default: return x;  // Linear and anything unknown
    }
}

struct Quat {
    double x, y, z, w;
};

Quat to_quat(const std::array<float, 9>& m) {
    // Shepperd's method: build from the largest of the four candidates.
    double t = m[0] + m[4] + m[8];
    if (t > 0) {
        double s = std::sqrt(t + 1) * 2;
        return {(m[7] - m[5]) / s, (m[2] - m[6]) / s, (m[3] - m[1]) / s, s / 4};
    }
    if (m[0] > m[4] && m[0] > m[8]) {
        double s = std::sqrt(1 + m[0] - m[4] - m[8]) * 2;
        return {s / 4, (m[1] + m[3]) / s, (m[2] + m[6]) / s, (m[7] - m[5]) / s};
    }
    if (m[4] > m[8]) {
        double s = std::sqrt(1 + m[4] - m[0] - m[8]) * 2;
        return {(m[1] + m[3]) / s, s / 4, (m[5] + m[7]) / s, (m[2] - m[6]) / s};
    }
    double s = std::sqrt(1 + m[8] - m[0] - m[4]) * 2;
    return {(m[2] + m[6]) / s, (m[5] + m[7]) / s, s / 4, (m[3] - m[1]) / s};
}

std::array<float, 9> to_matrix(Quat q) {
    double n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n == 0) return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    double x = q.x / n, y = q.y / n, z = q.z / n, w = q.w / n;
    return {float(1 - 2 * (y * y + z * z)), float(2 * (x * y - z * w)), float(2 * (x * z + y * w)),
            float(2 * (x * y + z * w)), float(1 - 2 * (x * x + z * z)), float(2 * (y * z - x * w)),
            float(2 * (x * z - y * w)), float(2 * (y * z + x * w)), float(1 - 2 * (x * x + y * y))};
}

const Instance* find_sequence(const Instance& root) {
    if (root.is_a("KeyframeSequence")) return &root;
    for (const auto& c : root.children())
        if (const Instance* found = find_sequence(*c)) return found;
    return nullptr;
}

}  // namespace

Clip clip_from_sequence(const Instance& sequence) {
    Clip clip;
    clip.loop = read<bool>(sequence, "Loop", true);
    clip.priority = read_enum(sequence, "Priority", 2);
    for (const auto& kf : sequence.children()) {
        if (!kf->is_a("Keyframe")) continue;
        const double time = std::max(0.0, read<double>(*kf, "Time", 0));
        clip.length = std::max(clip.length, time);
        clip.keyframes.push_back({time, kf->name()});
        read_poses(*kf, time, clip);
        for (const auto& m : kf->children())
            if (m->is_a("KeyframeMarker")) clip.markers.push_back({time, m->name(), read<std::string>(*m, "Value", "")});
    }
    auto by_time = [](const auto& a, const auto& b) { return a.time < b.time; };
    for (auto& [name, keys] : clip.joints) std::stable_sort(keys.begin(), keys.end(), by_time);
    std::stable_sort(clip.markers.begin(), clip.markers.end(), by_time);
    std::stable_sort(clip.keyframes.begin(), clip.keyframes.end(), by_time);
    return clip;
}

std::shared_ptr<const Clip> load_clip(const std::string& content_id, std::string& error) {
    std::string path = content_id;
    if (path.rfind("file://", 0) == 0) path = path.substr(7);
    if (path.empty()) {
        error = "AnimationId is empty";
        return nullptr;
    }
    if (path.find("://") != std::string::npos) {
        error = "only local files can be loaded offline, not " + content_id;
        return nullptr;
    }
    try {
        formats::LoadResult file = formats::open_file(path);
        for (const auto& root : file.roots)
            if (const Instance* seq = find_sequence(*root))
                return std::make_shared<const Clip>(clip_from_sequence(*seq));
        error = path + " holds no KeyframeSequence";
    } catch (const std::exception& e) {
        error = e.what();
    }
    return nullptr;
}

double ease(int32_t style, int32_t direction, double alpha) {
    alpha = std::clamp(alpha, 0.0, 1.0);
    if (style == Constant) return 0;
    // UNVERIFIED: the older styles (Cubic, Elastic, Bounce) are reported to
    // run In and Out the other way round from TweenService, which CubicV2
    // was added to fix. We follow that report: for them, "In" is the
    // settling shape.
    if (style != CubicV2 && style != Linear && direction != InOut) direction = direction == In ? Out : In;
    auto out = [style](double x) { return ease_out(style, x); };
    auto in = [&out](double x) { return 1 - out(1 - x); };
    switch (direction) {
        case Out: return out(alpha);
        case InOut: return alpha < 0.5 ? in(alpha * 2) / 2 : 0.5 + out(alpha * 2 - 1) / 2;
        default: return in(alpha);
    }
}

CFrame blend(const CFrame& a, const CFrame& b, double alpha) {
    CFrame out;
    out.pos = {float(a.pos.x + (b.pos.x - a.pos.x) * alpha), float(a.pos.y + (b.pos.y - a.pos.y) * alpha),
               float(a.pos.z + (b.pos.z - a.pos.z) * alpha)};
    Quat p = to_quat(a.rot), q = to_quat(b.rot);
    double d = p.x * q.x + p.y * q.y + p.z * q.z + p.w * q.w;
    if (d < 0) {  // the short way round
        q = {-q.x, -q.y, -q.z, -q.w};
        d = -d;
    }
    double s0 = 1 - alpha, s1 = alpha;
    if (d < 0.9995) {  // nearly equal rotations: the straight line is exact enough
        double angle = std::acos(d);
        s0 = std::sin((1 - alpha) * angle) / std::sin(angle);
        s1 = std::sin(alpha * angle) / std::sin(angle);
    }
    out.rot = to_matrix({p.x * s0 + q.x * s1, p.y * s0 + q.y * s1, p.z * s0 + q.z * s1, p.w * s0 + q.w * s1});
    return out;
}

CFrame sample(const std::vector<PoseKey>& keys, double t) {
    if (keys.empty()) return {};
    if (t <= keys.front().time) return keys.front().cframe;
    if (t >= keys.back().time) return keys.back().cframe;
    auto next = std::upper_bound(keys.begin(), keys.end(), t, [](double v, const PoseKey& k) { return v < k.time; });
    const PoseKey& a = *(next - 1);
    const PoseKey& b = *next;
    const double span = b.time - a.time;
    if (span <= 0) return b.cframe;
    return blend(a.cframe, b.cframe, ease(a.style, a.direction, (t - a.time) / span));
}

}  // namespace goblocks::animation
