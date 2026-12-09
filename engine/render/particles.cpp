// See particles.hpp and docs/design/0020-particle-emitters.md.
#include "particles.hpp"

#include <algorithm>
#include <cmath>

namespace goblocks::render {

namespace {

constexpr float kDegrees = kPi / 180;

// row-major rotation times a vector: the emitter's frame to the world.
Vec3 rotate(const std::array<float, 9>& r, Vec3 v) {
    return {r[0] * v.x + r[1] * v.y + r[2] * v.z, r[3] * v.x + r[4] * v.y + r[5] * v.z,
            r[6] * v.x + r[7] * v.y + r[8] * v.z};
}
// The transpose undoes a rotation: the world to the emitter's frame.
Vec3 unrotate(const std::array<float, 9>& r, Vec3 v) {
    return {r[0] * v.x + r[3] * v.y + r[6] * v.z, r[1] * v.x + r[4] * v.y + r[7] * v.z,
            r[2] * v.x + r[5] * v.y + r[8] * v.z};
}

// Turns v around a unit axis by angle radians (Rodrigues' formula).
Vec3 turn(Vec3 v, Vec3 axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1 - c));
}

// Enum.NormalId as a unit axis in the emitter's own frame.
Vec3 normal_axis(int32_t normal_id) {
    switch (normal_id) {
        case 0: return {1, 0, 0};   // Right
        case 2: return {0, 0, 1};   // Back
        case 3: return {-1, 0, 0};  // Left
        case 4: return {0, -1, 0};  // Bottom
        case 5: return {0, 0, -1};  // Front
        default: return {0, 1, 0};  // Top
    }
}

// Two unit vectors at right angles to d and to each other.
void perpendiculars(Vec3 d, Vec3* a, Vec3* b) {
    const Vec3 other = std::fabs(d.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    *a = normalize(cross(d, other));
    *b = cross(d, *a);
}

Vec3 scaled(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }

template <class Key>
size_t segment(const std::vector<Key>& keys, float t) {
    size_t i = 1;
    while (i + 1 < keys.size() && keys[i].time < t) ++i;
    return i;  // t lies between keys[i - 1] and keys[i]
}

}  // namespace

float sample(const NumberSequence& q, float t, float pick) {
    if (q.keys.empty()) return 0;
    if (q.keys.size() == 1) return q.keys[0].value + pick * q.keys[0].envelope;
    const size_t i = segment(q.keys, t);
    const auto &a = q.keys[i - 1], &b = q.keys[i];
    const float span = b.time - a.time;
    const float f = span > 0 ? std::clamp((t - a.time) / span, 0.0f, 1.0f) : 1.0f;
    const float value = a.value + (b.value - a.value) * f;
    const float envelope = a.envelope + (b.envelope - a.envelope) * f;
    return value + pick * envelope;
}

Vec3 sample(const ColorSequence& q, float t) {
    if (q.keys.empty()) return {1, 1, 1};
    if (q.keys.size() == 1) return {q.keys[0].value.r, q.keys[0].value.g, q.keys[0].value.b};
    const size_t i = segment(q.keys, t);
    const auto &a = q.keys[i - 1], &b = q.keys[i];
    const float span = b.time - a.time;
    const float f = span > 0 ? std::clamp((t - a.time) / span, 0.0f, 1.0f) : 1.0f;
    const Vec3 ca{a.value.r, a.value.g, a.value.b}, cb{b.value.r, b.value.g, b.value.b};
    return ca + (cb - ca) * f;
}

float ParticleSystem::pick(float lo, float hi) {
    if (!(hi > lo)) return lo;
    return std::uniform_real_distribution<float>(lo, hi)(rng_);
}
float ParticleSystem::pick(NumberRange r) { return pick(r.min, r.max); }

void ParticleSystem::emit(const Instance* emitter, int count) {
    if (count > 0) groups_[emitter].pending += count;
}

void ParticleSystem::clear(const Instance* emitter) {
    auto it = groups_.find(emitter);
    if (it != groups_.end()) it->second.live.clear();
}

size_t ParticleSystem::count() const {
    size_t n = 0;
    for (const auto& [source, g] : groups_) n += g.live.size();
    return n;
}

size_t ParticleSystem::count(const Instance* emitter) const {
    auto it = groups_.find(emitter);
    return it == groups_.end() ? 0 : it->second.live.size();
}

std::vector<Vec3> ParticleSystem::positions(const Instance* emitter) const {
    std::vector<Vec3> out;
    auto it = groups_.find(emitter);
    if (it == groups_.end()) return out;
    const EmitterDraw& e = it->second.emitter;
    for (const Particle& p : it->second.live)
        out.push_back(e.locked_to_part ? e.position + rotate(e.rotation, p.position) : p.position);
    return out;
}

void ParticleSystem::step(float dt, const std::vector<EmitterDraw>& emitters) {
    dt = std::max(dt, 0.0f);
    // Emitters that left the place take their particles with them. Emit
    // calls for an emitter not seen yet stay queued until it shows up.
    std::unordered_map<const Instance*, bool> present;
    for (const EmitterDraw& e : emitters) present[e.source] = true;
    for (auto it = groups_.begin(); it != groups_.end();) {
        if (present.count(it->first)) {
            ++it;
        } else if (it->second.pending == 0) {
            it = groups_.erase(it);
        } else {
            it->second.live.clear();
            ++it;
        }
    }

    for (const EmitterDraw& e : emitters) {
        Group& g = groups_[e.source];
        g.emitter = e;
        const float t = dt * std::clamp(e.time_scale, 0.0f, 1.0f);
        const Vec3 accel = e.locked_to_part ? unrotate(e.rotation, e.acceleration) : e.acceleration;
        // Drag halves the speed every 1 / Drag seconds (our reading of the
        // Creator Hub's wording; unverified). Negative Drag speeds up.
        const float slow = std::exp2(-e.drag * t);
        for (Particle& p : g.live) {
            p.age += t;
            p.velocity = (p.velocity + accel * t) * slow;
            p.position += p.velocity * t;
            p.rotation += p.rot_speed * t;
        }
        g.live.erase(std::remove_if(g.live.begin(), g.live.end(),
                                    [](const Particle& p) { return p.age >= p.lifetime; }),
                     g.live.end());

        int count = g.pending;
        g.pending = 0;
        if (e.enabled && e.rate > 0) {
            g.carry += e.rate * t;
            const float whole = std::floor(g.carry);
            g.carry -= whole;
            count += int(std::min(whole, float(kMaxParticlesPerEmitter)));
        }
        spawn(g, count);
    }
}

void ParticleSystem::spawn(Group& g, int count) {
    const EmitterDraw& e = g.emitter;
    count = int(std::min<size_t>(size_t(std::max(count, 0)), kMaxParticlesPerEmitter - g.live.size()));
    const Vec3 h = e.half_size;
    const Vec3 axis = normal_axis(e.emission_direction);
    std::uniform_real_distribution<float> unit(0, 1), signed_unit(-1, 1);
    std::normal_distribution<float> gauss(0, 1);
    for (int n = 0; n < count; ++n) {
        Vec3 local, dir = axis;
        // Where on the shape it starts, in the emitter's frame, and which
        // way is "out" there. Shapes other than Box send particles out
        // through their surface; Box sends them along EmissionDirection.
        // Sphere, Cylinder and Disc follow our reading of the Creator Hub
        // (unverified against Studio).
        const bool surface = e.shape_style == 1;
        switch (e.shape) {
            case 1: {  // Sphere: ShapePartial narrows it to a cap around EmissionDirection
                Vec3 a, b;
                perpendiculars(axis, &a, &b);
                const float cos_max = std::cos(std::clamp(e.shape_partial, 0.0f, 1.0f) * kPi);
                const float c = cos_max + (1 - cos_max) * unit(rng_);
                const float s = std::sqrt(std::max(0.0f, 1 - c * c)), phi = 2 * kPi * unit(rng_);
                dir = axis * c + a * (s * std::cos(phi)) + b * (s * std::sin(phi));
                const float r = surface ? 1 : std::cbrt(unit(rng_));
                local = scaled(dir * r, h);
                break;
            }
            case 2: {  // Cylinder along the part's height (Y), out through its side
                const float phi = 2 * kPi * unit(rng_);
                const float r = surface ? 1 : std::sqrt(unit(rng_));
                dir = {std::cos(phi), 0, std::sin(phi)};
                local = {dir.x * r * h.x, signed_unit(rng_) * h.y, dir.z * r * h.z};
                break;
            }
            case 3: {  // Disc across Y; ShapePartial is the share of the radius filled from the rim in
                const float inner = 1 - std::clamp(e.shape_partial, 0.0f, 1.0f);
                const float phi = 2 * kPi * unit(rng_);
                const float r = surface ? 1 : std::sqrt(inner * inner + (1 - inner * inner) * unit(rng_));
                local = {std::cos(phi) * r * h.x, 0, std::sin(phi) * r * h.z};
                break;
            }
            default: {  // Box
                local = {signed_unit(rng_) * h.x, signed_unit(rng_) * h.y, signed_unit(rng_) * h.z};
                if (surface) {
                    // Put it on a face, each face as likely as its area.
                    const float ax = h.y * h.z, ay = h.x * h.z, az = h.x * h.y;
                    const float u = unit(rng_) * (ax + ay + az);
                    const float side = unit(rng_) < 0.5f ? -1.0f : 1.0f;
                    if (u < ax) local.x = side * h.x;
                    else if (u < ax + ay) local.y = side * h.y;
                    else local.z = side * h.z;
                }
                break;
            }
        }
        if (e.shape_in_out == 1 || (e.shape_in_out == 2 && unit(rng_) < 0.5f)) dir = -dir;

        // SpreadAngle tips the direction by up to X degrees one way and Y
        // degrees the other.
        Vec3 a, b;
        perpendiculars(dir, &a, &b);
        dir = turn(dir, b, signed_unit(rng_) * e.spread_x * kDegrees);
        dir = turn(dir, a, signed_unit(rng_) * e.spread_y * kDegrees);

        Particle p;
        p.lifetime = std::max(pick(e.lifetime), 1e-3f);
        p.velocity = dir * pick(e.speed);
        p.position = local;
        if (!e.locked_to_part) {
            p.position = e.position + rotate(e.rotation, local);
            p.velocity = rotate(e.rotation, p.velocity);
        }
        p.rotation = pick(e.rotation_range);
        p.rot_speed = pick(e.rot_speed);
        p.size_pick = signed_unit(rng_);
        p.transparency_pick = signed_unit(rng_);
        g.live.push_back(p);
    }
}

void ParticleSystem::quads(const ParticleView& view, std::vector<ParticleQuad>* out) const {
    struct Sorted {
        float distance;
        ParticleQuad quad;
    };
    std::vector<Sorted> all;
    for (const auto& [source, g] : groups_) {
        const EmitterDraw& e = g.emitter;
        for (const Particle& p : g.live) {
            const float t = std::clamp(p.age / p.lifetime, 0.0f, 1.0f);
            const float size = sample(e.size, t, p.size_pick);
            const float alpha = 1 - std::clamp(sample(e.transparency, t, p.transparency_pick), 0.0f, 1.0f);
            if (size <= 0 || alpha <= 0) continue;

            Vec3 pos = p.position, vel = p.velocity;
            if (e.locked_to_part) {
                pos = e.position + rotate(e.rotation, pos);
                vel = rotate(e.rotation, vel);
            }
            const Vec3 to_camera = normalize(view.position - pos);
            pos += to_camera * e.z_offset;

            // Which way the quad faces (Orientation).
            Vec3 right = view.right, up = view.up;
            switch (e.orientation) {
                case 1:  // FacingCameraWorldUp: turns only about the world's up
                    up = {0, 1, 0};
                    right = normalize(cross(up, to_camera));
                    break;
                case 2:  // VelocityParallel: stretched along its path, turned to the camera
                    if (length(vel) > 1e-6f) {
                        up = normalize(vel);
                        right = normalize(cross(up, to_camera));
                    }
                    break;
                case 3:  // VelocityPerpendicular: lies across its path
                    if (length(vel) > 1e-6f) perpendiculars(normalize(vel), &right, &up);
                    break;
                default: break;
            }
            if (length(right) < 1e-6f) right = view.right;  // looking straight along up
            const float angle = p.rotation * kDegrees;
            const float c = std::cos(angle), s = std::sin(angle);
            const Vec3 r = (right * c + up * s) * (size / 2);
            const Vec3 u = (up * c - right * s) * (size / 2);

            // The scene image is linear light (post effects come after), and
            // Color3 values are sRGB, so turn them linear the way
            // common.glsl's to_linear does, then let Brightness scale the light.
            const Vec3 srgb = sample(e.color, t);
            const Vec3 color = Vec3{std::pow(srgb.x, 2.2f), std::pow(srgb.y, 2.2f), std::pow(srgb.z, 2.2f)} *
                               std::max(e.brightness, 0.0f);
            Sorted q{dot(pos - view.position, pos - view.position), {}};
            q.quad = {{pos.x, pos.y, pos.z}, std::clamp(e.light_emission, 0.0f, 1.0f),
                      {r.x, r.y, r.z}, 0, {u.x, u.y, u.z}, 0,
                      {color.x * alpha, color.y * alpha, color.z * alpha, alpha}};
            all.push_back(q);
        }
    }
    std::sort(all.begin(), all.end(), [](const Sorted& a, const Sorted& b) { return a.distance > b.distance; });
    out->clear();
    out->reserve(all.size());
    for (const Sorted& s : all) out->push_back(s.quad);
}

}  // namespace goblocks::render
