// Small CFrame helpers the physics module needs: composing, inverting and
// applying rigid transforms. CFrame.rot is row-major and its columns are the
// right, up and back vectors, so world = rot * local + pos.
//
// Kept inside engine/physics on purpose: if engine/core grows its own CFrame
// arithmetic (the Luau CFrame type will need it), switch to that and delete
// this file.
#pragma once

#include "engine/core/value.hpp"

namespace goblocks::physics {

inline Vector3 rotate(const CFrame& c, const Vector3& v) {
    const auto& r = c.rot;
    return {r[0] * v.x + r[1] * v.y + r[2] * v.z,
            r[3] * v.x + r[4] * v.y + r[5] * v.z,
            r[6] * v.x + r[7] * v.y + r[8] * v.z};
}

inline Vector3 point_to_world(const CFrame& c, const Vector3& p) {
    Vector3 v = rotate(c, p);
    return {v.x + c.pos.x, v.y + c.pos.y, v.z + c.pos.z};
}

// a * b: b expressed in a's space, brought to the space a lives in.
inline CFrame mul(const CFrame& a, const CFrame& b) {
    CFrame out;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            out.rot[i * 3 + j] = a.rot[i * 3 + 0] * b.rot[0 * 3 + j] +
                                 a.rot[i * 3 + 1] * b.rot[1 * 3 + j] +
                                 a.rot[i * 3 + 2] * b.rot[2 * 3 + j];
    out.pos = point_to_world(a, b.pos);
    return out;
}

// Rotations are orthonormal, so the inverse rotation is the transpose.
inline CFrame inverse(const CFrame& c) {
    CFrame out;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out.rot[i * 3 + j] = c.rot[j * 3 + i];
    Vector3 p = rotate(out, c.pos);
    out.pos = {-p.x, -p.y, -p.z};
    return out;
}

}  // namespace goblocks::physics
