// See transform.hpp.
#include "transform.hpp"

namespace goblocks::tools {

using render::cross;
using render::dot;
using render::normalize;

void orthonormalize(CFrame& cf) {
    Vec3 x = normalize(axis_of(cf, 0));
    Vec3 y = axis_of(cf, 1);
    y = normalize(y - x * dot(x, y));
    const Vec3 z = cross(x, y);  // right-handed: back = right x up
    set_axes(cf, x, y, z);
}

CFrame rotate_about(const CFrame& cf, Vec3 pivot, Vec3 axis, float angle) {
    CFrame out;
    const Vec3 offset = to_vec(cf.pos) - pivot;
    out.pos = to_vector3(pivot + rotate_vector(offset, axis, angle));
    set_axes(out, rotate_vector(axis_of(cf, 0), axis, angle), rotate_vector(axis_of(cf, 1), axis, angle),
             rotate_vector(axis_of(cf, 2), axis, angle));
    orthonormalize(out);
    return out;
}

bool closest_on_line(const Ray& ray, Vec3 origin, Vec3 dir, float* t) {
    // Standard closest points between two lines: solve for the parameters
    // where the connecting segment is perpendicular to both.
    const Vec3 w = origin - ray.origin;
    const float b = dot(dir, ray.direction);
    const float denom = 1 - b * b;  // both directions are unit length
    // About 2 degrees: closer to parallel, a few pixels of pointer movement
    // would throw the part a very long way.
    if (denom < 1e-3f) return false;
    const float d = dot(dir, w), e = dot(ray.direction, w);
    *t = (b * e - d) / denom;
    return true;
}

bool ray_plane(const Ray& ray, Vec3 point, Vec3 normal, Vec3* hit) {
    const float denom = dot(ray.direction, normal);
    if (std::fabs(denom) < 1e-4f) return false;
    const float t = dot(point - ray.origin, normal) / denom;
    if (t < 0) return false;
    *hit = ray.origin + ray.direction * t;
    return true;
}

}  // namespace goblocks::tools
