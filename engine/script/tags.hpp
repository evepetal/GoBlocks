// Userdata tags: one per engine type a script can hold. Luau stores the tag
// in each userdata, so a type check is one integer compare and each tag has
// its own metatable (lua_setuserdatametatable) and destructor.
#pragma once

namespace goblocks::script {

enum Tag : int {
    kTagNone = 0,  // plain newproxy() userdata
    kTagInstance,
    kTagEnum,       // Enum.Material (the enum itself)
    kTagEnumItem,   // Enum.Material.Plastic
    kTagEnums,      // the Enum global
    kTagColor3,
    kTagVector2,
    kTagUDim,
    kTagUDim2,
    kTagRect,
    kTagCFrame,
    kTagBrickColor,
    kTagFaces,
    kTagAxes,
    kTagPhysicalProperties,
    kTagNumberRange,
    kTagNumberSequenceKeypoint,
    kTagNumberSequence,
    kTagColorSequenceKeypoint,
    kTagColorSequence,
    kTagRandom,
    kTagRay,
    kTagRegion3,
    kTagVector3int16,
    kTagVector2int16,
    kTagSignal,      // RBXScriptSignal: an event of one instance
    kTagConnection,  // RBXScriptConnection: one connected handler
    kTagCount
};

}  // namespace goblocks::script
