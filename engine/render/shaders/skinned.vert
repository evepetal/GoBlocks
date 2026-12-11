#version 450
#extension GL_GOOGLE_include_directive : require
// Draws skinned parts (Jointed bodies): part.vert, except that each vertex
// is first bent by its bones (skin.glsl). The mesh is in studs in the
// part's own frame, so the instance's size is 1, as for union meshes.
// Every part that shares one skin is one instanced draw; each instance
// finds its own bones through in_extra.w.
#include "skin.glsl"

layout(location = 0) in vec3 in_position;  // studs, rest pose, part's frame
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_row0;      // rotation row 0, position.x
layout(location = 3) in vec4 in_row1;
layout(location = 4) in vec4 in_row2;
layout(location = 5) in vec4 in_size;      // 1, w = top mark
layout(location = 6) in vec4 in_color;     // sRGB colour, a = opacity
layout(location = 7) in vec4 in_material;  // pattern, scale, contrast, roughness
layout(location = 8) in vec4 in_extra;     // specular, emissive, reflectance, first bone
layout(location = 9) in vec3 in_vertex_color;
layout(location = 10) in uvec4 in_bones;   // indices into the skin's bones
layout(location = 11) in vec4 in_weights;  // add up to 1
layout(location = 12) in vec4 in_maps;     // as in part.vert
layout(location = 13) in vec4 in_surface;
layout(location = 14) in vec2 in_uv;       // the mesh's texture coordinates
layout(location = 15) in vec4 in_tint;     // SurfaceAppearance.Color

layout(set = 1, binding = 0) uniform Camera {
    mat4 view_projection;
};

layout(location = 0) out vec3 world_pos;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec3 local_pos;
layout(location = 3) out vec3 local_normal;
layout(location = 4) out vec4 color;
layout(location = 5) flat out vec4 material;
layout(location = 6) flat out vec4 extra;
layout(location = 7) flat out vec4 size;
layout(location = 8) flat out vec4 maps;
layout(location = 9) flat out vec4 surface;
layout(location = 10) out vec2 mesh_uv;
layout(location = 11) flat out vec4 tint;

void main() {
    skin_vertex(in_position, in_normal, in_bones, in_weights, uint(in_extra.w), local_pos, local_normal);
    mat3 rot = transpose(mat3(in_row0.xyz, in_row1.xyz, in_row2.xyz));
    world_pos = rot * local_pos + vec3(in_row0.w, in_row1.w, in_row2.w);
    world_normal = rot * local_normal;
    color = vec4(in_color.rgb * in_vertex_color, in_color.a);
    material = in_material;
    extra = in_extra;
    size = in_size;
    maps = in_maps;
    surface = in_surface;
    mesh_uv = in_uv;
    tint = in_tint;
    gl_Position = view_projection * vec4(world_pos, 1.0);
}
