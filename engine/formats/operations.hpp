// Saving solid-modelling operations (unions, intersections, negated parts).
//
// The object model has no property for an operation's geometry; it lives in
// modeling::OperationData beside the part. Files store what the geometry was
// made from instead: the source parts, plus the operation's size and place
// when it was made. Opening rebuilds the geometry from them, so Separate
// still works after a reload. Both native forms nest the sources as a
// model of their own (docs/file-format.md, "Solid modelling operations").
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../core/instance.hpp"

namespace goblocks::formats {

// What a file stores for one operation.
struct SavedOperation {
    Vector3 original_size;
    CFrame original_cframe;
    std::vector<Instance*> sources;
};

// Nothing for an instance that is not an operation with geometry.
std::optional<SavedOperation> saved_operation(const Instance& inst);

// Gives an operation read from a file its geometry back. Problems (sources
// that no longer combine, data on something that is not an operation) are
// added to `warnings`; nothing is thrown.
void restore_operation(Instance& inst, std::vector<std::shared_ptr<Instance>> sources, Vector3 original_size,
                       const CFrame& original_cframe, std::vector<std::string>& warnings);

// Operations can be made of operations, and each level of sources is read
// as a nested model. A reader enters one of these per level: it refuses
// files nested deeper than kMaxOperationNesting, and counts instances over
// every level against kMaxFileInstances, so nesting cannot multiply them.
inline constexpr int kMaxOperationNesting = 64;
class NestedRead {
public:
    NestedRead();
    ~NestedRead();
    NestedRead(const NestedRead&) = delete;
    NestedRead& operator=(const NestedRead&) = delete;
    // Adds to the running instance count of the whole file being opened.
    static void count_instances(size_t n);
};

}  // namespace goblocks::formats
