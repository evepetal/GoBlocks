// Checks how the renderer reads a place: which parts it draws and how,
// the stud grid's position, lighting, picking and focus bounds.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <array>
#include <random>
#include <vector>

#include "check.hpp"
#include "engine/core/instance.hpp"
#include "engine/modeling/solid_modeling.hpp"
#include "engine/render/materials.hpp"
#include "engine/render/scene.hpp"

using namespace goblocks;
using namespace goblocks::render;

namespace {
Instance* add(const char* cls, Instance* parent) {
    auto i = Instance::create(cls, Access::Engine);
    i->set_parent(parent);
    return i.get();
}
void place(Instance* p, float x, float y, float z) {
    CFrame cf;
    cf.pos = {x, y, z};
    p->set("CFrame", cf);
}

// ---- A second way to cast a ray, to check pick_part against ---------------
//
// pick_part finds each shape from its formula (a sphere, a tube, a few
// planes). This instead tries every triangle of the mesh the shape is drawn
// from, the slow obvious way and in doubles: where does the ray cross the
// triangle's plane, and is that point on the inner side of all three edges?

struct P3 {
    double x = 0, y = 0, z = 0;
};
P3 operator-(P3 a, P3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
P3 operator+(P3 a, P3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
P3 operator*(P3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot3(P3 a, P3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
P3 cross3(P3 a, P3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
P3 unit(P3 a) { return a * (1 / std::sqrt(dot3(a, a))); }
P3 from(Vec3 v) { return {v.x, v.y, v.z}; }

struct SlowHit {
    bool any = false;
    double t = 0;
    std::vector<P3> normals;  // of every triangle crossed within a hair of t (several at an edge)
};

// The mesh is in the part's frame; `scale` grows or shrinks it about the
// part's centre before it is turned and moved into the world.
SlowHit slow_cast(const geometry::Mesh& mesh, double scale, const PartDraw& d, P3 origin, P3 dir) {
    struct Crossing {
        double t;
        P3 normal;
        bool from_inside;  // the ray crosses this triangle on its way out
    };
    std::vector<Crossing> crossings;
    auto corner = [&](uint32_t index) {
        const auto& p = mesh.positions[index];
        const double x = p.x * scale, y = p.y * scale, z = p.z * scale;
        const auto& r = d.rotation;
        return P3{d.position.x + r[0] * x + r[1] * y + r[2] * z, d.position.y + r[3] * x + r[4] * y + r[5] * z,
                  d.position.z + r[6] * x + r[7] * y + r[8] * z};
    };
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const P3 a = corner(mesh.indices[i]), b = corner(mesh.indices[i + 1]), c = corner(mesh.indices[i + 2]);
        const P3 n = cross3(b - a, c - a);
        const double facing = dot3(n, dir);
        if (std::fabs(facing) < 1e-14) continue;
        const double t = dot3(n, a - origin) / facing;
        if (t < 0) continue;
        const P3 p = origin + dir * t;
        const double slack = -1e-9 * dot3(n, n);
        if (dot3(cross3(b - a, p - a), n) < slack || dot3(cross3(c - b, p - b), n) < slack ||
            dot3(cross3(a - c, p - c), n) < slack)
            continue;
        crossings.push_back({t, unit(n), facing > 0});
    }
    SlowHit hit;
    bool leaving = false;
    for (const Crossing& c : crossings)
        if (!hit.any || c.t < hit.t) {
            hit = {true, c.t, {}};
            leaving = c.from_inside;
        }
    // The shapes are convex, so a ray whose first crossing is on the way
    // out started inside, which counts as a hit at distance 0.
    if (leaving) return {true, 0, {}};
    for (const Crossing& c : crossings)
        if (c.t <= hit.t + 1e-3) hit.normals.push_back(c.normal);
    return hit;
}

// A rotation from three angles, row-major like CFrame.
std::array<float, 9> turned(float ax, float ay, float az) {
    const float cx = std::cos(ax), sx = std::sin(ax), cy = std::cos(ay), sy = std::sin(ay), cz = std::cos(az),
                sz = std::sin(az);
    return {cy * cz, -cy * sz, sy, sx * sy * cz + cx * sz, -sx * sy * sz + cx * cz, -sx * cy,
            -cx * sy * cz + sx * sz, cx * sy * sz + sx * cz, cx * cy};
}

// Thousands of rays at each plain shape, turned every which way, checked
// against the slow cast and against what the shape's definition says.
void test_pick_matches_the_drawn_shape() {
    std::mt19937 rng(20261209);
    auto uniform = [&](float lo, float hi) { return lo + (hi - lo) * float(rng() >> 8) / float(1 << 24); };
    static const int anchor = 0;
    const Instance* const some_part = reinterpret_cast<const Instance*>(&anchor);  // never looked inside
    int hits[kPartShapeCount] = {}, misses_inside_box[kPartShapeCount] = {};

    for (int s = 0; s < kPartShapeCount; ++s)
        for (goblocks::Vector3 size : {goblocks::Vector3{4, 1, 2}, goblocks::Vector3{2, 6, 3}, goblocks::Vector3{5, 5, 5},
                                       goblocks::Vector3{0.4f, 3, 8}}) {
            const PartShape shape = PartShape(s);
            const geometry::Mesh mesh = geometry::make_part_mesh(shape, size);
            const bool round = shape == PartShape::Ball || shape == PartShape::Cylinder;
            // The drawn ball and cylinder have flat facets whose corners
            // lie on the true round surface, so the mesh is a little
            // smaller than the shape. Shrunk a touch it is inside the true
            // shape; grown by a bit more than the facets cut off (1% for
            // 32 segments by 16 rings) it is outside. The true surface is
            // between the two. Flat shapes need only rounding room.
            const double inner = 0.9999, outer = round ? 1.012 : 1.0001;
            const double leeway = 1e-3;

            for (int n = 0; n < 2000; ++n) {
                PartDraw d;
                d.source = some_part;
                d.shape = shape;
                d.position = {uniform(-50, 50), uniform(-50, 50), uniform(-50, 50)};
                d.rotation = turned(uniform(-3.2f, 3.2f), uniform(-3.2f, 3.2f), uniform(-3.2f, 3.2f));
                d.size = part_render_size(shape, {size.x, size.y, size.z});
                SceneParts scene;
                scene.opaque.push_back(d);

                // From somewhere around the part towards a point in or just
                // beside its box, so there are hits, near misses and rays
                // through the empty corners.
                const float reach = 12;
                Ray ray;
                ray.origin = d.position + Vec3{uniform(-reach, reach), uniform(-reach, reach), uniform(-reach, reach)};
                const Vec3 aim = d.position + Vec3{uniform(-0.65f, 0.65f) * size.x, uniform(-0.65f, 0.65f) * size.y,
                                                   uniform(-0.65f, 0.65f) * size.z};
                if (length(aim - ray.origin) < 1e-3f) continue;
                ray.direction = normalize(aim - ray.origin);

                float t = -1;
                Vec3 normal;
                const bool hit = pick_part(scene, ray, &t, &normal) != nullptr;
                const SlowHit in = slow_cast(mesh, inner, d, from(ray.origin), from(ray.direction));
                const SlowHit out = slow_cast(mesh, outer, d, from(ray.origin), from(ray.direction));

                // Hit and miss: whatever hits the smaller mesh hits the
                // shape, whatever misses the larger one misses it.
                if (in.any) CHECK(hit);
                if (!out.any) CHECK(!hit);
                if (!hit) {
                    // Count rays that cross the box but not the shape: the
                    // clicks the old box-only picking got wrong.
                    SceneParts as_box = scene;
                    as_box.opaque[0].shape = PartShape::Block;
                    if (pick_part(as_box, ray)) ++misses_inside_box[s];
                    continue;
                }
                ++hits[s];
                // Distance: no nearer than the larger mesh, no further
                // than the smaller one.
                if (out.any) CHECK(t >= out.t - leeway);
                if (in.any) CHECK(t <= in.t + leeway);
                CHECK_NEAR(length(normal), 1, 1e-4);
                if (t == 0) continue;  // started inside: nothing more to check

                // The hit point, back in the part's own frame.
                const Vec3 w = ray.origin + ray.direction * t - d.position;
                const auto& r = d.rotation;
                const Vec3 p{r[0] * w.x + r[3] * w.y + r[6] * w.z, r[1] * w.x + r[4] * w.y + r[7] * w.z,
                             r[2] * w.x + r[5] * w.y + r[8] * w.z};
                const Vec3 local{r[0] * normal.x + r[3] * normal.y + r[6] * normal.z,
                                 r[1] * normal.x + r[4] * normal.y + r[7] * normal.z,
                                 r[2] * normal.x + r[5] * normal.y + r[8] * normal.z};
                CHECK(dot(normal, ray.direction) <= 1e-4f);  // the surface faces the viewer
                if (shape == PartShape::Ball) {
                    // On the sphere, and the surface faces straight out.
                    const float radius = std::min({size.x, size.y, size.z}) / 2;
                    CHECK_NEAR(length(p), radius, 1e-3);
                    CHECK(dot(local, normalize(p)) > 0.9999f);
                } else if (shape == PartShape::Cylinder) {
                    // On a flat end (facing along X) or on the round side
                    // (facing straight out from the X axis).
                    const float radius = std::min(size.y, size.z) / 2;
                    const float from_axis = std::hypot(p.y, p.z);
                    if (std::fabs(local.x) > 0.5f) {
                        CHECK_NEAR(std::fabs(p.x), size.x / 2, 1e-3);
                        CHECK(from_axis <= radius + 1e-3f && std::fabs(local.x) > 0.9999f);
                    } else {
                        CHECK_NEAR(from_axis, radius, 1e-3);
                        CHECK(std::fabs(p.x) <= size.x / 2 + 1e-3f);
                        CHECK(dot(local, normalize(Vec3{0, p.y, p.z})) > 0.9999f);
                    }
                } else if (in.any && t >= in.t - leeway) {
                    // Flat shapes: the normal is that of the triangle the
                    // slow cast crossed (any of them, right on an edge).
                    bool same = false;
                    for (const P3& m : in.normals) same |= dot3(m, from(normal)) > 0.9999;
                    CHECK(same);
                }
            }
        }
    // The sweep really did cover both hits and the empty corners of each
    // box (a block has no empty corners).
    for (int s = 0; s < kPartShapeCount; ++s) {
        CHECK(hits[s] > 1000);
        CHECK(s == int(PartShape::Block) ? misses_inside_box[s] == 0 : misses_inside_box[s] > 100);
    }
}

}  // namespace

int main() {
    test_pick_matches_the_drawn_shape();

    auto game = Instance::create("DataModel", Access::Engine);
    Instance* ws = add("Workspace", game.get());

    Instance* base = add("Part", ws);
    base->set("Name", std::string("Baseplate"));
    base->set("Size", goblocks::Vector3{512, 16, 512});
    place(base, 0, -8, 0);
    Instance* spawn = add("SpawnLocation", ws);
    spawn->set("Size", goblocks::Vector3{12, 1, 12});
    place(spawn, 0, 0.5f, 0);

    Instance* model = add("Model", ws);
    Instance* ball = add("Part", model);
    ball->set("Shape", EnumValue{"PartType", 0});
    ball->set("Size", goblocks::Vector3{4, 6, 5});
    ball->set("Material", EnumValue{"Material", 288});  // Neon
    place(ball, 10, 3, 0);
    Instance* wedge = add("WedgePart", model);
    place(wedge, -10, 1, 0);
    Instance* corner = add("CornerWedgePart", ws);
    place(corner, 0, 1, -10);
    Instance* glass = add("Part", ws);
    glass->set("Transparency", 0.5);
    place(glass, 0, 1, 10);
    Instance* ghost = add("Part", ws);
    ghost->set("Transparency", 1.0);
    Instance* in_ghost = add("Part", ghost);  // still drawn: only the ghost is invisible
    place(in_ghost, 20, 1, 20);
    add("Part", game.get());  // outside Workspace: never drawn

    const SceneParts parts = collect_parts(*ws);
    CHECK(parts.opaque.size() == 6);  // baseplate, spawn, ball, wedge, corner wedge, in_ghost
    CHECK(parts.transparent.size() == 1);
    CHECK(parts.transparent[0].source == glass);
    CHECK_NEAR(parts.transparent[0].transparency, 0.5, 1e-6);

    auto find = [&](const Instance* i) -> const PartDraw* {
        for (const PartDraw& d : parts.opaque)
            if (d.source == i) return &d;
        return nullptr;
    };
    CHECK(find(ghost) == nullptr && find(in_ghost) != nullptr);
    const PartDraw* b = find(ball);
    CHECK(b && b->shape == PartShape::Ball && b->size.x == 4 && b->size.y == 4 && b->size.z == 4);
    CHECK(b && b->material == 288 && b->position.x == 10);
    CHECK(find(wedge) && find(wedge)->shape == PartShape::Wedge);
    CHECK(find(corner) && find(corner)->shape == PartShape::CornerWedge);
    CHECK(find(spawn) && find(spawn)->mark == TopMark::Spawn);
    CHECK(find(base) && find(base)->mark == TopMark::None);

    // The grid sits on the baseplate's top face and stops at its edges.
    const GridPlane g = find_grid_plane(*ws);
    CHECK_NEAR(g.y, 0, 1e-6);
    CHECK_NEAR(g.min_x, -256, 1e-4);
    CHECK_NEAR(g.max_z, 256, 1e-4);

    // Neon glows; every material in the enum has a look; unknown is Plastic.
    CHECK(material_look(288).emissive > 0.5f);
    // Every Enum.Material item has its own row, so a material added to the
    // enum fails here until it gets a look.
    int count = 0;
    const MaterialEntry* table = material_table(&count);
    const api::EnumInfo* e = Reflection::get().find_enum("Material");
    CHECK(e != nullptr);
    for (int k = 0; e && k < e->count; ++k) {
        bool found = false;
        for (int i = 0; i < count; ++i)
            found |= table[i].value == e->items[k].value && std::string_view(table[i].name) == e->items[k].name;
        if (!found) std::fprintf(stderr, "  no look for Material.%s\n", e->items[k].name);
        CHECK(found);
    }
    CHECK(e && count == e->count);
    CHECK(material_look(99999).pattern == material_look(256).pattern);

    // Lighting: noon sun is high, the defaults come from the class database.
    Instance* lighting = add("Lighting", game.get());
    lighting->set("ClockTime", 12.0);
    const SceneLighting l = read_lighting(lighting);
    CHECK(l.sun_direction.y > 0.85f);
    CHECK_NEAR(l.brightness, 3, 1e-6);
    CHECK(l.day == 1 && !l.fog && !l.has_atmosphere);
    // At night the light comes from the moon, dimmer and bluer.
    lighting->set("ClockTime", 0.0);
    const SceneLighting night = read_lighting(lighting);
    CHECK(night.day == 0 && night.sun_direction.y > 0.85f);
    CHECK(night.light_color.z > night.light_color.x && night.light_color.x < 0.2f);
    // Fog is on only with a FogEnd below the default, and off again with
    // an Atmosphere, whose values are clamped to their ranges.
    lighting->set("FogEnd", 500.0);
    CHECK(read_lighting(lighting).fog);
    Instance* air = add("Atmosphere", lighting);
    air->set("Haze", 50.0);
    const SceneLighting hazy = read_lighting(lighting);
    CHECK(!hazy.fog && hazy.has_atmosphere && hazy.atmosphere.haze == 10);
    CHECK_NEAR(hazy.atmosphere.density, 0.395f, 1e-6);
    Instance* sky = add("Sky", lighting);
    sky->set("StarCount", int64_t(9000));
    CHECK(read_lighting(lighting).star_count == 5000);

    // Picking hits the nearest part along the ray.
    const Ray down{{10, 50, 0}, {0, -1, 0}};
    float t = 0;
    CHECK(pick_part(parts, down, &t) == ball);
    CHECK_NEAR(t, 50 - 5, 1e-3);  // top of a 4-stud ball centred at y = 3
    const Ray miss{{1000, 50, 1000}, {0, 1, 0}};
    CHECK(pick_part(parts, miss) == nullptr);
    Vec3 normal;
    CHECK(pick_part(parts, down, nullptr, &normal) == ball);
    CHECK_NEAR(normal.x, 0, 1e-5);
    CHECK_NEAR(normal.y, 1, 1e-5);

    // Parts are picked as the shapes they are drawn as, not as their boxes.
    // The ball is 4 studs across in a 4 x 6 x 5 box: a ray down through a
    // corner of that box is 2.69 studs from the ball's centre line, passes
    // the ball and lands on the baseplate (top at y = 0).
    const Ray past_ball{{11.9f, 50, 1.9f}, {0, -1, 0}};
    CHECK(pick_part(parts, past_ball, &t) == base);
    CHECK_NEAR(t, 50, 1e-3);
    // Just inside the ball's edge it still hits: 1.9 studs out, the
    // surface is at height 3 + sqrt(4 - 1.9^2).
    const Ray ball_edge{{11.9f, 50, 0}, {0, -1, 0}};
    CHECK(pick_part(parts, ball_edge, &t, &normal) == ball);
    CHECK_NEAR(t, 50 - (3 + std::sqrt(4 - 1.9f * 1.9f)), 1e-3);
    CHECK_NEAR(normal.x, 1.9f / 2, 1e-4);
    // The wedge is 4 x 1 x 2 at y = 1, sloping from its bottom front edge
    // (z = -1, y = 0.5) up to its top back edge (z = 1, y = 1.5). Halfway
    // to the front the slope is at y = 0.75, a quarter stud above the
    // bottom; the box's top is 0.75 above that.
    const Ray on_slope{{-10, 50, -0.5f}, {0, -1, 0}};
    CHECK(pick_part(parts, on_slope, &t, &normal) == wedge);
    CHECK_NEAR(t, 50 - 0.75, 1e-3);
    // The slope faces up and forward: 2 along, 1 up, so its normal is
    // (0, 2, -1) / sqrt(5).
    CHECK_NEAR(normal.y, 2 / std::sqrt(5.0), 1e-4);
    CHECK_NEAR(normal.z, -1 / std::sqrt(5.0), 1e-4);
    // A level ray above the slope's low end goes through the empty half of
    // the wedge's box (old picking stopped it at the box's front face).
    const Ray over_slope{{-10, 1.4f, -30}, {0, 0, 1}};
    CHECK(pick_part(parts, over_slope, &t, &normal) == wedge);
    CHECK_NEAR(t, 30 + 0.8, 1e-3);  // the slope reaches y = 1.4 at z = 0.8
    CHECK_NEAR(normal.z, -1 / std::sqrt(5.0), 1e-4);
    // The corner wedge (4 x 1 x 2 at z = -10) has its tip at the top, right,
    // front corner. Above the left back part of its box there is nothing.
    const Ray beside_tip{{-1.5f, 50, -9.5f}, {0, -1, 0}};
    CHECK(pick_part(parts, beside_tip, &t) == corner);
    // Local x = -1.5 of half width 2, z = 0.5 of half depth 1: the two
    // leaning sides are at heights 0.5 * (-1.5 / 2) and 0.5 * (-0.5 / 1)
    // above the centre (y = 1), and the solid is under both.
    CHECK_NEAR(t, 50 - (1 - 0.375), 1e-3);

    // A small ball a long way off: the distance is still right to a few
    // thousandths of a stud, not lost in rounding.
    {
        SceneParts far;
        PartDraw speck;
        speck.source = ball;
        speck.shape = PartShape::Ball;
        speck.position = {30000, 40000, 0};
        speck.size = {1, 1, 1};
        far.opaque.push_back(speck);
        const Ray to_speck{{0, 0, 0}, {0.6f, 0.8f, 0}};
        CHECK(pick_part(far, to_speck, &t, &normal) == ball);
        CHECK_NEAR(t, 50000 - 0.5, 0.02);
        CHECK_NEAR(normal.x, -0.6, 1e-3);
        const Ray beside_speck{{0, 1, 0}, {0.6f, 0.8f, 0}};  // passes 0.6 studs from its centre; its radius is 0.5
        CHECK(pick_part(far, beside_speck) == nullptr);
    }

    // Focus bounds of a Model cover everything in it.
    Vec3 c;
    float radius = 0;
    CHECK(bounding_sphere({model}, &c, &radius));
    CHECK(c.x > -10 && c.x < 10 && radius > 10);
    CHECK(!bounding_sphere({}, &c, &radius));

    // The renderer scales each shape's size-1 mesh by part_render_size; that
    // must give the same box as the geometry builder at the real Size, so
    // parts and unions of them line up.
    for (int s = 0; s < kPartShapeCount; ++s)
        for (goblocks::Vector3 size : {goblocks::Vector3{4, 1, 2}, goblocks::Vector3{2, 6, 3}, goblocks::Vector3{5, 5, 5}}) {
            const geometry::Mesh m = geometry::make_part_mesh(PartShape(s), size);
            goblocks::Vector3 hi{-1e9f, -1e9f, -1e9f};
            for (const auto& p : m.positions) hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
            const Vec3 r = part_render_size(PartShape(s), {size.x, size.y, size.z});
            CHECK_NEAR(hi.x * 2, r.x, 1e-4);
            CHECK_NEAR(hi.y * 2, r.y, 1e-4);
            CHECK_NEAR(hi.z * 2, r.z, 1e-4);
        }

    // Unions are drawn from their own mesh, kept between frames until the
    // union changes; negated parts are see-through red.
    {
        auto g2 = Instance::create("DataModel", Access::Engine);
        Instance* w2 = add("Workspace", g2.get());
        Instance* a = add("Part", w2);
        a->set("Size", goblocks::Vector3{4, 4, 4});
        Instance* b2 = add("Part", w2);
        b2->set("Size", goblocks::Vector3{4, 4, 4});
        place(b2, 2, 0, 0);
        const modeling::OperationResult u = modeling::union_parts({a, b2});
        CHECK(u.result != nullptr);
        if (u.result) {
            u.result->set_parent(w2);
            a->set_parent(nullptr);
            b2->set_parent(nullptr);
            Instance* hole = add("Part", w2);
            place(hole, 20, 0, 0);
            const modeling::OperationResult n = modeling::negate(*hole);
            CHECK(n.result != nullptr);
            if (n.result) {
                n.result->set_parent(w2);
                hole->set_parent(nullptr);
            }

            MeshCache cache;
            const SceneParts s1 = collect_parts(*w2, &cache);
            CHECK(s1.opaque.size() == 1 && s1.opaque[0].mesh != nullptr);
            CHECK(s1.opaque[0].size.x == 6);  // the union's box, which picking tries first
            const SceneParts s2 = collect_parts(*w2, &cache);
            CHECK(s2.opaque.size() == 1 && s2.opaque[0].mesh == s1.opaque[0].mesh);  // cached
            u.result->set("Size", goblocks::Vector3{12, 8, 8});
            const SceneParts s3 = collect_parts(*w2, &cache);
            CHECK(s3.opaque.size() == 1 && s3.opaque[0].mesh != s1.opaque[0].mesh);  // rebuilt
            CHECK(s3.transparent.size() == 1);
            if (!s3.transparent.empty()) {
                CHECK(s3.transparent[0].transparency >= 0.5f);
                CHECK(s3.transparent[0].color.x > 2 * s3.transparent[0].color.y);
            }
            // Copies of one union share one mesh, so they draw as one
            // instanced batch; a copy that is resized gets its own.
            auto copy = u.result->clone(Access::Engine);
            copy->set_parent(w2);
            const SceneParts s4 = collect_parts(*w2, &cache);
            CHECK(s4.opaque.size() == 2 && s4.opaque[0].mesh && s4.opaque[0].mesh == s4.opaque[1].mesh);
            copy->set("Size", goblocks::Vector3{6, 4, 4});
            const SceneParts s5 = collect_parts(*w2, &cache);
            CHECK(s5.opaque.size() == 2 && s5.opaque[0].mesh != s5.opaque[1].mesh);
            copy->set_parent(nullptr);
            // Without a cache, unions fall back to their box.
            const SceneParts plain = collect_parts(*w2);
            CHECK(plain.opaque.size() == 1 && plain.opaque[0].mesh == nullptr);
        }
    }

    // A union is picked by its own surface, not its box. An L: a 4 stud
    // cube with a lower step beside it (x from 2 to 4, top at y = 0), and a
    // square hole cut down through the cube around x = -1.
    {
        auto g3 = Instance::create("DataModel", Access::Engine);
        Instance* w3 = add("Workspace", g3.get());
        Instance* floor = add("Part", w3);
        floor->set("Size", goblocks::Vector3{40, 2, 40});
        place(floor, 0, -11, 0);  // top at y = -10
        Instance* cube = add("Part", w3);
        cube->set("Size", goblocks::Vector3{4, 4, 4});
        Instance* step = add("Part", w3);
        step->set("Size", goblocks::Vector3{2, 2, 4});
        place(step, 3, -1, 0);
        Instance* drill = add("Part", w3);
        drill->set("Size", goblocks::Vector3{1, 8, 1});
        place(drill, -1, 0, 0);
        const modeling::OperationResult hole = modeling::negate(*drill);
        CHECK(hole.result != nullptr);
        if (hole.result) hole.result->set_parent(w3);
        drill->set_parent(nullptr);
        const modeling::OperationResult l = modeling::union_parts({cube, step, hole.result.get()});
        CHECK(l.result != nullptr);
        if (l.result) {
            l.result->set_parent(w3);
            cube->set_parent(nullptr);
            step->set_parent(nullptr);
            hole.result->set_parent(nullptr);
            MeshCache cache;
            const SceneParts scene = collect_parts(*w3, &cache);
            float t = 0;
            Vec3 normal;
            // Onto the cube's top (y = 2).
            CHECK(pick_part(scene, Ray{{1, 50, 0}, {0, -1, 0}}, &t, &normal) == l.result.get());
            CHECK_NEAR(t, 48, 1e-3);
            CHECK_NEAR(normal.y, 1, 1e-4);
            // Over the step the box's top is empty: the ray goes on down
            // to the step's own top (y = 0).
            CHECK(pick_part(scene, Ray{{3, 50, 0}, {0, -1, 0}}, &t, &normal) == l.result.get());
            CHECK_NEAR(t, 50, 1e-3);
            CHECK_NEAR(normal.y, 1, 1e-4);
            // From the side at the step's height: its end face (x = 4).
            CHECK(pick_part(scene, Ray{{50, -1, 0}, {-1, 0, 0}}, &t, &normal) == l.result.get());
            CHECK_NEAR(t, 46, 1e-3);
            CHECK_NEAR(normal.x, 1, 1e-4);
            // From the side above the step: the cube's wall (x = 2).
            CHECK(pick_part(scene, Ray{{50, 1, 0}, {-1, 0, 0}}, &t, &normal) == l.result.get());
            CHECK_NEAR(t, 48, 1e-3);
            // Down the hole: through the union to the floor behind it.
            CHECK(pick_part(scene, Ray{{-1, 50, 0}, {0, -1, 0}}, &t, &normal) == floor);
            CHECK_NEAR(t, 60, 1e-3);
            // Slanting into the hole: its far wall (x = -1.5, facing +x),
            // which the ray reaches 0.25 studs below the top.
            const Vec3 slant = normalize(Vec3{-1, -1, 0});
            CHECK(pick_part(scene, Ray{{8.75f, 12, 0}, slant}, &t, &normal) == l.result.get());
            CHECK_NEAR(t, 10.25 * std::sqrt(2.0), 1e-3);
            CHECK_NEAR(normal.x, 1, 1e-4);
        }
    }

    // MeshParts draw their mesh file stretched to Size; a SpecialMesh
    // reshapes its parent part. Neither is drawn from a file that is not
    // there (a Roblox asset id): those stay boxes.
    {
        const std::string obj = (std::filesystem::temp_directory_path() / "goblocks_scene_tet.obj").string();
        std::ofstream(obj) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
        auto g3 = Instance::create("DataModel", Access::Engine);
        Instance* w3 = add("Workspace", g3.get());
        Instance* mp = add("MeshPart", w3);
        mp->set("MeshId", obj, Access::Engine);
        mp->set("Size", goblocks::Vector3{2, 4, 6});
        mp->set("Color", Color3{0.5f, 1, 1});
        MeshCache cache;
        SceneParts s = collect_parts(*w3, &cache);
        CHECK(s.opaque.size() == 1 && s.opaque[0].mesh && s.opaque[0].mesh->triangle_count() == 4);
        if (!s.opaque.empty() && s.opaque[0].mesh) {
            float hi_x = -1e9f, hi_z = -1e9f;
            for (const auto& p : s.opaque[0].mesh->positions) hi_x = std::max(hi_x, p.x), hi_z = std::max(hi_z, p.z);
            CHECK_NEAR(hi_x, 1, 1e-5);  // stretched to fill Size, centred
            CHECK_NEAR(hi_z, 3, 1e-5);
            CHECK_NEAR(s.opaque[0].mesh->colors[0].r, 0.5, 0.01);  // the part's colour (stored in 8 bits)
            CHECK(s.opaque[0].color.x == 1);  // the mesh carries the colour
        }
        // Copies share one mesh.
        mp->clone(Access::Engine)->set_parent(w3);
        s = collect_parts(*w3, &cache);
        CHECK(s.opaque.size() == 2 && s.opaque[0].mesh == s.opaque[1].mesh);

        Instance* online = add("MeshPart", w3);
        online->set("MeshId", std::string("rbxassetid://1"), Access::Engine);
        Instance* head = add("Part", w3);
        head->set("Size", goblocks::Vector3{2, 1, 1});
        Instance* sm = add("SpecialMesh", head);
        sm->set("Scale", goblocks::Vector3{1.25f, 1.25f, 1.25f});
        Instance* file_mesh = add("Part", w3);
        Instance* fm = add("SpecialMesh", file_mesh);
        fm->set("MeshType", EnumValue{"MeshType", 5});
        fm->set("MeshId", obj);
        fm->set("Scale", goblocks::Vector3{10, 10, 10});
        fm->set("Offset", goblocks::Vector3{0, 20, 0});
        s = collect_parts(*w3, &cache);
        for (const PartDraw& d : s.opaque) {
            if (d.source == online) CHECK(d.mesh == nullptr);
            if (d.source == head) {
                CHECK(d.mesh != nullptr);  // an upright cylinder, 1.25 times the part
                if (d.mesh) {
                    float hi_y = -1e9f;
                    for (const auto& p : d.mesh->positions) hi_y = std::max(hi_y, p.y);
                    CHECK_NEAR(hi_y, 0.625, 1e-5);
                }
            }
            if (d.source == file_mesh) {
                // The file's own size times Scale, raised by Offset; the
                // culling box grows to hold it.
                CHECK(d.mesh != nullptr);
                CHECK(d.size.y >= 2 * 25 - 1e-3f);
            }
        }
        // Taking the SpecialMesh away makes the part a plain block again.
        sm->set_parent(nullptr);
        s = collect_parts(*w3, &cache);
        for (const PartDraw& d : s.opaque)
            if (d.source == head) CHECK(d.mesh == nullptr);
    }

    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
