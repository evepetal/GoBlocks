// The Model tab's solid modelling tools on instances: Union, Intersect,
// Negate and Separate. These functions never change the place: they build
// new instances and leave parenting the result and removing the old parts to
// the caller, so the editor can wrap the whole change in one undo step.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../core/instance.hpp"
#include "../geometry/mesh.hpp"
#include "operation_data.hpp"

namespace goblocks::modeling {

struct OperationResult {
    std::shared_ptr<Instance> result;  // unparented; null on failure
    std::string error;                 // why it failed, for the Output panel
    // The result's parent should be the main part's parent (the first part
    // in the list that is not negated).
    Instance* main_part = nullptr;
};

struct SeparateResult {
    std::vector<std::shared_ptr<Instance>> parts;  // unparented
    std::string error;
};

// Joins the parts into one UnionOperation. Negated parts (NegateOperation)
// are cut out of it. The first part that is not negated is the main part:
// the result takes its orientation, colour, material and behaviour.
OperationResult union_parts(const std::vector<Instance*>& parts,
                            int triangle_limit = geometry::kTriangleLimit);

// Keeps only the space every non-negated part shares, as an
// IntersectOperation; negated parts are cut out of that.
OperationResult intersect_parts(const std::vector<Instance*>& parts,
                                int triangle_limit = geometry::kTriangleLimit);

// Turns a part or operation into a NegateOperation; negating a
// NegateOperation gives back what was negated.
OperationResult negate(Instance& part);

// Splits a union or intersection back into the parts it was made from,
// following any move or resize since.
SeparateResult separate(const Instance& operation);

// Gives an operation read from a file (files store the sources, not the
// solid) the data to rebuild its geometry. `operation` gives the class
// (Union, Intersect or Negate) and colour. Returns at once: the boolean runs
// the first time the data's solid() is asked for
// (docs/design/0002-lazy-union-rebuild.md).
// Sources a damaged file can hold (wrong count, not parts, invalid sizes)
// are caught here: the result is a plain box of the original size and
// `error` says why, so the operation and its sources are still kept and
// saved back. A boolean that fails later on usable parts (they no longer
// combine, or exceed the triangle limit) gives the same box then, with the
// reason in the data's build_error().
struct RebuildResult {
    std::shared_ptr<const OperationData> data;
    std::string error;
};
RebuildResult rebuild_operation_data(const Instance& operation, std::vector<std::shared_ptr<Instance>> sources,
                                     Vector3 original_size, const CFrame& original_cframe,
                                     int triangle_limit = geometry::kTriangleLimit);

// The mesh to draw any part that solid modelling understands, in the part's
// own frame. nullopt for anything else. A tolerance above 0 (studs) gives an
// operation a simpler mesh for drawing it far away (RenderFidelity); it is
// ignored for the plain part shapes, which are already small.
std::optional<geometry::Mesh> mesh_for(const Instance& part, double tolerance = 0);

}  // namespace goblocks::modeling
