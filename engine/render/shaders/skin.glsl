// Linear blend skinning, shared by skinned.vert and skinned_shadow.vert.
//
// A skinned mesh (a Jointed body part, see engine/characters) is stored in
// its rest pose. Each vertex names up to four bones and how hard each one
// pulls (the weights add up to 1). Every frame the CPU works out, per bone,
// the move from the rest pose to now in the part's own frame
// (characters::bone_moves) and uploads it to the Bones buffer below. Here
// each vertex is moved by every bone that pulls it, and the results are
// blended by the weights. In the rest pose every move is the identity, so
// the mesh is drawn as built.

// Three vec4 rows per bone: a 3x4 matrix, rotation in xyz and translation
// in w (BoneMove in scene.hpp). A part's bones start at the index carried
// in its instance record (PartInstance.extra.w in renderer.cpp).
// SDL_gpu puts a vertex shader's storage buffers in set 0.
layout(std430, set = 0, binding = 0) readonly buffer Bones {
    vec4 bone_rows[];
};

// The vertex at `p` with normal `n`, moved by its bones. `first_bone` is
// the part's first row of three in bone_rows, divided by three.
void skin_vertex(vec3 p, vec3 n, uvec4 bones, vec4 weights, uint first_bone,
                 out vec3 skinned_p, out vec3 skinned_n) {
    skinned_p = vec3(0.0);
    skinned_n = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        float w = weights[i];
        if (w == 0.0) continue;
        uint row = (first_bone + bones[i]) * 3u;
        vec4 r0 = bone_rows[row];
        vec4 r1 = bone_rows[row + 1u];
        vec4 r2 = bone_rows[row + 2u];
        skinned_p += w * vec3(dot(r0.xyz, p) + r0.w, dot(r1.xyz, p) + r1.w, dot(r2.xyz, p) + r2.w);
        // Bones only turn and move (no scaling), so the rotation turns
        // normals as it turns positions.
        skinned_n += w * vec3(dot(r0.xyz, n), dot(r1.xyz, n), dot(r2.xyz, n));
    }
    // Blending normals of different bones shortens them; part.frag expects
    // unit length.
    skinned_n = normalize(skinned_n);
}
