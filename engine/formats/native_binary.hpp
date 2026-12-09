// The native binary form: .gbp places and .gbm models. Same data as the
// XML form (native_xml.hpp), in compressed chunks that each carry a
// checksum. Specified in docs/file-format.md; keep the two in step.
#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "compression.hpp"
#include "document.hpp"

namespace goblocks::formats {

// Raise only for a change an older reader would misread; optional data
// goes behind a feature name or an optional chunk instead.
inline constexpr int kNativeBinaryVersion = 1;

// Same rules as write_native_xml: a place is one DataModel, Archivable-off
// instances are skipped, and clashing IDs are replaced.
std::string write_native_binary(std::span<Instance* const> roots, FileKind kind,
                                std::vector<std::string>* warnings = nullptr, Codec codec = Codec::Zstd);

// Throws FormatError for a file that is not native binary, is from a newer
// version, uses an unknown feature or required chunk, or fails a checksum.
LoadResult read_native_binary(std::string_view bytes);

// True when the bytes start like a native binary file.
bool looks_like_native_binary(std::string_view bytes);

}  // namespace goblocks::formats
