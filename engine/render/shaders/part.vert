#version 450
// Draws every part of one shape in a single instanced call: the mesh is the
// unit shape, and each instance carries its part's transform, size, colour
// and material settings (see PartInstance in renderer.cpp).

layout(location = 0) in vec3 in_position;  // unit box space
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_row0;      // rotation row 0, position.x
layout(location = 3) in vec4 in_row1;
layout(location = 4) in vec4 in_row2;
layout(location = 5) in vec4 in_size;      // render size, w = top mark
layout(location = 6) in vec4 in_color;     // sRGB colour, a = opacity
layout(location = 7) in vec4 in_material;  // pattern, scale, contrast, roughness
layout(location = 8) in vec4 in_extra;     // specular, emissive, reflectance, unused
layout(location = 9) in vec3 in_vertex_color;  // white for shapes, face colours for unions
layout(location = 12) in vec4 in_maps;     // surface map layers: colour, normal, roughness, metalness
layout(location = 13) in vec4 in_surface;  // studs per tile
layout(location = 14) in vec2 in_uv;       // the mesh's texture coordinates
layout(location = 15) in vec4 in_tint;     // SurfaceAppearance.Color

layout(set = 1, binding = 0) uniform Camera {
    mat4 view_projection;
};

layout(location = 0) out vec3 world_pos;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec3 local_pos;     // studs, from the part's centre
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
    local_pos = in_position * in_size.xyz;
    // Scaling a unit mesh unevenly bends its normals; dividing by the scale
    // (the inverse transpose of a diagonal matrix) bends them back.
    local_normal = normalize(in_normal / max(in_size.xyz, vec3(1e-4)));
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
