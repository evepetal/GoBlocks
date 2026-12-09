// Import of Roblox XML files (.rbxlx places, .rbxmx models). Import only:
// GoBlocks never writes Roblox formats.
//
// Follows the community format notes (research/place-file-format.md and
// research/roblox-xml-properties.md in the project files). Properties that
// GoBlocks cannot use yet are kept as raw values tagged "roblox-xml", so a
// native save carries them, and a later GoBlocks that supports them
// converts them on open through apply_roblox_property below.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>

#include "document.hpp"
#include "xml.hpp"

namespace goblocks::formats {

inline constexpr const char* kRobloxXmlOrigin = "roblox-xml";

// Reads a whole .rbxlx or .rbxmx document. Throws FormatError if the text
// is not a Roblox XML file at all; anything less is kept and reported.
LoadResult import_roblox_xml(std::string_view text, FileKind kind);

// The same, for a document already in memory. The binary importer
// (roblox_binary.hpp) builds one, so both Roblox forms share every rule.
LoadResult import_roblox_document(const XmlNode& root, FileKind kind);

// Turns a referent written in a Roblox file into the instance it names,
// or nullptr if there is none. Returns nothing when the referent is unknown.
using RefResolver = std::function<std::optional<Instance*>(std::string_view referent)>;

// Applies one Roblox property element (<Vector3 name="size">…) to an
// instance: maps the file's property name to the API name, converts the
// value and sets it. Returns false, changing nothing, when GoBlocks has no
// matching saved property or the value does not convert; the caller then
// keeps the element as a raw value.
bool apply_roblox_property(Instance& instance, const XmlNode& element, const RefResolver& refs);

// The stable ID a Roblox referent implies: Studio writes "RBX" followed by
// 32 hex digits, which is a perfectly good permanent ID, so it is kept.
std::optional<InstanceId> id_from_referent(std::string_view referent);

}  // namespace goblocks::formats
