#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// The sky behind everything: the dome from common.glsl, then the sun, the
// moon and the stars. All drawn here; no texture files.

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 out_color;

layout(set = 3, binding = 0) uniform Sky {
    vec4 camera_right;   // xyz, scaled by tan(fov/2) * aspect
    vec4 camera_up;      // xyz, scaled by tan(fov/2)
    vec4 camera_look;
    SkyParams sky;
};

// Angle in radians between two unit vectors, accurate when they are close
// (acos loses precision there, and the sun and moon are small).
float angle_between(vec3 a, vec3 b) { return 2.0 * asin(clamp(length(a - b) * 0.5, 0.0, 1.0)); }

// Stars: the sky split into cells on the faces of a cube around the
// camera. A cell holds a star with a chance in proportion to how much of
// the sky it covers (cells near the cube's edges cover less), so stars are
// spread evenly and StarCount is about how many there are in the whole sky.
float stars(vec3 dir) {
    const float cells = 120.0;
    vec3 a = abs(dir);
    vec3 p = dir / max(a.x, max(a.y, a.z)) * cells;
    vec3 cell = floor(p);
    // Derivatives before the early return: they need every pixel of a quad.
    float width = max(fwidth(p.x) + fwidth(p.y) + fwidth(p.z), 1e-3);
    float r = length(p) / cells;  // 1 at a face's middle, up to 1.73 at a corner
    if (hash13(cell) >= sky.misc.y / (r * r * r)) return 0.0;
    // Where in its cell the star sits, on the cube face (the face's own
    // axis is left out, or stars would thin out toward each face's middle).
    vec3 on_face = vec3(lessThan(a, vec3(max(a.x, max(a.y, a.z)))));
    vec3 centre = cell + 0.2 + 0.6 * vec3(hash13(cell + 17.0), hash13(cell + 31.0), hash13(cell + 47.0));
    float d = length((p - centre) * on_face);
    return smoothstep(width * 1.2, 0.0, d) * mix(0.3, 1.0, hash13(cell + 59.0));
}

void main() {
    vec3 dir = normalize(camera_look.xyz + camera_right.xyz * ndc.x + camera_up.xyz * ndc.y);
    vec3 c = sky_dome(dir, sky);
    float day = sky.misc.x;
    float above = smoothstep(-0.02, 0.01, dir.y);  // the ground hides what is below the horizon

    if (sky.misc.y > 0.0) c += vec3(0.9, 0.92, 1.0) * stars(dir) * (1.0 - day) * above;

    if (sky.misc.w > 0.5) {
        // Moon: a pale disc with soft grey patches, fainter by day.
        float m = angle_between(dir, sky.moon.xyz);
        float moon_r = sky.moon.w * 0.25;
        float disc = 1.0 - smoothstep(moon_r * 0.92, moon_r, m);
        vec3 side = normalize(cross(sky.moon.xyz, abs(sky.moon.y) < 0.99 ? vec3(0, 1, 0) : vec3(1, 0, 0)));
        vec2 uv = vec2(dot(dir, side), dot(dir, cross(sky.moon.xyz, side))) / max(moon_r, 1e-4);
        float patches = value_noise(uv * 2.5 + 7.0) * 0.6 + value_noise(uv * 6.0) * 0.4;
        c = mix(c, to_linear(vec3(0.86, 0.88, 0.9)) * mix(0.65, 1.0, patches), disc * mix(1.0, 0.3, day) * above);

        // Sun: a bright core with a glow around it. SunAngularSize spans
        // the glow; the core is about a quarter of it.
        float s = angle_between(dir, sky.sun.xyz);
        float r = sky.sun.w * 0.5;
        float core = 1.0 - smoothstep(r * 0.22, r * 0.27, s);
        float glow = pow(max(1.0 - s / max(r, 1e-4), 0.0), 2.0);
        c += to_linear(vec3(1.0, 0.96, 0.86)) * (core * 6.0 + glow * 0.6) * above;
    }
    out_color = vec4(c * sky.misc.z, kSkyDistance);  // linear: post effects turn it to sRGB
}
