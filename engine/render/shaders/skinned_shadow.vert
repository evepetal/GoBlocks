#version 450
#extension GL_GOOGLE_include_directive : require
// Draws skinned parts into the sun's shadow map: shadow.vert with the
// vertex bent first, exactly as skinned.vert bends it, so the shadow of a
// bent arm matches the arm.
#include "skin.glsl"

layout(location = 0) in vec3 in_position;  // studs, rest pose, part's frame
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_row0;      // rotation row 0, position.x
layout(location = 3) in vec4 in_row1;
layout(location = 4) in vec4 in_row2;
layout(location = 8) in vec4 in_extra;     // w = first bone
layout(location = 10) in uvec4 in_bones;
layout(location = 11) in vec4 in_weights;

layout(set = 1, binding = 0) uniform Sun {
    mat4 sun_view_projection;
};

void main() {
    vec3 local_pos, local_normal;
    skin_vertex(in_position, in_normal, in_bones, in_weights, uint(in_extra.w), local_pos, local_normal);
    mat3 rot = transpose(mat3(in_row0.xyz, in_row1.xyz, in_row2.xyz));
    vec3 world_pos = rot * local_pos + vec3(in_row0.w, in_row1.w, in_row2.w);
    gl_Position = sun_view_projection * vec4(world_pos, 1.0);
}
