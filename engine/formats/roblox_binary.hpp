// Import of Roblox binary files (.rbxl places, .rbxm models). Import only:
// GoBlocks never writes Roblox formats.
//
// The binary form stores each property as a column of values per class.
// The importer turns those columns into the same in-memory document the
// Roblox XML importer reads (roblox_xml.hpp), so both Roblox forms follow
// one set of rules for names, conversions, kept values and the report.
// Layout notes: research/place-file-format.md in the project files.
#pragma once

#include <string_view>

#include "document.hpp"

namespace goblocks::formats {

// Throws FormatError for a file that is not a Roblox binary file or is too
// damaged to read; anything less is kept or reported.
LoadResult import_roblox_binary(std::string_view bytes, FileKind kind);

// True when the bytes start like a Roblox binary file.
bool looks_like_roblox_binary(std::string_view bytes);

}  // namespace goblocks::formats
