#version 450
// Post effects: doubles an image back up with a 3x3 tent filter. Bloom adds
// the result onto the larger level (the pipeline blends by adding); blur
// replaces it.

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D source;
layout(set = 3, binding = 0) uniform Up {
    vec4 texel;  // xy = 1 / the source's (smaller) size
};

void main() {
    vec2 uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    vec2 t = texel.xy;
    vec3 c = texture(source, uv).rgb * 4.0;
    c += (texture(source, uv + vec2(t.x, 0)).rgb + texture(source, uv - vec2(t.x, 0)).rgb +
          texture(source, uv + vec2(0, t.y)).rgb + texture(source, uv - vec2(0, t.y)).rgb) * 2.0;
    c += texture(source, uv + t).rgb + texture(source, uv - t).rgb + texture(source, uv + vec2(t.x, -t.y)).rgb +
         texture(source, uv + vec2(-t.x, t.y)).rgb;
    out_color = vec4(c / 16.0, 1.0);
}
