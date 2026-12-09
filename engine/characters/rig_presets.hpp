// The two built-in character rigs, Blocky and Jointed. Start here.
//
// Both are original GoBlocks bodies. What they share with Roblox rigs is
// only what scripts depend on: part names, joint names and classes, the
// joint hierarchy, attachment names and Humanoid.RigType (Blocky reports
// R6, Jointed reports R15). The editor shows only "Blocky" and "Jointed".
#pragma once

#include <memory>

#include "../core/instance.hpp"

namespace goblocks::characters {

enum class RigPreset {
    Blocky,   // 6 rigid blocks + HumanoidRootPart, 6 Motor6D joints
    Jointed,  // 15 body parts + HumanoidRootPart, 15 Motor6D joints, bends
              // smoothly at the joints (mesh deformation, see body_skin.hpp)
};

// "Blocky" or "Jointed": the only names the editor shows for the presets.
const char* preset_name(RigPreset preset);

// A new, detached Model named "Rig" holding the preset's parts, joints,
// attachments and a Humanoid. PrimaryPart is HumanoidRootPart. The rig
// stands in its rest pose with its feet on y = 0, centred on the origin and
// facing -Z (the front of a part). Parts are unanchored; nothing moves them
// outside Play.
std::shared_ptr<Instance> build_rig(RigPreset preset);

// Total height of the rest pose in studs, feet to top of head.
float rig_height(RigPreset preset);

}  // namespace goblocks::characters
