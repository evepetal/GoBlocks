// The Workspace's parts, kept between frames and culled to the camera.
//
// collect_parts (scene.hpp) reads every part every frame. RenderScene
// instead watches the tree through the instance signals (ChildAdded,
// ChildRemoved, Changed) and re-reads a part only when something about it
// changes, so a still place costs almost nothing to keep up to date.
//
// Parts are also filed in a spatial grid (SpatialGrid below), so culling
// tests whole cells against the camera and only looks at single parts in
// cells that cross the edge of the view. The grid is for drawing only: it
// does not look at CanQuery or CanTouch, which belong to physics and
// raycasts, so the two stay independent.
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "engine/core/signal.hpp"
#include "frustum.hpp"
#include "scene.hpp"

namespace goblocks::render {

// A uniform grid of cubic cells in a hash map keyed by cell coordinates, so
// it has no edges and costs nothing where the place is empty. A grid
// rather than a tree (BVH) because parts move one at a time (dragging,
// physics), and moving an item in a grid is a remove and an insert with no
// rebalancing. Items are small integers chosen by the caller.
class SpatialGrid {
public:
    static constexpr float kCellSize = 64;  // studs
    // An item spanning more cells than this along any axis (a baseplate)
    // goes in a separate list that is tested on its own, so it does not
    // fill hundreds of cells.
    static constexpr int kMaxCellsPerAxis = 8;

    void insert(uint32_t item, Vec3 lo, Vec3 hi);
    void remove(uint32_t item);
    void clear();

    // Calls visit(item, overlap) for every item whose cell or own box is
    // not outside the frustum. An item in several cells is reported once
    // per call. overlap is Inside when its whole cell is in view (the item
    // needs no test of its own) and Crosses otherwise; box(item, &lo, &hi)
    // gives an item's box for the Crosses case.
    template <class Visit, class Box>
    void query(const Frustum& f, Visit&& visit, Box&& box) const;

    size_t cell_count() const { return cells_.size(); }

private:
    struct CellRange {
        int x0, y0, z0, x1, y1, z1;
        bool large;
    };
    static int64_t key(int x, int y, int z);
    static int cell_of(float v);

    std::unordered_map<int64_t, std::vector<uint32_t>> cells_;
    std::vector<uint32_t> large_;
    std::unordered_map<uint32_t, CellRange> ranges_;
    mutable std::vector<uint32_t> seen_;  // query stamp per item, to report each once
    mutable uint32_t stamp_ = 0;
};

class RenderScene {
public:
    RenderScene() = default;
    RenderScene(const RenderScene&) = delete;
    RenderScene& operator=(const RenderScene&) = delete;
    ~RenderScene() { detach(); }

    // Starts watching a Workspace, or stops with nullptr. Calling it again
    // with the same Workspace does nothing, so it can be called every frame.
    void attach(Instance* workspace);
    void detach();

    // Where the camera is, for choosing each union's level of detail
    // (RenderFidelity) in update(). Without one, or after nullopt, every
    // union is drawn at full detail.
    void set_detail_origin(std::optional<Vec3> position) { detail_origin_ = position; }

    // Re-reads the parts that changed since the last call, and moves unions
    // to the level of detail their distance from the detail origin calls
    // for. Call once per frame, before parts() or cull().
    void update();

    // Every drawn part, for picking and the transform tools. As of the last
    // update(): after a place is closed it still points into the old place
    // until update() runs, so call attach and update before using it.
    const SceneParts& parts() const { return all_; }

    // The parts the camera can see, given its view-projection matrix.
    void cull(const Mat4& view_projection, SceneParts* out) const;

    // The ParticleEmitters in Workspace with somewhere to emit from, re-read
    // every update() (a handful of property reads each), since they follow
    // their parent part, which fires no Changed on them.
    const std::vector<EmitterDraw>& emitters() const { return emitter_draws_; }

    struct Stats {
        size_t parts = 0;   // parts drawn before culling
        size_t tested = 0;  // parts that needed a box test of their own
        size_t kept = 0;    // parts left after culling
    };
    const Stats& last_cull() const { return stats_; }

private:
    struct Entry {
        const Instance* instance = nullptr;
        std::weak_ptr<const Instance> alive;  // to never touch a freed instance
        std::vector<Connection> connections;
        PartDraw draw;
        bool drawn = false;  // a BasePart that is not fully transparent
        bool is_operation = false;
        bool skinned = false;  // draw.skin is set: its pose is re-read every update
        int32_t render_fidelity = 0;  // Enum.RenderFidelity, for operations
        Detail detail = Detail::Full;  // the level draw.mesh is at
    };

    void hook_children(const Instance& parent, std::vector<Connection>& into);
    void watch_one(const Instance& node);
    void watch_subtree(const Instance& root);
    void forget_subtree(const Instance& root);
    void mark_dirty(const Instance* node);  // re-read a tracked instance at the next update
    void watch_materials(const Instance& game);
    void refresh(uint32_t id);
    void rebuild_lists();

    std::weak_ptr<Instance> workspace_;
    std::vector<Connection> workspace_connections_;
    std::vector<Entry> entries_;  // by id; a freed id is reused
    std::vector<uint32_t> free_ids_;
    std::unordered_map<const Instance*, uint32_t> ids_;
    std::unordered_set<uint32_t> dirty_;
    // Unions and other operations, re-checked every update because their
    // geometry can change without a property change. Kept apart so a still
    // place with no unions costs nothing per frame.
    std::unordered_set<uint32_t> operations_;
    // Parts with a skin (Jointed bodies), re-posed every update because
    // their bones are other parts, whose moves fire no Changed on this one.
    std::unordered_set<uint32_t> skinned_;
    // ParticleEmitters, by id.
    std::unordered_set<uint32_t> emitters_;
    std::vector<EmitterDraw> emitter_draws_;
    bool lists_dirty_ = true;
    // MaterialService and its MaterialVariants (design note 0035), outside
    // the Workspace: a change to any of them re-reads every part, since
    // such edits are rare and any part may use the variant.
    std::vector<Connection> material_connections_;
    bool materials_dirty_ = false;
    std::optional<Vec3> detail_origin_;
    MeshCache meshes_;
    SpatialGrid grid_;
    SceneParts all_;
    mutable Stats stats_;
};

// ---- SpatialGrid::query, here because it is a template ----

template <class Visit, class Box>
void SpatialGrid::query(const Frustum& f, Visit&& visit, Box&& box) const {
    if (++stamp_ == 0) {  // wrapped: clear old stamps so none match by accident
        std::fill(seen_.begin(), seen_.end(), 0);
        stamp_ = 1;
    }
    auto once = [&](uint32_t item) {
        if (item >= seen_.size()) seen_.resize(item + 1, 0);
        if (seen_[item] == stamp_) return false;
        seen_[item] = stamp_;
        return true;
    };
    for (const auto& [k, items] : cells_) {
        // Decode the cell's coordinates from its key to get its box.
        const int x = int((k >> 42) & 0x1FFFFF) - (1 << 20);
        const int y = int((k >> 21) & 0x1FFFFF) - (1 << 20);
        const int z = int(k & 0x1FFFFF) - (1 << 20);
        const Vec3 lo{x * kCellSize, y * kCellSize, z * kCellSize};
        const Overlap o = f.test_box(lo, lo + Vec3{kCellSize, kCellSize, kCellSize});
        if (o == Overlap::Outside) continue;
        for (uint32_t item : items)
            if (once(item)) visit(item, o);
    }
    for (uint32_t item : large_) {
        Vec3 lo, hi;
        box(item, &lo, &hi);
        const Overlap o = f.test_box(lo, hi);
        if (o != Overlap::Outside && once(item)) visit(item, Overlap::Inside);
    }
}

}  // namespace goblocks::render
