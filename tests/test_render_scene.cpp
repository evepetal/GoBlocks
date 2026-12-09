// Checks the render scene kept between frames: that it follows the tree as
// parts are added, changed, moved and removed, and that culling through the
// spatial grid keeps exactly the parts a one-by-one frustum test keeps.
#include <algorithm>
#include <random>
#include <set>

#include "check.hpp"
#include "engine/core/instance.hpp"
#include "engine/modeling/solid_modeling.hpp"
#include "engine/render/render_scene.hpp"
#include "engine/render/shadows.hpp"

using namespace goblocks;
using namespace goblocks::render;

namespace {
Instance* add(const char* cls, Instance* parent, Vec3 pos = {}, Vec3 size = {4, 4, 4}) {
    auto i = Instance::create(cls, Access::Engine);
    if (i->is_a("BasePart")) {
        CFrame cf;
        cf.pos = {pos.x, pos.y, pos.z};
        i->set("CFrame", cf);
        i->set("Size", goblocks::Vector3{size.x, size.y, size.z});
    }
    i->set_parent(parent);
    return i.get();
}

size_t count(const SceneParts& s) { return s.opaque.size() + s.transparent.size(); }

std::set<const Instance*> sources(const SceneParts& s) {
    std::set<const Instance*> out;
    for (const auto& d : s.opaque) out.insert(d.source);
    for (const auto& d : s.transparent) out.insert(d.source);
    return out;
}

// A camera at the origin looking down -Z, 90 degrees wide, square picture.
Mat4 camera_vp(Vec3 pos = {}) {
    return perspective(kPi / 2, 1, 0.5f, 1000) *
           view_from_axes(pos, {1, 0, 0}, {0, 1, 0}, {0, 0, 1});
}

void test_frustum() {
    const Frustum f = Frustum::from(camera_vp());
    CHECK(f.test_box({-1, -1, -11}, {1, 1, -9}) == Overlap::Inside);   // straight ahead
    CHECK(f.test_box({-1, -1, 9}, {1, 1, 11}) == Overlap::Outside);    // behind
    CHECK(f.test_box({-0.1f, -0.1f, -1}, {0.1f, 0.1f, 0}) == Overlap::Crosses);  // across the near plane (z = -0.5)
    CHECK(f.test_box({50, -1, -11}, {52, 1, -9}) == Overlap::Outside);  // far to the right
    CHECK(f.test_box({8, -1, -11}, {14, 1, -9}) == Overlap::Crosses);   // across the right edge
    CHECK(f.test_box({-1, -1, -2000}, {1, 1, -1500}) == Overlap::Outside);  // past the far plane
}

void test_grid() {
    SpatialGrid g;
    g.insert(0, {0, 0, -40}, {4, 4, -36});
    g.insert(1, {0, 0, 36}, {4, 4, 40});          // behind the camera
    g.insert(2, {-60, 0, -70}, {70, 4, -60});     // spans three cells along X
    g.insert(3, {-1000, -8, -1000}, {1000, 0, 1000});  // large: its own list
    CHECK(g.cell_count() > 0);
    const Frustum f = Frustum::from(camera_vp());
    std::vector<uint32_t> seen;
    auto box = [](uint32_t, Vec3* lo, Vec3* hi) { *lo = {-1000, -8, -1000}, *hi = {1000, 0, 1000}; };
    g.query(f, [&](uint32_t id, Overlap) { seen.push_back(id); }, box);
    std::sort(seen.begin(), seen.end());
    CHECK((seen == std::vector<uint32_t>{0, 2, 3}));  // 2 once, though in several cells
    g.remove(2);
    g.insert(0, {0, 0, 36}, {4, 4, 40});  // moved behind the camera
    seen.clear();
    g.query(f, [&](uint32_t id, Overlap) { seen.push_back(id); }, box);
    CHECK((seen == std::vector<uint32_t>{3}));
    g.clear();
    CHECK(g.cell_count() == 0);
}

void test_follows_the_tree() {
    auto game = Instance::create("DataModel", Access::Engine);
    Instance* ws = add("Workspace", game.get());
    Instance* a = add("Part", ws, {0, 0, -20});
    Instance* model = add("Model", ws);
    Instance* b = add("Part", model, {10, 0, -20});

    RenderScene scene;
    scene.attach(ws);
    scene.update();
    CHECK(count(scene.parts()) == 2);

    // Added later, at any depth.
    Instance* c = add("WedgePart", model, {-10, 0, -20});
    scene.update();
    CHECK(count(scene.parts()) == 3);

    // A property change is picked up on the next update.
    c->set("Transparency", 0.5);
    scene.update();
    CHECK(scene.parts().transparent.size() == 1);
    c->set("Transparency", 1.0);  // fully transparent draws nothing
    scene.update();
    CHECK(count(scene.parts()) == 2);
    c->set("Transparency", 0.0);
    scene.update();
    CHECK(count(scene.parts()) == 3);

    // Removing a Model removes the parts in it.
    auto keep = model->shared_from_this();
    model->set_parent(nullptr);
    scene.update();
    CHECK((sources(scene.parts()) == std::set<const Instance*>{a}));
    // And putting it back brings them back.
    model->set_parent(ws);
    scene.update();
    CHECK((sources(scene.parts()) == std::set<const Instance*>{a, b, c}));

    // Culling follows moves.
    SceneParts seen;
    scene.cull(camera_vp(), &seen);
    CHECK(count(seen) == 3);
    CFrame behind;
    behind.pos = {0, 0, 50};
    a->set("CFrame", behind);
    scene.update();
    scene.cull(camera_vp(), &seen);
    CHECK((sources(seen) == std::set<const Instance*>{b, c}));

    // Attaching again to the same Workspace is free and changes nothing.
    scene.attach(ws);
    scene.update();
    CHECK(count(scene.parts()) == 3);

    // The Workspace going away empties the scene without touching freed memory.
    keep.reset();
    game.reset();
    scene.update();
    CHECK(count(scene.parts()) == 0);
}

// The grid must keep exactly what testing every part on its own keeps.
void test_cull_matches_brute_force() {
    auto game = Instance::create("DataModel", Access::Engine);
    Instance* ws = add("Workspace", game.get());
    add("Part", ws, {0, -8, 0}, {2048, 16, 2048});  // baseplate, in the large list
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> pos(-600, 600), size(0.5f, 90);
    for (int i = 0; i < 3000; ++i) add("Part", ws, {pos(rng), pos(rng) * 0.2f, pos(rng)}, {size(rng), size(rng), size(rng)});

    RenderScene scene;
    scene.attach(ws);
    scene.update();
    CHECK(count(scene.parts()) == 3001);

    const Vec3 eyes[] = {{0, 20, 0}, {300, 50, 200}, {-700, 5, 700}};
    for (const Vec3 eye : eyes) {
        const Mat4 vp = camera_vp(eye);
        const Frustum f = Frustum::from(vp);
        std::set<const Instance*> expected;
        for (const auto& d : scene.parts().opaque) {
            Vec3 lo, hi;
            part_box(d, &lo, &hi);
            if (f.test_box(lo, hi) != Overlap::Outside) expected.insert(d.source);
        }
        SceneParts seen;
        scene.cull(vp, &seen);
        CHECK(sources(seen) == expected);
        CHECK(count(seen) == expected.size());  // nothing twice
        CHECK(scene.last_cull().kept < scene.last_cull().parts);  // something was culled
        // Whole cells in view need no test per part.
        CHECK(scene.last_cull().tested < scene.last_cull().kept);
        std::fprintf(stderr, "eye %.0f,%.0f,%.0f: %zu of %zu kept, %zu tested one by one\n", eye.x, eye.y, eye.z,
                     scene.last_cull().kept, scene.last_cull().parts, scene.last_cull().tested);
    }
}
// The sun's shadow map must cover everything the camera sees out to the
// shadow distance, from any camera direction and sun height.
void test_shadow_view() {
    EditorCamera cam;
    const Vec3 suns[] = {{0.3f, 0.8f, 0.5f}, {-0.46f, 0.8f, 0.41f}, {0, 1, 0}, {0.95f, 0.05f, 0}};
    const Vec3 targets[] = {{0, 0, -50}, {100, -20, 30}, {0, 300, 1}};
    for (const Vec3 sun : suns)
        for (const Vec3 target : targets) {
            cam.look_at({10, 20, 30}, target);
            const ShadowView v = fit_shadow_view(cam, 16.0f / 9.0f, normalize(sun));
            CHECK(v.texel > 0 && v.depth_range > 0);
            // Points inside the camera's view, near and at the shadow distance.
            const float t = std::tan(cam.fov_y_degrees * kPi / 360.0f);
            for (const float d : {cam.near_z, kShadowDistance * 0.5f, kShadowDistance})
                for (const float sx : {-1.0f, 1.0f})
                    for (const float sy : {-1.0f, 1.0f}) {
                        const Vec3 p = cam.position() + cam.look_vector() * d +
                                       cam.right_vector() * (sx * t * 16.0f / 9.0f * d) + cam.up_vector() * (sy * t * d);
                        const Vec3 c = transform_point(v.view_projection, p);
                        CHECK(std::abs(c.x) <= 1 && std::abs(c.y) <= 1 && c.z >= 0 && c.z <= 1);
                        // And a point 400 studs toward the sun from it, where a tall
                        // caster's top could be, is still in front of the map's near plane.
                        CHECK(transform_point(v.view_projection, p + normalize(sun) * 400).z >= 0);
                    }
        }
}
}  // namespace

// RenderFidelity: which level a distance gives, with the 10-stud margin
// that stops a part flickering on a boundary.
void test_detail_table() {
    constexpr int32_t kAutomatic = 0, kPrecise = 1, kPerformance = 2;
    CHECK(detail_for(kAutomatic, 100, Detail::Full) == Detail::Full);
    CHECK(detail_for(kAutomatic, 300, Detail::Full) == Detail::Medium);
    CHECK(detail_for(kAutomatic, 1000, Detail::Full) == Detail::Low);  // straight past Medium
    CHECK(detail_for(kAutomatic, 100, Detail::Low) == Detail::Full);
    // Within the margin a part keeps its level, in either direction.
    CHECK(detail_for(kAutomatic, 255, Detail::Full) == Detail::Full);
    CHECK(detail_for(kAutomatic, 261, Detail::Full) == Detail::Medium);
    CHECK(detail_for(kAutomatic, 245, Detail::Medium) == Detail::Medium);
    CHECK(detail_for(kAutomatic, 239, Detail::Medium) == Detail::Full);
    CHECK(detail_for(kAutomatic, 495, Detail::Low) == Detail::Low);
    CHECK(detail_for(kAutomatic, 489, Detail::Low) == Detail::Medium);
    // Jumping from Full to just past 500 stops at Medium until the margin is passed.
    CHECK(detail_for(kAutomatic, 505, Detail::Full) == Detail::Medium);
    CHECK(detail_for(kAutomatic, 505, Detail::Medium) == Detail::Medium);
    CHECK(detail_for(kAutomatic, 511, Detail::Medium) == Detail::Low);
    CHECK(detail_for(kPrecise, 5000, Detail::Full) == Detail::Full);
    CHECK(detail_for(kPrecise, 5000, Detail::Low) == Detail::Full);
    CHECK(detail_for(kPerformance, 200, Detail::Full) == Detail::Medium);
    CHECK(detail_for(kPerformance, 300, Detail::Full) == Detail::Low);
    CHECK(detail_for(99, 300, Detail::Full) == Detail::Medium);  // unknown values act as Automatic

    CHECK(detail_tolerance(Detail::Full, {100, 100, 100}) == 0);
    CHECK_NEAR(detail_tolerance(Detail::Medium, {100, 100, 100}), 0.25, 1e-9);
    CHECK_NEAR(detail_tolerance(Detail::Low, {100, 100, 100}), 1.0, 1e-9);
    CHECK_NEAR(detail_tolerance(Detail::Low, {3, 4, 0}), 0.25, 1e-6);  // capped at a twentieth of the size

    CHECK(distance_to_box({0, 0, 0}, {-1, -1, -1}, {1, 1, 1}) == 0);
    CHECK_NEAR(distance_to_box({4, 5, 0}, {-1, -1, -1}, {1, 1, 1}), 5, 1e-5);
}

// A union far from the detail origin is drawn with a simpler mesh, copies
// share each level, Precise never changes, and no origin means full detail.
void test_detail_levels() {
    auto game = Instance::create("DataModel", Access::Engine);
    Instance* ws = add("Workspace", game.get());
    Instance* ball = add("Part", ws, {0, 0, 0}, {8, 8, 8});
    ball->set("Shape", EnumValue{"PartType", 0});
    Instance* block = add("Part", ws, {4, 0, 0}, {4, 4, 4});
    const modeling::OperationResult u = modeling::union_parts({ball, block});
    CHECK(u.result != nullptr);
    if (!u.result) return;
    ball->set_parent(nullptr);
    block->set_parent(nullptr);
    Instance* uni = u.result.get();
    uni->set_parent(ws);
    std::shared_ptr<Instance> copy = uni->clone();
    copy->set_parent(ws);
    // Union a flat-faced one too: it has nothing to simplify.
    Instance* b1 = add("Part", ws, {0, 0, 100});
    Instance* b2 = add("Part", ws, {2, 0, 100});
    const modeling::OperationResult flat = modeling::union_parts({b1, b2});
    CHECK(flat.result != nullptr);
    if (!flat.result) return;
    b1->set_parent(nullptr);
    b2->set_parent(nullptr);
    flat.result->set_parent(ws);

    RenderScene scene;
    scene.attach(ws);
    auto mesh_of = [&](const Instance* inst) -> std::shared_ptr<const geometry::Mesh> {
        for (const PartDraw& d : scene.parts().opaque)
            if (d.source == inst) return d.mesh;
        return nullptr;
    };
    auto tris = [&](const Instance* inst) {
        auto m = mesh_of(inst);
        return m ? m->triangle_count() : size_t(0);
    };

    scene.update();  // no detail origin: full detail
    const size_t full = tris(uni);
    const auto flat_full = mesh_of(flat.result.get());
    CHECK(full > 0 && flat_full);

    scene.set_detail_origin(Vec3{0, 0, 350});  // about 340 studs away: Medium
    scene.update();
    const size_t medium = tris(uni);
    CHECK(medium > 0 && medium < full);
    CHECK(mesh_of(uni) == mesh_of(copy.get()));  // copies share the level's mesh
    CHECK(mesh_of(flat.result.get()) == flat_full);  // nothing to simplify: same mesh

    scene.set_detail_origin(Vec3{0, 0, 2000});
    scene.update();
    const size_t low = tris(uni);
    CHECK(low > 0 && low < medium);
    CHECK(mesh_of(flat.result.get()) == flat_full);

    // Precise stays at full detail however far away.
    copy->set("RenderFidelity", EnumValue{"RenderFidelity", 1});
    scene.update();
    CHECK(tris(copy.get()) == full);
    CHECK(tris(uni) == low);

    // Back near the camera, and with no origin, everything is full detail.
    scene.set_detail_origin(Vec3{0, 0, 20});
    scene.update();
    CHECK(tris(uni) == full);
    scene.set_detail_origin(Vec3{0, 0, 2000});
    scene.update();
    CHECK(tris(uni) == low);
    scene.set_detail_origin(std::nullopt);
    scene.update();
    CHECK(tris(uni) == full);
    // Culling hands out the same meshes as parts().
    SceneParts visible;
    scene.set_detail_origin(Vec3{0, 0, 2000});
    scene.update();
    scene.cull(perspective(kPi / 4, 1, 0.5f, 5000) * view_from_axes({0, 0, 2000}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}),
               &visible);
    bool seen = false;
    for (const PartDraw& d : visible.opaque)
        if (d.source == uni) seen = d.mesh && d.mesh->triangle_count() == low;
    CHECK(seen);
}

int main() {
    test_detail_table();
    test_detail_levels();
    test_shadow_view();
    test_frustum();
    test_grid();
    test_follows_the_tree();
    test_cull_matches_brute_force();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
