// What a solid-modelled part (UnionOperation, IntersectOperation,
// NegateOperation) is made of, and where that is kept.
#pragma once

#include <memory>
#include <vector>

#include "../core/instance.hpp"
#include "../geometry/solid.hpp"

namespace goblocks::modeling {

struct OperationData : EngineData {
    // A constructor because the EngineData base stops this being an aggregate.
    OperationData(geometry::Solid solid, Vector3 original_size, CFrame original_cframe,
                  std::vector<std::shared_ptr<Instance>> sources)
        : solid(std::move(solid)), original_size(original_size),
          original_cframe(original_cframe), sources(std::move(sources)) {}

    // The result in the operation's own frame, at original_size. When the
    // part is later resized, it is scaled by Size / original_size.
    geometry::Solid solid;
    Vector3 original_size;
    // Where the operation was when it was made. Separate uses it to work out
    // how far the operation has moved and been resized since.
    CFrame original_cframe;
    // Detached copies of the parts it was made from, at their positions then.
    // Separate hands back copies of these.
    std::vector<std::shared_ptr<Instance>> sources;
};

// The object model has no property type for geometry, so the data rides in
// the part's engine-data slot: it lives and dies with the part, and clone
// shares it. Null for anything that is not an operation.
std::shared_ptr<const OperationData> operation_data(const Instance& part);
void set_operation_data(Instance& part, std::shared_ptr<const OperationData> data);

}  // namespace goblocks::modeling
