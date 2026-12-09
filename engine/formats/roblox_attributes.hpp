// Reads the attribute blob Roblox files store in the AttributesSerialize
// property. Layout from the community notes (research/roblox-xml-properties.md,
// section 3): a count, then for each attribute a name, a one-byte type and
// the value, all little-endian.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../core/value.hpp"

namespace goblocks::formats {

// Returns the attributes in file order, or nothing (with the reason in
// *why) if the blob holds a type GoBlocks cannot represent yet or is cut short.
std::optional<std::vector<std::pair<std::string, Value>>> decode_roblox_attributes(std::string_view bytes,
                                                                                   std::string* why);

}  // namespace goblocks::formats
