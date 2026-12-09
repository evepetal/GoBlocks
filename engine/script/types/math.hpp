// Vector and rotation math shared by the data type bindings. Rotations are
// 3x3 row-major matrices (CFrame::rot), whose columns are the right, up and
// back axes.
#pragma once

#include <array>
#include <cmath>

#include "engine/core/value.hpp"

namespace goblocks::script::math {

using Mat3 = std::array<float, 9>;

inline Vector3 add(Vector3 a, Vector3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vector3 sub(Vector3 a, Vector3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vector3 scale(Vector3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vector3 cross(Vector3 a, Vector3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(Vector3 a) { return std::sqrt(dot(a, a)); }
// A zero vector stays zero rather than becoming NaN.
inline Vector3 unit(Vector3 a) {
    float l = length(a);
    return l > 0 ? scale(a, 1 / l) : Vector3{};
}
inline Vector3 lerp(Vector3 a, Vector3 b, float t) { return add(a, scale(sub(b, a), t)); }

inline Vector3 mul(const Mat3& m, Vector3 v) {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z};
}
inline Mat3 mul(const Mat3& a, const Mat3& b) {
    Mat3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    return r;
}
inline Mat3 transpose(const Mat3& m) { return {m[0], m[3], m[6], m[1], m[4], m[7], m[2], m[5], m[8]}; }
inline Vector3 column(const Mat3& m, int c) { return {m[c], m[3 + c], m[6 + c]}; }
inline Mat3 from_columns(Vector3 x, Vector3 y, Vector3 z) {
    return {x.x, y.x, z.x, x.y, y.y, z.y, x.z, y.z, z.z};
}

// Rotations about one axis, right-handed, angle in radians.
inline Mat3 rot_x(float a) { float c = std::cos(a), s = std::sin(a); return {1, 0, 0, 0, c, -s, 0, s, c}; }
inline Mat3 rot_y(float a) { float c = std::cos(a), s = std::sin(a); return {c, 0, s, 0, 1, 0, -s, 0, c}; }
inline Mat3 rot_z(float a) { float c = std::cos(a), s = std::sin(a); return {c, -s, 0, s, c, 0, 0, 0, 1}; }

// Unit quaternion (x, y, z, w) to matrix and back.
Mat3 from_quaternion(float x, float y, float z, float w);
void to_quaternion(const Mat3& m, float& x, float& y, float& z, float& w);
Mat3 from_axis_angle(Vector3 axis, float angle);
// Gram-Schmidt: the nearest proper rotation, keeping the back (Z) axis.
Mat3 orthonormalize(const Mat3& m);

// Euler angles of a rotation in radians, reliable at and near gimbal lock
// (the middle angle at +-90 degrees), where the first and last angles turn
// about the same axis and the last one is reported as 0.
// to_euler_yxz: R = Ry(y) * Rx(x) * Rz(z), the order Orientation uses.
// to_euler_xyz: R = Rx(x) * Ry(y) * Rz(z), the order CFrame.Angles uses.
void to_euler_yxz(const Mat3& m, double& x, double& y, double& z);
void to_euler_xyz(const Mat3& m, double& x, double& y, double& z);

// CFrame composition: a * b, and the inverse.
CFrame compose(const CFrame& a, const CFrame& b);
CFrame inverse(const CFrame& c);
// Spherical interpolation of rotation, linear of position.
CFrame lerp(const CFrame& a, const CFrame& b, float t);

}  // namespace goblocks::script::math
