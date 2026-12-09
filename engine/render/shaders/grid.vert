#version 450
// The stud grid: one quad lying on the baseplate's top face, built from
// the grid bounds without a vertex buffer.

layout(set = 1, binding = 0) uniform Grid {
    mat4 view_projection;
    vec4 bounds;  // min x, max x, min z, max z
    vec4 height;  // x = y of the plane
};

layout(location = 0) out vec3 world_pos;

void main() {
    // Two triangles: corners 0-1-2 and 2-1-3 of the quad.
    const int corner[6] = int[6](0, 1, 2, 2, 1, 3);
    int c = corner[gl_VertexIndex];
    float x = (c & 1) == 0 ? bounds.x : bounds.y;
    float z = (c & 2) == 0 ? bounds.z : bounds.w;
    world_pos = vec3(x, height.x, z);
    gl_Position = view_projection * vec4(world_pos, 1.0);
}
