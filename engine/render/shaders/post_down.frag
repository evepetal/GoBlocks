#version 450
// Post effects: halves an image, averaging a 4x4 texel area with five
// filtered taps. For bloom's first step it keeps only what is brighter than
// the threshold. Drawn with sky.vert's full-screen triangle.

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D source;
layout(set = 3, binding = 0) uniform Down {
    vec4 texel;   // xy = 1 / the source's size
    vec4 params;  // x = threshold, or below 0 for none
};

void main() {
    vec2 uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    vec2 t = texel.xy;
    vec3 c = texture(source, uv).rgb * 4.0;
    c += texture(source, uv + vec2(-t.x, -t.y)).rgb;
    c += texture(source, uv + vec2(t.x, -t.y)).rgb;
    c += texture(source, uv + vec2(-t.x, t.y)).rgb;
    c += texture(source, uv + vec2(t.x, t.y)).rgb;
    c = min(c / 8.0, vec3(64.0));  // a few very bright pixels must not flood the picture
    if (params.x >= 0.0) {
        // Keep the part of each pixel above the threshold, keeping its hue.
        float peak = max(c.r, max(c.g, c.b));
        c *= max(peak - params.x, 0.0) / max(peak, 1e-4);
    }
    out_color = vec4(c, 1.0);
}
