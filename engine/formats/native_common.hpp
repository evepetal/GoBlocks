// What the native XML and binary forms share: feature names, the origins of
// kept values, and which instances are saved. Both forms carry the same
// data (docs/file-format.md), so these must agree between them.
#pragma once

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>

#include "../core/instance.hpp"

namespace goblocks::formats {

// Optional parts of the format. A file lists the ones it uses; a reader
// refuses a file naming one it does not know, because it could not keep
// that data safe.
inline constexpr const char* kFeatureAttributes = "attributes";  // instances may have attributes
inline constexpr const char* kFeatureRobloxRaw = "roblox-raw";   // kept values from a Roblox import
inline constexpr const char* kFeatureOperations = "operations";  // unions etc. carry their source parts
inline constexpr const char* kKnownFeatures[] = {kFeatureAttributes, kFeatureRobloxRaw, kFeatureOperations};

inline bool is_known_feature(std::string_view f) {
    return std::any_of(std::begin(kKnownFeatures), std::end(kKnownFeatures), [&](const char* k) { return f == k; });
}

// Where a kept value came from, which says how its `data` is encoded.
inline constexpr const char* kOriginNativeXml = "goblocks-xml";                  // one property element
inline constexpr const char* kOriginNativeXmlAttribute = "goblocks-xml-attribute";  // one attribute element
inline constexpr const char* kOriginNativeBinary = "goblocks-binary";            // value bytes; type is the tag
inline constexpr const char* kOriginNativeBinaryAttribute = "goblocks-binary-attribute";

inline bool is_unsupported_stand_in(const Instance& inst) {
    return inst.preserved() && !inst.preserved()->original_class.empty();
}

// The class name a file should record: the original one for a stand-in.
inline std::string saved_class_name(const Instance& inst) {
    return is_unsupported_stand_in(inst) ? inst.preserved()->original_class : std::string(inst.class_name());
}

// Archivable off means "do not save", as scripts expect.
inline bool is_saved(const Instance& inst) {
    auto v = inst.get("Archivable", Access::Engine);
    auto* b = std::get_if<bool>(&v);
    return !b || *b;
}

}  // namespace goblocks::formats
