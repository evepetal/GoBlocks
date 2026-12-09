// Where the sun's shadow map looks. Plain maths, no GPU: the editor uses it
// to choose which parts cast (by culling against the light's view), and the
// renderer uses the same matrix to draw and read the map.
//
// One map covers the part of the camera's view nearer than kShadowDistance.
// Beyond that, parts are lit as if unshadowed; the shader fades shadows out
// over the last stretch so the edge does not show as a line.
#pragma once

#include "camera.hpp"
#include "render_math.hpp"

namespace goblocks::render {

constexpr int kShadowMapSize = 2048;     // texels along each side
constexpr float kShadowDistance = 250;   // studs from the camera
// How far toward the sun the map reaches beyond the covered area, so tall
// parts outside the view still cast into it.
constexpr float kShadowCasterReach = 500;

struct ShadowView {
    Mat4 view_projection;  // world to the map's clip space (depth 0..1)
    float texel = 1;       // studs per map texel, for the shader's bias
    float depth_range = 1; // studs from the map's near plane to its far one
};

// Fits an orthographic view from the sun around the slice of the camera's
// view out to kShadowDistance. The slice is wrapped in a sphere, so the map
// keeps its size as the camera turns, and its centre is snapped to whole
// texels, so shadow edges do not crawl as the camera moves.
ShadowView fit_shadow_view(const EditorCamera& camera, float aspect, Vec3 sun_direction);

// Orthographic projection for depth 0..1, looking down -Z: x and y in
// [-half, half] map to -1..1, distances near..far in front map to 0..1.
inline Mat4 orthographic(float half, float near_z, float far_z) {
    Mat4 p;
    p.at(0, 0) = 1 / half;
    p.at(1, 1) = 1 / half;
    p.at(2, 2) = -1 / (far_z - near_z);
    p.at(2, 3) = -near_z / (far_z - near_z);
    return p;
}

}  // namespace goblocks::render
