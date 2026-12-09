// Small maths the transform tools need on top of render_math.hpp: reading
// and building CFrame rotations, turning about an axis, snapping, and the
// two ray tests every handle drag uses.
//
// CFrame.rot is row-major with columns right, up and back (Roblox's
// component order, see ARCHITECTURE.md), so axis i of a CFrame is column i.
#pragma once

#include <array>
#include <cmath>

#include "engine/core/value.hpp"
#include "engine/render/camera.hpp"
#include "engine/render/render_math.hpp"

namespace goblocks::tools {

using render::Ray;
using render::Vec3;

inline Vec3 to_vec(const goblocks::Vector3& v) { return {v.x, v.y, v.z}; }
inline goblocks::Vector3 to_vector3(Vec3 v) { return {v.x, v.y, v.z}; }

// Column i of the rotation: 0 = right (X), 1 = up (Y), 2 = back (Z).
inline Vec3 axis_of(const CFrame& cf, int i) { return {cf.rot[0 + i], cf.rot[3 + i], cf.rot[6 + i]}; }

inline void set_axes(CFrame& cf, Vec3 x, Vec3 y, Vec3 z) {
    cf.rot = {x.x, y.x, z.x, x.y, y.y, z.y, x.z, y.z, z.z};
}

// Unit vector along world axis i (0 = X, 1 = Y, 2 = Z).
inline Vec3 world_axis(int i) { return {i == 0 ? 1.0f : 0.0f, i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f}; }

inline float component(Vec3 v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }
inline void set_component(Vec3& v, int i, float value) { (i == 0 ? v.x : i == 1 ? v.y : v.z) = value; }

// Turns v by `angle` radians about the unit vector `axis` (right-handed:
// counter-clockwise when the axis points at the viewer).
inline Vec3 rotate_vector(Vec3 v, Vec3 axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return v * c + render::cross(axis, v) * s + axis * (render::dot(axis, v) * (1 - c));
}

// Turns a whole CFrame about a world-space axis through `pivot`: the
// position swings around the pivot and the axes turn with it. The axes are
// re-orthonormalised so many small drags cannot slowly skew a part.
CFrame rotate_about(const CFrame& cf, Vec3 pivot, Vec3 axis, float angle);

// Makes the rotation orthonormal again (Gram-Schmidt on right and up).
void orthonormalize(CFrame& cf);

// Rounds value to the nearest multiple of step. A step of zero or less
// means "no snapping" and returns value unchanged.
inline float snap(float value, float step) { return step > 0 ? std::round(value / step) * step : value; }

// The parameter t of the point on the line `origin + t * dir` (dir unit
// length) that is closest to the ray. Returns false when the ray is almost
// parallel to the line, where the answer jumps wildly with tiny pointer
// moves and a drag should hold still instead.
bool closest_on_line(const Ray& ray, Vec3 origin, Vec3 dir, float* t);

// Where the ray meets the plane through `point` with unit `normal`.
// Returns false for a ray parallel to the plane or pointing away from it.
bool ray_plane(const Ray& ray, Vec3 point, Vec3 normal, Vec3* hit);

}  // namespace goblocks::tools
