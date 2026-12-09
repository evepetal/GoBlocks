// Opening and saving files by name: the one entry point the editor and the
// command line need. Picks the format from the file extension.
//
//   .gbpx .gbmx    native XML place / model           open and save
//   .gbp  .gbm     native binary place / model        coming in M4
//   .rbxlx .rbxmx  Roblox XML place / model           open (import) only
//   .rbxl .rbxm    Roblox binary place / model        import coming in M4
//
// Roblox formats are never written: GoBlocks saves only its own formats.
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "document.hpp"

namespace goblocks::formats {

enum class Encoding { NativeXml, NativeBinary, RobloxXml, RobloxBinary };
struct FileType {
    Encoding encoding;
    FileKind kind;
};

// Nothing for an extension GoBlocks does not know.
std::optional<FileType> file_type(const std::filesystem::path& path);

// Reads any file GoBlocks can open. Throws FormatError with a message fit
// for the user (unknown extension, unreadable file, damaged contents).
LoadResult open_file(const std::filesystem::path& path);

// Saves to a native format chosen by the extension. Writes to a temporary
// file beside the target and renames it over, so a crash mid-save never
// leaves a half-written place. Throws FormatError for Roblox extensions
// and for formats not built yet.
void save_file(const std::filesystem::path& path, std::span<Instance* const> roots,
               std::vector<std::string>* warnings = nullptr);

}  // namespace goblocks::formats
