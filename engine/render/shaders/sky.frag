#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 out_color;

layout(set = 3, binding = 0) uniform Sky {
    vec4 camera_right;   // xyz, scaled by tan(fov/2) * aspect
    vec4 camera_up;      // xyz, scaled by tan(fov/2)
    vec4 camera_look;
    vec4 sun_direction;
};

void main() {
    vec3 dir = normalize(camera_look.xyz + camera_right.xyz * ndc.x + camera_up.xyz * ndc.y);
    out_color = vec4(to_srgb(sky_color(dir, sun_direction.xyz)), 1.0);
}
