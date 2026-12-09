// Mesh deformation for Jointed rigs: each body part carries a mesh whose
// vertices near a joint follow both parts of that joint, so elbows, knees
// and the waist bend smoothly instead of showing gaps between blocks.
//
// This is linear blend skinning with the rig's own parts as the bones.
// Nothing here moves parts: whatever poses the rig (physics, animation,
// a script setting CFrames) moves the parts, and deform() bends each mesh to
// match.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "../core/instance.hpp"
#include "../geometry/mesh.hpp"

namespace goblocks::characters {

// One part that pulls on a vertex, and how hard. Weights of a vertex add up
// to 1; unused slots have weight 0.
struct Influence {
    uint8_t bone = 0;  // index into BodySkin::bones; 0 is the owner part
    float weight = 0;
};
inline constexpr int kMaxInfluences = 4;

// Kept on a body part in its engine-data slot (Instance::engine_data). Built
// once by build_rig and never changed after, so clones may share it.
struct BodySkin : EngineData {
    // The part's mesh in its rest pose, in the part's own space (studs,
    // centre of the part at the origin), like geometry::Mesh for any part.
    geometry::Mesh mesh;
    // One entry per vertex of `mesh`.
    std::vector<std::array<Influence, kMaxInfluences>> influences;
    // Names of the parts that move this mesh, as siblings in the rig Model.
    // bones[0] is the owner part itself.
    std::vector<std::string> bones;
    // Each bone's CFrame in the rest pose, in rig space. Same order as bones.
    std::vector<CFrame> bone_rest;
};

// The skin on a body part, or nullptr if the part has none (Blocky parts,
// HumanoidRootPart, any ordinary part).
const BodySkin* find_body_skin(const Instance& part);

// For each bone of the skin (same order as skin.bones), the move that takes
// a point of the part's rest mesh to where that bone now carries it, in the
// part's own space:
//   inverse(part now) * bone now * inverse(bone rest) * part rest
// Blending these by a vertex's weights is the whole of skinning; deform()
// does it on the CPU and the renderer does it on the GPU from this list.
// A bone that is missing from `rig` gets the identity, so its vertices stay
// with the part. In the rest pose every move is the identity (to rounding).
std::vector<CFrame> bone_moves(const BodySkin& skin, const Instance& part, const Instance& rig);

// The part's mesh bent to the rig's current pose, in the part's own space,
// ready to draw at the part's CFrame. `rig` is the Model holding the bones;
// a bone that is missing counts as rigidly attached to the part. In the rest
// pose this returns skin.mesh unchanged (to rounding).
geometry::Mesh deform(const BodySkin& skin, const Instance& part, const Instance& rig);

}  // namespace goblocks::characters
