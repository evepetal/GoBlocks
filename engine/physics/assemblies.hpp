// Assemblies: groups of parts held rigidly together by joints, which the
// simulation moves as one body. This file only decides who belongs
// together, which part is the root, and where each part sits relative to
// the root. It knows nothing about Jolt, so the rules can be read and
// tested on their own.
#pragma once

#include <vector>

#include "engine/core/instance.hpp"

namespace goblocks::physics {

// The instance an InstanceRef points at. Written so it compiles against both
// the raw-pointer InstanceRef and the weak one (which has get()).
template <class Ref>
Instance* ref_target(const Ref& r) {
    if constexpr (requires { r.get(); }) return r.get();
    else return r.ptr;
}

// One rigid link between two parts: part1 sits at part0's CFrame * offset.
struct RigidLink {
    Instance* part0 = nullptr;
    Instance* part1 = nullptr;
    CFrame offset;  // part1 in part0's space
    Instance* joint = nullptr;  // the joint this link stands for, if any
};

// How a part was reached while walking out from the root: which part it
// hangs from and through which link. Animation re-walks this path with
// each Motor6D's Transform applied.
struct Placement {
    size_t from = 0;              // index in Assembly::parts of the part it hangs from
    Instance* joint = nullptr;    // the link's joint (nullptr for the root)
    bool forward = true;          // true when `from` is the joint's Part0
};

struct Assembly {
    Instance* root = nullptr;
    std::vector<Instance*> parts;   // root first, then in link order
    std::vector<CFrame> offsets;    // each part in the root's space (root: identity)
    std::vector<Placement> placed_by;  // same order as parts (root: from itself)
    bool anchored = false;          // any part Anchored: the whole assembly stays put
};

// Groups `parts` into assemblies using `links`. Links whose parts are not in
// `parts` are ignored. Every part ends up in exactly one assembly. Output
// order follows the first appearance of each assembly in `parts`, so the
// result is the same every time for the same input.
//
// Offsets come from the links, not from the parts' current CFrames: a Weld
// whose C0/C1 disagree with where its parts are now snaps Part1 into place.
// If links form a loop, the first path found from the root wins.
std::vector<Assembly> build_assemblies(const std::vector<Instance*>& parts,
                                       const std::vector<RigidLink>& links);

// The part the assembly is built around, in this order of precedence:
//   1. an Anchored part
//   2. a part that is not Massless
//   3. the highest RootPriority
//   4. the largest part (biggest face area of its Size)
// Ties keep the earlier part. UNVERIFIED: Roblox also favours seats and
// parts named HumanoidRootPart or Torso in step 4; that waits for Humanoid.
Instance* choose_root(const std::vector<Instance*>& parts);

}  // namespace goblocks::physics
