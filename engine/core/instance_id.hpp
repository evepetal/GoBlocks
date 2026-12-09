// Stable instance IDs: one permanent 128-bit ID per instance, used by place
// files so that references and diffs survive saving, reopening and merging.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace goblocks {

struct InstanceId {
    uint64_t hi = 0, lo = 0;

    // A fresh random ID. Random rather than counted so that two people
    // inserting parts into copies of one place never pick the same ID.
    static InstanceId generate();
    // Reads 32 hex digits (either case). Returns nothing for any other text.
    static std::optional<InstanceId> parse(std::string_view hex);
    std::string to_string() const;  // 32 lowercase hex digits

    bool is_null() const { return hi == 0 && lo == 0; }
    friend bool operator==(const InstanceId&, const InstanceId&) = default;
};

struct InstanceIdHash {
    size_t operator()(const InstanceId& id) const { return static_cast<size_t>(id.hi ^ (id.lo * 0x9E3779B97F4A7C15ull)); }
};

}  // namespace goblocks
