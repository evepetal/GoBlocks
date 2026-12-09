#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// SunRaysEffect: from each pixel, step toward the sun on screen and count
// how much open sky lies on the way. Parts in between leave dark streaks.
// Drawn at half size.

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D scene;  // alpha holds distance; the sky is kSkyDistance
layout(set = 3, binding = 0) uniform Rays {
    vec4 sun;    // xy = the sun's place on screen (0..1, may be off screen), z = Intensity, w = Spread
    vec4 color;  // rgb, the sun's colour
};

void main() {
    vec2 uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    const int kSteps = 40;
    // Spread 1 lets rays reach about half way from the sun to the pixel.
    vec2 stride = (sun.xy - uv) * clamp(sun.w, 0.0, 2.0) * 0.5 / float(kSteps);
    vec2 p = uv;
    float light = 0.0, weight = 1.0, total = 0.0;
    for (int i = 0; i < kSteps; ++i) {
        p += stride;
        float open_sky = step(kSkyDistance * 0.5, texture(scene, p).a);
        light += open_sky * weight;
        total += weight;
        weight *= 0.95;
    }
    // Brightest near the sun, fading over about half the screen.
    float near = clamp(1.0 - length((uv - sun.xy) * vec2(1.6, 1.0)), 0.0, 1.0);
    out_color = vec4(color.rgb * (light / total) * near * near * sun.z * 1.5, 1.0);
}
