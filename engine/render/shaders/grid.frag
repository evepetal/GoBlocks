#version 450
// Stud grid lines: a faint line every stud and a stronger one every four,
// anti-aliased with screen-space derivatives and faded with distance so the
// far grid does not shimmer.

layout(location = 0) in vec3 world_pos;
layout(location = 0) out vec4 out_color;

layout(set = 3, binding = 0) uniform GridLook {
    vec4 camera_position;
};

float lines(vec2 p, float spacing) {
    vec2 q = p / spacing;
    vec2 w = fwidth(q);
    vec2 g = abs(fract(q - 0.5) - 0.5) / max(w, vec2(1e-4));
    float line = 1.0 - min(min(g.x, g.y), 1.0);
    // Lines thinner than a pixel get fainter instead of flickering.
    return line * clamp(1.0 - max(w.x, w.y) * 1.5, 0.0, 1.0);
}

void main() {
    float dist = length(camera_position.xyz - world_pos);
    float fade = clamp(1.0 - dist / 400.0, 0.0, 1.0);
    float a = max(lines(world_pos.xz, 1.0) * 0.07, lines(world_pos.xz, 4.0) * 0.16) * fade;
    out_color = vec4(0.0, 0.0, 0.0, a);
}
