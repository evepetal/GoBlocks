// See shadows.hpp.
#include "shadows.hpp"

#include <algorithm>
#include <cmath>

namespace goblocks::render {

ShadowView fit_shadow_view(const EditorCamera& camera, float aspect, Vec3 sun_direction) {
    // The eight corners of the camera's view between its near plane and
    // kShadowDistance.
    const float t = std::tan(camera.fov_y_degrees * kPi / 360.0f);
    const Vec3 eye = camera.position(), look = camera.look_vector(), right = camera.right_vector(),
               up = camera.up_vector();
    Vec3 corners[8];
    int n = 0;
    for (const float d : {camera.near_z, kShadowDistance})
        for (const float sx : {-1.0f, 1.0f})
            for (const float sy : {-1.0f, 1.0f})
                corners[n++] = eye + look * d + right * (sx * t * aspect * d) + up * (sy * t * d);
    Vec3 centre{};
    for (const Vec3& c : corners) centre = centre + c * (1.0f / 8);
    float radius = 0;
    for (const Vec3& c : corners) radius = std::max(radius, length(c - centre));
    // Round the radius up to a whole number of studs, so it does not change
    // (and resize every texel) with tiny camera turns.
    radius = std::ceil(radius);

    // The light's axes: back points at the sun. Any up works, as long as it
    // is not parallel to the sun.
    const Vec3 back = normalize(sun_direction);
    const Vec3 world_up = std::abs(back.y) > 0.99f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    const Vec3 x = normalize(cross(world_up, back));
    const Vec3 y = cross(back, x);

    // Snap the centre to the texel grid in the light's own plane.
    ShadowView v;
    v.texel = 2 * radius / kShadowMapSize;
    const float cx = std::floor(dot(centre, x) / v.texel) * v.texel;
    const float cy = std::floor(dot(centre, y) / v.texel) * v.texel;
    const float cz = dot(centre, back);
    const Vec3 snapped = x * cx + y * cy + back * cz;

    const Vec3 light_pos = snapped + back * (radius + kShadowCasterReach);
    v.depth_range = 2 * radius + kShadowCasterReach;
    v.view_projection = orthographic(radius, 0, v.depth_range) *
                        view_from_axes(light_pos, x, y, back);
    return v;
}

}  // namespace goblocks::render
