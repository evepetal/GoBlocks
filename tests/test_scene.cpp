// Checks how the renderer reads a place: which parts it draws and how,
// the stud grid's position, lighting, picking and focus bounds.
#include <algorithm>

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
}  // namespace

int main() {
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

    // Picking hits the nearest part along the ray.
    const Ray down{{10, 50, 0}, {0, -1, 0}};
    float t = 0;
    CHECK(pick_part(parts, down, &t) == ball);
    CHECK_NEAR(t, 50 - 5, 1e-3);  // top of a 4-stud ball centred at y = 3
    const Ray miss{{1000, 50, 1000}, {0, 1, 0}};
    CHECK(pick_part(parts, miss) == nullptr);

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
            CHECK(s1.opaque[0].size.x == 6);  // picking still uses the union's box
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

    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
