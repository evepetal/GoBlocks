// Data GoBlocks read from a file but does not understand yet. It rides along
// on the instance so that saving the place writes it back unchanged, and a
// later GoBlocks that supports it can pick it up. Nothing reads it except
// the file formats in engine/formats.
#pragma once

#include <string>
#include <vector>

namespace goblocks {

// One property value kept exactly as it was stored.
struct RawProperty {
    std::string name;    // property name as written in the file
    std::string type;    // the file's type name for it, e.g. "NumberSequence"
    std::string origin;  // which format `data` is in: "goblocks-xml", "roblox-xml"
    std::string data;    // the original encoded value (for XML origins, the property element)
};

struct PreservedData {
    // Set on an UnsupportedInstance: the class named in the file, which is
    // written back on save so the instance becomes that class again once
    // GoBlocks supports it.
    std::string original_class;
    std::vector<RawProperty> properties;

    bool empty() const { return original_class.empty() && properties.empty(); }
};

}  // namespace goblocks
