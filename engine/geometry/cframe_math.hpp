// Small CFrame helpers for geometry code. CFrame.rot is row-major R00..R22
// and its columns are the right, up and back vectors, as in the Roblox API.
// A point p in the CFrame's space is pos + rot * p in the parent space.
#pragma once

#include <cmath>

#include "../core/value.hpp"

namespace goblocks::geometry {

inline Vector3 operator+(Vector3 a, Vector3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vector3 operator-(Vector3 a, Vector3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vector3 operator*(Vector3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vector3 cross(Vector3 a, Vector3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(Vector3 a) { return std::sqrt(dot(a, a)); }
inline Vector3 normalized(Vector3 a) {
    float l = length(a);
    return l > 0 ? a * (1.0f / l) : Vector3{};
}
inline Vector3 scaled(Vector3 a, Vector3 s) { return {a.x * s.x, a.y * s.y, a.z * s.z}; }

// rot * v
inline Vector3 rotate(const CFrame& c, Vector3 v) {
    const auto& r = c.rot;
    return {r[0] * v.x + r[1] * v.y + r[2] * v.z,
            r[3] * v.x + r[4] * v.y + r[5] * v.z,
            r[6] * v.x + r[7] * v.y + r[8] * v.z};
}
// transpose(rot) * v: the inverse rotation, since rot is orthonormal.
inline Vector3 unrotate(const CFrame& c, Vector3 v) {
    const auto& r = c.rot;
    return {r[0] * v.x + r[3] * v.y + r[6] * v.z,
            r[1] * v.x + r[4] * v.y + r[7] * v.z,
            r[2] * v.x + r[5] * v.y + r[8] * v.z};
}
inline Vector3 to_world(const CFrame& c, Vector3 local) { return c.pos + rotate(c, local); }
inline Vector3 to_local(const CFrame& c, Vector3 world) { return unrotate(c, world - c.pos); }

// a * b: b expressed in a's space, brought into a's parent space.
inline CFrame multiply(const CFrame& a, const CFrame& b) {
    CFrame out;
    out.pos = to_world(a, b.pos);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            out.rot[i * 3 + j] = a.rot[i * 3 + 0] * b.rot[0 * 3 + j] +
                                 a.rot[i * 3 + 1] * b.rot[1 * 3 + j] +
                                 a.rot[i * 3 + 2] * b.rot[2 * 3 + j];
    return out;
}
inline CFrame inverse(const CFrame& c) {
    CFrame out;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out.rot[i * 3 + j] = c.rot[j * 3 + i];
    out.pos = unrotate(c, Vector3{} - c.pos);
    return out;
}
inline CFrame translation(Vector3 p) {
    CFrame c;
    c.pos = p;
    return c;
}

}  // namespace goblocks::geometry
