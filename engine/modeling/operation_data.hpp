// What a solid-modelled part (UnionOperation, IntersectOperation,
// NegateOperation) is made of, and where that is kept.
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "../core/instance.hpp"
#include "../geometry/solid.hpp"

namespace goblocks::modeling {

struct OperationData : EngineData {
    // What a build function gives back: the solid in the operation's own
    // frame, and why it is only a stand-in box when the sources failed.
    struct Built {
        geometry::Solid solid;
        std::string error;
    };

    // With the solid already made (Union, Intersect and Negate in the editor).
    OperationData(geometry::Solid solid, Vector3 original_size, CFrame original_cframe,
                  std::vector<std::shared_ptr<Instance>> sources)
        : original_size(original_size), original_cframe(original_cframe), sources(std::move(sources)) {
        built_ = Built{std::move(solid), {}};
        is_built_ = true;
        std::call_once(once_, [] {});  // already built: solid() must not call build_
    }

    // With a function that makes the solid, run the first time solid() is
    // called (docs/design/0002-lazy-union-rebuild.md). Opening a file uses
    // this, so a union nobody looks at never runs its boolean.
    OperationData(std::function<Built()> build, Vector3 original_size, CFrame original_cframe,
                  std::vector<std::shared_ptr<Instance>> sources)
        : original_size(original_size), original_cframe(original_cframe), sources(std::move(sources)),
          build_(std::move(build)) {}

    // The result in the operation's own frame, at original_size. When the
    // part is later resized, it is scaled by Size / original_size. Builds it
    // on the first call; safe to call from several threads.
    const geometry::Solid& solid() const {
        std::call_once(once_, [this] {
            built_ = build_();
            build_ = nullptr;  // let go of anything the function captured
            is_built_ = true;
        });
        return built_->solid;
    }
    // Whether solid() has been built yet (for tests and the profiler).
    bool is_built() const { return is_built_; }
    // Why the solid is a stand-in box, once built; empty when it is not.
    const std::string& build_error() const {
        solid();
        return built_->error;
    }

    // Convex pieces that fill the solid, each as its corner points, in the
    // same frame and size as solid(). Physics builds a union's collision
    // shape from them (CollisionFidelity Default, or PreciseConvexDecomposition
    // when `precise`). Made on first use, once per detail level, and kept:
    // copies of a union share them. Safe to call from several threads.
    using Pieces = std::vector<std::vector<Vector3>>;
    const Pieces& collision_pieces(bool precise) const;

    Vector3 original_size;
    // Where the operation was when it was made. Separate uses it to work out
    // how far the operation has moved and been resized since.
    CFrame original_cframe;
    // Detached copies of the parts it was made from, at their positions then.
    // Separate hands back copies of these. Shared by every copy of the
    // operation, so they must never be changed.
    std::vector<std::shared_ptr<Instance>> sources;

private:
    // Mutable because building on first use does not change what the data
    // means: the solid is the same whenever it is made.
    mutable std::once_flag once_;
    mutable std::optional<Built> built_;
    mutable std::function<Built()> build_;
    mutable std::atomic<bool> is_built_ = false;
    // collision_pieces, [0] Default and [1] precise.
    mutable std::once_flag pieces_once_[2];
    mutable Pieces pieces_[2];
};

// The object model has no property type for geometry, so the data rides in
// the part's engine-data slot: it lives and dies with the part, and clone
// shares it. Null for anything that is not an operation.
std::shared_ptr<const OperationData> operation_data(const Instance& part);
void set_operation_data(Instance& part, std::shared_ptr<const OperationData> data);

}  // namespace goblocks::modeling
