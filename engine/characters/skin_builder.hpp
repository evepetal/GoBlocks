// Private to engine/characters: makes the BodySkin for one Jointed body
// part from the rig's layout. rig_presets.cpp is the only caller.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "body_skin.hpp"

namespace goblocks::characters {

// The outline of a body part's mesh across its height (the part's Y axis):
// a bevelled rectangle, `width` along X and `depth` along Z, centred at
// (`x`, `z`) in the part's space. A part's mesh tapers from its top outline
// to its bottom one.
struct Outline {
    float width = 1, depth = 1;
    float x = 0, z = 0;
};

struct SkinPart {
    std::string name;
    CFrame rest;     // rest pose in rig space
    Vector3 size;    // the part's Size; the mesh's height is size.y
    Outline top, bottom;
};

// A joint the skin bends at. `axis` points from the pivot into part1 and
// must be +Y or -Y in rig space (every Jointed joint is), so "across the
// joint" is simply the X/Z plane.
struct SkinJoint {
    std::string part0, part1;
    Vector3 pivot;  // rig space
    Vector3 axis;
};

// How far from a joint a vertex still feels the other part, in studs.
// Exactly on the joint the two parts pull equally (0.5 each); at this
// distance the vertex follows its own part alone.
inline constexpr float kBlendDistance = 0.35f;

// The skin of `owner`. `parts` must hold every part named by `joints`.
std::shared_ptr<const BodySkin> build_body_skin(const SkinPart& owner,
                                                const std::vector<SkinPart>& parts,
                                                const std::vector<SkinJoint>& joints);

}  // namespace goblocks::characters
