#version 450
// Draws ParticleEmitter particles: one instance per ParticleQuad
// (engine/render/particles.hpp), a quad already turned the way its
// Orientation asks and sized on the CPU. The six corners come from the
// vertex index, so there is no mesh.

layout(location = 0) in vec4 in_center;  // xyz: world centre; w: LightEmission (glow)
layout(location = 1) in vec4 in_right;   // xyz: half the quad's width, along its right
layout(location = 2) in vec4 in_up;      // xyz: half its height, along its up
layout(location = 3) in vec4 in_color;   // rgb premultiplied by a; a: opacity

layout(set = 1, binding = 0) uniform Camera {
    mat4 view_projection;
};

layout(location = 0) out vec2 corner;  // -1..1 across the quad
layout(location = 1) flat out vec4 color;
layout(location = 2) flat out float glow;

void main() {
    const vec2 corners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));
    corner = corners[gl_VertexIndex];
    color = in_color;
    glow = in_center.w;
    vec3 world = in_center.xyz + in_right.xyz * corner.x + in_up.xyz * corner.y;
    gl_Position = view_projection * vec4(world, 1.0);
}
