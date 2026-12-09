// The range of values the simulation accepts. Scripts can write anything
// into CFrame, Size, velocities and Gravity, including NaN, infinity or
// 1e30; Jolt asserts (or misbehaves) on those. Everything entering Jolt
// passes through these checks first, and a part that fails them is left
// out of the simulation (frozen where it is) instead of crashing the app.
#pragma once

#include <algorithm>
#include <cmath>

#include "engine/core/instance.hpp"

namespace goblocks::physics {

// Jolt runs in single precision; past about a million studs from the origin
// positions lose too much precision to simulate.
constexpr float kMaxCoordinate = 1.0e6f;
// The largest part size per axis Studio allows.
constexpr float kMaxPartSize = 2048.0f;
constexpr float kMinPartSize = 0.001f;
// Speed caps. Jolt's defaults (500 studs/s) would stop parts falling faster
// than real Roblox parts do; these are deliberately higher.
constexpr float kMaxSpeed = 10000.0f;         // studs per second
constexpr float kMaxAngularSpeed = 200.0f;    // radians per second
// The most pieces a 1/240 s step is cut into for fast spinning bodies. Each
// piece costs a whole simulation step, so this bounds the worst frame.
constexpr int kMaxSpinPieces = 16;
constexpr float kMaxGravity = 100000.0f;      // studs per second squared

inline bool is_finite(const Vector3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool is_finite(const CFrame& c) {
    for (float f : c.rot)
        if (!std::isfinite(f)) return false;
    return is_finite(c.pos);
}

inline bool within_world(const Vector3& p) {
    return std::fabs(p.x) <= kMaxCoordinate && std::fabs(p.y) <= kMaxCoordinate &&
           std::fabs(p.z) <= kMaxCoordinate;
}

// Scales v down to at most `limit` long. v must be finite.
inline Vector3 clamp_length(const Vector3& v, float limit) {
    float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len <= limit) return v;
    float s = limit / len;
    return {v.x * s, v.y * s, v.z * s};
}

// Size clamped to what a part can be. Non-finite axes are not fixed here;
// is_simulable refuses them.
inline Vector3 clamp_size(const Vector3& s) {
    return {std::clamp(s.x, kMinPartSize, kMaxPartSize), std::clamp(s.y, kMinPartSize, kMaxPartSize),
            std::clamp(s.z, kMinPartSize, kMaxPartSize)};
}

// True when the part's CFrame and Size can be handed to Jolt.
inline bool is_simulable(const Instance& part) {
    Value cf = part.get("CFrame", Access::Engine);
    Value size = part.get("Size", Access::Engine);
    auto* c = std::get_if<CFrame>(&cf);
    auto* s = std::get_if<Vector3>(&size);
    return c && s && is_finite(*c) && within_world(c->pos) && is_finite(*s);
}

}  // namespace goblocks::physics
