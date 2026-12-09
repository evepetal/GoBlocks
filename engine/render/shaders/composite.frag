#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// Post effects, last pass: the scene with depth of field or blur, plus
// bloom and sun rays, turned to sRGB, then ColorCorrection, which runs
// after bloom (research/studio-screenshots.md, check 1). Writes the 8-bit
// image the editor shows.

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D scene;    // linear colour, alpha = distance in studs
layout(set = 2, binding = 1) uniform sampler2D bloom;    // the bloom chain's largest level
layout(set = 2, binding = 2) uniform sampler2D blurred;  // the blur chain's largest level
layout(set = 2, binding = 3) uniform sampler2D rays;     // sun rays, half size
layout(set = 3, binding = 0) uniform Composite {
    vec4 bloom_params;  // x = on, y = Intensity divided over the chain's levels
    vec4 blur_params;   // x = 0 none, 1 BlurEffect (all blurred), 2 depth of field
    vec4 focus;         // DepthOfField: x FocusDistance, y InFocusRadius, z NearIntensity, w FarIntensity
    vec4 rays_params;   // x = on
    vec4 correction;    // ColorCorrection: x on, y Brightness, z Contrast, w Saturation
    vec4 tint;          // rgb TintColor
};

// How blurred a pixel this far away is: sharp within InFocusRadius of
// FocusDistance, then blurring over the next InFocusRadius (at least 4
// studs) up to the near or far intensity.
float out_of_focus(float dist) {
    float edge = max(abs(focus.y), 4.0);
    float far = smoothstep(0.0, 1.0, (dist - focus.x - focus.y) / edge) * focus.w;
    float near = smoothstep(0.0, 1.0, (focus.x - focus.y - dist) / edge) * focus.z;
    return max(far, near);
}

void main() {
    vec2 uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    vec4 s = texture(scene, uv);
    vec3 c = s.rgb;
    if (blur_params.x > 1.5) c = mix(c, texture(blurred, uv).rgb, out_of_focus(s.a));
    else if (blur_params.x > 0.5) c = texture(blurred, uv).rgb;
    if (bloom_params.x > 0.5) c += texture(bloom, uv).rgb * bloom_params.y;
    if (rays_params.x > 0.5) c += texture(rays, uv).rgb;
    c = to_srgb(c);
    if (correction.x > 0.5) {
        c += correction.y;
        c = (c - 0.5) * (1.0 + correction.z) + 0.5;
        float grey = dot(c, vec3(0.299, 0.587, 0.114));
        c = mix(vec3(grey), c, 1.0 + correction.w);
        c = clamp(c * tint.rgb, 0.0, 1.0);
    }
    out_color = vec4(c, 1.0);
}
