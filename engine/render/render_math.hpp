// Small vector and matrix maths for the renderer and the viewport camera.
//
// Kept deliberately tiny and header-only: the renderer needs a handful of
// operations, and a full maths library would be another dependency to vet.
// Matrices are column-major (m[col * 4 + row]) because that is what GLSL
// expects, so they can be copied straight into uniform buffers.
#pragma once

#include <cmath>

namespace goblocks::render {

constexpr float kPi = 3.14159265358979f;

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(float s, Vec3 a) { return a * s; }
inline Vec3& operator+=(Vec3& a, Vec3 b) { return a = a + b; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalize(Vec3 a) {
    const float l = length(a);
    return l > 0 ? a * (1.0f / l) : a;
}

struct Mat4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    float& at(int row, int col) { return m[col * 4 + row]; }
    float at(int row, int col) const { return m[col * 4 + row]; }
};

inline Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.at(row, k) * b.at(k, col);
            r.at(row, col) = s;
        }
    return r;
}

// Transforms a point (w = 1) and divides by w, as the GPU does after the
// vertex shader. Used by tests and by picking.
inline Vec3 transform_point(const Mat4& a, Vec3 p) {
    const float x = a.at(0, 0) * p.x + a.at(0, 1) * p.y + a.at(0, 2) * p.z + a.at(0, 3);
    const float y = a.at(1, 0) * p.x + a.at(1, 1) * p.y + a.at(1, 2) * p.z + a.at(1, 3);
    const float z = a.at(2, 0) * p.x + a.at(2, 1) * p.y + a.at(2, 2) * p.z + a.at(2, 3);
    const float w = a.at(3, 0) * p.x + a.at(3, 1) * p.y + a.at(3, 2) * p.z + a.at(3, 3);
    return w != 0 ? Vec3{x / w, y / w, z / w} : Vec3{x, y, z};
}

// Right-handed view matrix (camera looks down its own -Z, like Roblox's
// LookVector) from a position and orthonormal right / up / back axes.
inline Mat4 view_from_axes(Vec3 pos, Vec3 right, Vec3 up, Vec3 back) {
    Mat4 v;
    const Vec3 axes[3] = {right, up, back};
    for (int r = 0; r < 3; ++r) {
        v.at(r, 0) = axes[r].x;
        v.at(r, 1) = axes[r].y;
        v.at(r, 2) = axes[r].z;
        v.at(r, 3) = -dot(axes[r], pos);
    }
    return v;
}

// Perspective projection with reversed depth: the near plane lands on
// depth 1 and the far plane on depth 0. (Vulkan, Metal and D3D all use a
// 0..1 depth range, unlike classic OpenGL's -1..1.) fov_y is in radians.
// Clip-space Y points up; the renderer flips the viewport, not the matrix.
//
// Why reversed. Depth after the divide is about near / distance, so almost
// the whole view sits in a sliver of the range next to the far plane's
// value. Put the far plane at 1 and that sliver is where a float is
// coarsest (steps of 6e-8 just below 1): with near 0.5 and far 10,000, two
// faces a stud apart could not be told apart 1,000 studs away, and far
// walls flickered through each other. Put it at 0 and floats are densest
// exactly there, and the same two faces are told apart at a thousandth of
// a stud (tests/test_camera.cpp measures both). The renderer goes with it:
// it clears depth to 0 and keeps the greater value (renderer.cpp).
// docs/design/0012-reversed-depth.md has the rest.
inline Mat4 perspective(float fov_y, float aspect, float near_z, float far_z) {
    Mat4 p;
    const float f = 1.0f / std::tan(fov_y / 2);
    p.at(0, 0) = f / aspect;
    p.at(1, 1) = f;
    // View space looks down -Z, so a point at distance d has z = -d and
    // w = d. These two give depth = near * (far - d) / (d * (far - near)):
    // 1 at d = near, 0 at d = far.
    p.at(2, 2) = near_z / (far_z - near_z);
    p.at(2, 3) = near_z * far_z / (far_z - near_z);
    p.at(3, 2) = -1;
    p.at(3, 3) = 0;
    return p;
}

}  // namespace goblocks::render
