// See render_scene.hpp.
#include "render_scene.hpp"

#include <cmath>
#include <variant>

#include "engine/core/instance.hpp"

namespace goblocks::render {

namespace {

// The box a part is filed and culled by: its drawn box, grown for skinned
// parts whose bent mesh can reach a little outside it (kSkinBoundsPad).
void cull_box(const PartDraw& d, Vec3* lo, Vec3* hi) {
    part_box(d, lo, hi);
    if (!d.skin) return;
    const Vec3 pad{kSkinBoundsPad, kSkinBoundsPad, kSkinBoundsPad};
    *lo = *lo - pad;
    *hi = *hi + pad;
}

}  // namespace

// ---- SpatialGrid ----

// Cell coordinates are packed into one 64-bit key, 21 bits each, offset so
// they are never negative. That covers +-2^20 cells of 64 studs, about 67
// million studs each way, far past where float positions stop being useful.
int64_t SpatialGrid::key(int x, int y, int z) {
    constexpr int kOffset = 1 << 20;
    return (int64_t(x + kOffset) << 42) | (int64_t(y + kOffset) << 21) | int64_t(z + kOffset);
}

int SpatialGrid::cell_of(float v) {
    constexpr float kLimit = float((1 << 20) - 1);
    const float c = std::floor(v / kCellSize);
    // NaN and huge positions land in the outermost cell instead of
    // overflowing the key.
    if (!(c > -kLimit)) return -int(kLimit);
    if (c > kLimit) return int(kLimit);
    return int(c);
}

void SpatialGrid::insert(uint32_t item, Vec3 lo, Vec3 hi) {
    remove(item);
    CellRange r{cell_of(lo.x), cell_of(lo.y), cell_of(lo.z), cell_of(hi.x), cell_of(hi.y), cell_of(hi.z), false};
    r.large = r.x1 - r.x0 >= kMaxCellsPerAxis || r.y1 - r.y0 >= kMaxCellsPerAxis ||
              r.z1 - r.z0 >= kMaxCellsPerAxis;
    ranges_[item] = r;
    if (r.large) {
        large_.push_back(item);
        return;
    }
    for (int x = r.x0; x <= r.x1; ++x)
        for (int y = r.y0; y <= r.y1; ++y)
            for (int z = r.z0; z <= r.z1; ++z) cells_[key(x, y, z)].push_back(item);
}

void SpatialGrid::remove(uint32_t item) {
    auto it = ranges_.find(item);
    if (it == ranges_.end()) return;
    const CellRange r = it->second;
    ranges_.erase(it);
    // Order inside a cell does not matter, so removal swaps with the last.
    auto drop = [item](std::vector<uint32_t>& v) {
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i] == item) {
                v[i] = v.back();
                v.pop_back();
                return;
            }
    };
    if (r.large) {
        drop(large_);
        return;
    }
    for (int x = r.x0; x <= r.x1; ++x)
        for (int y = r.y0; y <= r.y1; ++y)
            for (int z = r.z0; z <= r.z1; ++z) {
                auto cell = cells_.find(key(x, y, z));
                if (cell == cells_.end()) continue;
                drop(cell->second);
                if (cell->second.empty()) cells_.erase(cell);
            }
}

void SpatialGrid::clear() {
    cells_.clear();
    large_.clear();
    ranges_.clear();
}

// ---- RenderScene ----

namespace {

bool has_variant_below(const Instance& root) {
    for (const auto& c : root.children())
        if (c->is_a("MaterialVariant") || has_variant_below(*c)) return true;
    return false;
}

}  // namespace

void RenderScene::attach(Instance* workspace) {
    if (workspace && workspace_.lock().get() == workspace) return;
    detach();
    if (!workspace) return;
    workspace_ = workspace->shared_from_this();
    hook_children(*workspace, workspace_connections_);
    watch_subtree(*workspace);
    if (Instance* game = workspace->parent()) {
        // Variants come and go anywhere in the place (a Folder of them
        // dropped into MaterialService, the service made by a script).
        auto touches = [this, game](Instance* i) {
            if (i && (i->is_a("MaterialService") || i->is_a("MaterialVariant") || has_variant_below(*i))) {
                watch_materials(*game);
                materials_dirty_ = true;
            }
        };
        workspace_connections_.push_back(game->descendant_added().connect(touches));
        workspace_connections_.push_back(game->descendant_removing().connect(touches));
        watch_materials(*game);
    }
}

// Follows Changed on MaterialService and every MaterialVariant under it,
// dropping the old connections first.
void RenderScene::watch_materials(const Instance& game) {
    for (Connection& c : material_connections_) c.disconnect();
    material_connections_.clear();
    std::vector<const Instance*> stack;
    for (const auto& c : game.children())
        if (c->is_a("MaterialService")) stack.push_back(c.get());
    while (!stack.empty()) {
        Instance& node = const_cast<Instance&>(*stack.back());  // connecting does not change it
        stack.pop_back();
        if (node.is_a("MaterialService") || node.is_a("MaterialVariant"))
            material_connections_.push_back(node.changed().connect([this](const std::string&) { materials_dirty_ = true; }));
        for (const auto& c : node.children()) stack.push_back(c.get());
    }
}

void RenderScene::detach() {
    for (Connection& c : workspace_connections_) c.disconnect();
    workspace_connections_.clear();
    for (Connection& c : material_connections_) c.disconnect();
    material_connections_.clear();
    materials_dirty_ = false;
    for (Entry& e : entries_)
        for (Connection& c : e.connections) c.disconnect();
    entries_.clear();
    free_ids_.clear();
    ids_.clear();
    dirty_.clear();
    grid_.clear();
    workspace_.reset();
    operations_.clear();
    skinned_.clear();
    emitters_.clear();
    emitter_draws_.clear();
    meshes_ = MeshCache{};
    all_ = {};
    lists_dirty_ = false;
}

// Keeps the tracked set in step with the tree under parent.
void RenderScene::hook_children(const Instance& parent, std::vector<Connection>& into) {
    Instance& p = const_cast<Instance&>(parent);  // connecting a handler does not change the instance
    into.push_back(p.child_added().connect([this](Instance* child) {
        if (!child || ids_.count(child)) return;
        watch_one(*child);
        watch_subtree(*child);
    }));
    into.push_back(p.child_removed().connect([this, &parent](Instance* child) {
        if (!child) return;
        forget_subtree(*child);
        // The part loses its SpecialMesh or SurfaceAppearance.
        if (child->is_a("DataModelMesh") || child->is_a("SurfaceAppearance")) mark_dirty(&parent);
    }));
}

// Starts tracking one instance: its Changed marks it for re-reading, and
// its children are followed as they come and go.
void RenderScene::watch_one(const Instance& node) {
    uint32_t id;
    if (!free_ids_.empty()) {
        id = free_ids_.back();
        free_ids_.pop_back();
    } else {
        id = uint32_t(entries_.size());
        entries_.emplace_back();
    }
    ids_[&node] = id;
    Entry& e = entries_[id];
    e.instance = &node;
    e.alive = node.shared_from_this();
    e.is_operation = node.is_a("PartOperation");
    if (e.is_operation) operations_.insert(id);
    if (node.is_a("ParticleEmitter")) emitters_.insert(id);
    Instance& n = const_cast<Instance&>(node);
    // A SpecialMesh or SurfaceAppearance changes how its parent part is
    // drawn, so a change to one (or its arrival) re-reads the part too.
    const bool is_mesh = node.is_a("DataModelMesh") || node.is_a("SurfaceAppearance");
    e.connections.push_back(n.changed().connect([this, id, is_mesh, &node](const std::string&) {
        dirty_.insert(id);
        if (is_mesh) mark_dirty(node.parent());
    }));
    hook_children(node, e.connections);
    dirty_.insert(id);
    if (is_mesh) mark_dirty(node.parent());
}

void RenderScene::mark_dirty(const Instance* node) {
    auto it = node ? ids_.find(node) : ids_.end();
    if (it != ids_.end()) dirty_.insert(it->second);
}

// Tracks every descendant of root that is not tracked yet. Root itself is
// the Workspace or already tracked.
void RenderScene::watch_subtree(const Instance& root) {
    std::vector<const Instance*> stack;
    for (const auto& c : root.children()) stack.push_back(c.get());
    while (!stack.empty()) {
        const Instance& node = *stack.back();
        stack.pop_back();
        if (!ids_.count(&node)) watch_one(node);
        for (const auto& c : node.children()) stack.push_back(c.get());
    }
}

void RenderScene::forget_subtree(const Instance& root) {
    std::vector<const Instance*> stack{&root};
    while (!stack.empty()) {
        const Instance& node = *stack.back();
        stack.pop_back();
        for (const auto& c : node.children()) stack.push_back(c.get());
        auto it = ids_.find(&node);
        if (it == ids_.end()) continue;
        const uint32_t id = it->second;
        Entry& e = entries_[id];
        for (Connection& c : e.connections) c.disconnect();
        if (e.drawn) lists_dirty_ = true;
        if (e.is_operation || e.draw.mesh) meshes_.forget(&node);
        operations_.erase(id);
        skinned_.erase(id);
        emitters_.erase(id);
        e = Entry{};
        grid_.remove(id);
        dirty_.erase(id);
        ids_.erase(it);
        free_ids_.push_back(id);
    }
}

void RenderScene::update() {
    // The Workspace itself was freed (a place was closed): let go of it all.
    if (workspace_.expired() && !ids_.empty()) detach();
    if (materials_dirty_) {
        for (const auto& [node, id] : ids_) dirty_.insert(id);
        materials_dirty_ = false;
    }
    for (uint32_t id : dirty_) refresh(id);
    dirty_.clear();
    // Unions are re-checked every frame: their geometry can be replaced
    // without a property change, and their level of detail follows the
    // camera. The mesh cache makes this a cheap compare; a level's mesh is
    // only built the first time it is needed.
    for (uint32_t id : operations_) {
        Entry& e = entries_[id];
        if (!e.instance || e.alive.expired()) continue;
        if (!detail_origin_) {
            e.detail = Detail::Full;
        } else if (e.drawn) {
            Vec3 lo, hi;
            part_box(e.draw, &lo, &hi);
            e.detail = detail_for(e.render_fidelity, distance_to_box(*detail_origin_, lo, hi), e.detail);
        }
        auto mesh = meshes_.get(*e.instance, e.detail);
        if (mesh != e.draw.mesh) refresh(id);
    }
    // Skinned parts follow their bones, which are other parts. Only the
    // bone moves change, not the part's box, so the grid stays as it is.
    for (uint32_t id : skinned_) {
        Entry& e = entries_[id];
        if (!e.instance || e.alive.expired() || !e.drawn) continue;
        if (read_skin_pose(*e.instance, &e.draw)) lists_dirty_ = true;
    }
    if (lists_dirty_) rebuild_lists();
    emitter_draws_.clear();
    for (uint32_t id : emitters_) {
        const Entry& e = entries_[id];
        EmitterDraw d;
        if (e.instance && !e.alive.expired() && read_emitter(*e.instance, &d)) emitter_draws_.push_back(std::move(d));
    }
}

void RenderScene::refresh(uint32_t id) {
    Entry& e = entries_[id];
    if (!e.instance || e.alive.expired()) return;
    const bool was_drawn = e.drawn;
    if (e.is_operation) {
        try {
            Value v = e.instance->get("RenderFidelity", Access::Engine);
            if (auto* f = std::get_if<EnumValue>(&v)) e.render_fidelity = f->value;
        } catch (const PropertyError&) {
            // Every PartOperation has RenderFidelity in the class database;
            // this only guards against a database without it, which keeps
            // the default (Automatic).
        }
    }
    e.drawn = read_part(*e.instance, &meshes_, &e.draw, e.detail);
    e.skinned = e.draw.skin != nullptr;
    if (e.skinned)
        skinned_.insert(id);
    else
        skinned_.erase(id);
    if (e.drawn) {
        Vec3 lo, hi;
        cull_box(e.draw, &lo, &hi);
        grid_.insert(id, lo, hi);
    } else {
        grid_.remove(id);
    }
    lists_dirty_ = lists_dirty_ || e.drawn || was_drawn;
}

void RenderScene::rebuild_lists() {
    all_.opaque.clear();
    all_.transparent.clear();
    for (const Entry& e : entries_)
        if (e.drawn) (e.draw.transparency > 0 ? all_.transparent : all_.opaque).push_back(e.draw);
    lists_dirty_ = false;
}

void RenderScene::cull(const Mat4& view_projection, SceneParts* out) const {
    out->opaque.clear();
    out->transparent.clear();
    stats_ = {};
    stats_.parts = all_.opaque.size() + all_.transparent.size();
    const Frustum f = Frustum::from(view_projection);
    auto box = [this](uint32_t id, Vec3* lo, Vec3* hi) { cull_box(entries_[id].draw, lo, hi); };
    grid_.query(
        f,
        [&](uint32_t id, Overlap o) {
            const Entry& e = entries_[id];
            if (!e.drawn) return;
            if (o == Overlap::Crosses) {
                ++stats_.tested;
                Vec3 lo, hi;
                cull_box(e.draw, &lo, &hi);
                if (f.test_box(lo, hi) == Overlap::Outside) return;
            }
            (e.draw.transparency > 0 ? out->transparent : out->opaque).push_back(e.draw);
        },
        box);
    stats_.kept = out->opaque.size() + out->transparent.size();
}

}  // namespace goblocks::render
