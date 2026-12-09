#version 450
// Draws parts into the sun's shadow map: depth only. Places each vertex the
// same way part.vert does, so a part's shadow matches its shape exactly.

layout(location = 0) in vec3 in_position;  // unit box space (studs for own meshes)
layout(location = 2) in vec4 in_row0;      // rotation row 0, position.x
layout(location = 3) in vec4 in_row1;
layout(location = 4) in vec4 in_row2;
layout(location = 5) in vec4 in_size;      // render size (1 for own meshes)

layout(set = 1, binding = 0) uniform Sun {
    mat4 sun_view_projection;
};

void main() {
    vec3 local_pos = in_position * in_size.xyz;
    mat3 rot = transpose(mat3(in_row0.xyz, in_row1.xyz, in_row2.xyz));
    vec3 world_pos = rot * local_pos + vec3(in_row0.w, in_row1.w, in_row2.w);
    gl_Position = sun_view_projection * vec4(world_pos, 1.0);
}
