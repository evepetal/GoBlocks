#version 450
// A particle's sprite: GoBlocks' own soft round dot, brightest in the
// middle and fading to nothing at the edge. Blending is premultiplied
// (colour * 1 + target * (1 - alpha)), so lowering the written alpha by
// LightEmission moves the particle from covering what is behind it (0)
// to adding its light on top (1) in the same pipeline.

layout(location = 0) in vec2 corner;
layout(location = 1) flat in vec4 color;
layout(location = 2) flat in float glow;

layout(location = 0) out vec4 out_color;

void main() {
    float d = dot(corner, corner);
    if (d >= 1.0) discard;
    float fade = (1.0 - d) * (1.0 - d);
    out_color = vec4(color.rgb * fade, color.a * fade * (1.0 - glow));
}
