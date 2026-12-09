// The native XML form: .gbpx places and .gbmx models. The layout is
// specified in docs/file-format.md; keep the two in step.
#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "document.hpp"

namespace goblocks::formats {

// The newest format version this build writes and reads. Raise it only
// for a change an older GoBlocks would misread; new optional data goes
// behind a feature name instead (see kKnownFeatures in native_xml.cpp).
inline constexpr int kNativeXmlVersion = 1;

// Writes the instances and everything below them. For a place, roots must
// be a single DataModel. Instances with Archivable off are skipped, with
// their descendants. Problems that do not stop the save (a reference to an
// instance outside the file) are added to *warnings.
//
// Takes non-const instances because an instance whose ID clashes with
// another one in the file (from an old copy and paste, say) is given a new
// ID, so later saves stay consistent.
std::string write_native_xml(std::span<Instance* const> roots, FileKind kind,
                             std::vector<std::string>* warnings = nullptr);

// Reads a .gbpx or .gbmx document. Throws FormatError for a file that is
// not native XML, is from a newer format version, or uses a feature this
// build does not know.
LoadResult read_native_xml(std::string_view text);

}  // namespace goblocks::formats
