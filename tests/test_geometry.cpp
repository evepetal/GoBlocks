// Tests for engine/geometry: part shapes, booleans, smoothing, colours and
// the triangle limit. Plain asserts, like the other tests.
#include <cmath>
#include <cstdio>
#include <numbers>
#include <set>
#include <string>
#include <tuple>

#include "../engine/geometry/cframe_math.hpp"
#include "../engine/geometry/primitives.hpp"
#include "../engine/geometry/solid.hpp"

using namespace goblocks;
using namespace goblocks::geometry;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

static bool near(double a, double b, double tol = 1e-3) { return std::abs(a - b) <= tol * std::max(1.0, std::abs(b)); }

// Volume enclosed by a closed mesh (divergence theorem). Positive only when
// every triangle winds counter-clockwise seen from outside.
static double mesh_volume(const Mesh& m) {
    double v = 0;
    for (size_t t = 0; t < m.indices.size(); t += 3) {
        Vector3 a = m.positions[m.indices[t]], b = m.positions[m.indices[t + 1]], c = m.positions[m.indices[t + 2]];
        v += dot(a, cross(b, c)) / 6.0;
    }
    return v;
}

static CFrame at(float x, float y, float z) { return translation({x, y, z}); }

static void test_primitives() {
    const Vector3 size{4, 2, 6};
    const double pi = std::numbers::pi;
    struct Case { PartShape shape; double volume; double tol; };
    // Round shapes are 32-sided polygons, so slightly smaller than the true shape.
    double polygon = 0.5 * kRoundSegments * std::sin(2 * pi / kRoundSegments);  // area of unit-radius 32-gon
    Case cases[] = {
        {PartShape::Block, 48, 1e-4},
        {PartShape::Wedge, 24, 1e-4},
        {PartShape::CornerWedge, 16, 1e-4},
        {PartShape::Cylinder, polygon * 1 * 1 * 4, 1e-4},  // radius min(2,6)/2 = 1, length 4
        {PartShape::Ball, 4.0 / 3.0 * pi, 0.03},           // radius min/2 = 1
    };
    for (const Case& c : cases) {
        Mesh m = make_part_mesh(c.shape, size, {1, 0, 0});
        CHECK(m.normals.size() == m.positions.size() && m.colors.size() == m.positions.size());
        CHECK(near(mesh_volume(m), c.volume, c.tol));
        // The solid made from the hull points matches the drawn mesh.
        Solid s = Solid::from_part(c.shape, size, {}, {1, 0, 0});
        CHECK(near(s.volume(), mesh_volume(m), 1e-4));
        for (Vector3 n : m.normals) CHECK(near(length(n), 1, 1e-4));
    }
    Mesh box = make_part_mesh(PartShape::Block, size);
    CHECK(box.vertex_count() == 24 && box.triangle_count() == 12);

    // Wedge: tall at the back (+Z), so the top edge is at z = +3.
    for (Vector3 p : part_hull_points(PartShape::Wedge, size))
        if (p.y > 0) CHECK(p.z > 0);
    // CornerWedge: the tip is the top right front corner.
    for (Vector3 p : part_hull_points(PartShape::CornerWedge, size))
        if (p.y > 0) CHECK(p.x > 0 && p.z < 0);
    // Cylinder runs along X: its ends are flat at x = +-2.
    for (Vector3 p : part_hull_points(PartShape::Cylinder, size)) CHECK(near(std::abs(p.x), 2));
}

static void test_booleans() {
    Solid a = Solid::from_part(PartShape::Block, {2, 2, 2}, at(0, 0, 0), {1, 0, 0});
    Solid b = Solid::from_part(PartShape::Block, {2, 2, 2}, at(1, 0, 0), {0, 0, 1});

    auto u = combine(Combine::Union, {{a}, {b}});
    CHECK(u.solid && near(u.solid->volume(), 12));
    auto i = combine(Combine::Intersect, {{a}, {b}});
    CHECK(i.solid && near(i.solid->volume(), 4));
    auto d = combine(Combine::Union, {{a}, {b, true}});
    CHECK(d.solid && near(d.solid->volume(), 4));
    Solid::Box box = d.solid->bounds_in({});
    CHECK(near(box.centre.x, -0.5) && near(box.size.x, 1) && near(box.size.y, 2));

    CHECK(!combine(Combine::Union, {{a, true}, {b, true}}).solid);
    CHECK(!combine(Combine::Intersect, {{a}, {b, true}}).solid);
    Solid far = Solid::from_part(PartShape::Block, {2, 2, 2}, at(10, 0, 0), {0, 1, 0});
    auto none = combine(Combine::Intersect, {{a}, {far}});
    CHECK(!none.solid && none.error.find("overlap") != std::string::npos);
    auto nothing_left = combine(Combine::Union, {{a}, {Solid::from_part(PartShape::Block, {4, 4, 4}, {}, {}), true}});
    CHECK(!nothing_left.solid && !nothing_left.error.empty());

    // Non-finite numbers give an invalid solid that combine refuses.
    Solid nan_part = Solid::from_part(PartShape::Block, {2, 2, 2}, at(std::nanf(""), 0, 0), {1, 1, 1});
    CHECK(!nan_part.is_valid());
    CHECK(!a.transformed(at(INFINITY, 0, 0)).is_valid());
    CHECK(!a.transformed({}, {1, std::nanf(""), 1}).is_valid());
    auto refused = combine(Combine::Union, {{a}, {nan_part}});
    CHECK(!refused.solid && refused.error.find("invalid") != std::string::npos);
    CHECK(a.is_valid());

    // Transforms: moving and scaling keep the volume rule.
    Solid moved = a.transformed(at(5, 0, 0), {2, 1, 1});
    CHECK(near(moved.volume(), 16));
    CHECK(near(moved.bounds_in({}).centre.x, 5));
}

static std::set<std::tuple<int, int, int>> colors_of(const Mesh& m) {
    std::set<std::tuple<int, int, int>> out;
    for (Color3 c : m.colors) out.insert({int(c.r * 100 + 0.5f), int(c.g * 100 + 0.5f), int(c.b * 100 + 0.5f)});
    return out;
}

static void test_colors() {
    Solid red = Solid::from_part(PartShape::Block, {2, 2, 2}, at(0, 0, 0), {1, 0, 0});
    Solid blue = Solid::from_part(PartShape::Block, {2, 2, 2}, at(1, 0.5f, 0), {0, 0, 1});
    Solid green = Solid::from_part(PartShape::Block, {1, 1, 4}, at(-0.5f, 0, 0), {0, 1, 0});

    // Each face keeps its source colour; the hole cut by the negated part
    // takes the negated part's colour.
    auto r = combine(Combine::Union, {{red}, {blue}, {green, true}});
    CHECK(r.solid);
    auto colors = colors_of(r.solid->to_mesh(0));
    CHECK(colors.size() == 3 && colors.count({100, 0, 0}) && colors.count({0, 0, 100}) && colors.count({0, 100, 0}));

    // UsePartColor paints everything one colour.
    auto one = colors_of(r.solid->to_mesh(0, Color3{0.5f, 0.5f, 0.5f}));
    CHECK(one.size() == 1 && one.count({50, 50, 50}));
    // So does recolouring the solid itself (a nested union with UsePartColor).
    CHECK(colors_of(r.solid->recolored({1, 1, 0}).to_mesh(0)).size() == 1);
}

static void test_smoothing() {
    Solid cyl = Solid::from_part(PartShape::Cylinder, {4, 2, 2}, {}, {1, 1, 1});
    Solid block = Solid::from_part(PartShape::Block, {1, 4, 4}, at(2, 0, 0), {1, 1, 1});
    auto u = combine(Combine::Union, {{cyl}, {block}});
    CHECK(u.solid);

    // Angle 0: every corner uses its own triangle's flat normal.
    Mesh flat = u.solid->to_mesh(0);
    int bent = 0;
    for (size_t t = 0; t < flat.indices.size(); t += 3) {
        Vector3 a = flat.positions[flat.indices[t]], b = flat.positions[flat.indices[t + 1]],
                c = flat.positions[flat.indices[t + 2]];
        Vector3 face = normalized(cross(b - a, c - a));
        for (int k = 0; k < 3; ++k)
            if (dot(face, flat.normals[flat.indices[t + k]]) < 0.9999f) ++bent;
    }
    CHECK(bent == 0);
    CHECK(near(mesh_volume(flat), u.solid->volume(), 1e-4));

    // 30 degrees: the cylinder's side (11.25 degrees between segments) turns
    // smooth, while the 90 degree edges of the block stay hard.
    auto radial_corners = [](const Mesh& m) {
        int count = 0;  // corners on the cylinder's side whose normal points straight out from the axis
        for (size_t i = 0; i < m.positions.size(); ++i) {
            Vector3 p = m.positions[i];
            if (p.x > 1.4f) continue;  // skip where the cylinder meets the block
            if (dot(m.normals[i], normalized({0, p.y, p.z})) > 0.9999f) ++count;
        }
        return count;
    };
    Mesh smooth = u.solid->to_mesh(30);
    CHECK(radial_corners(flat) == 0);
    CHECK(radial_corners(smooth) >= kRoundSegments);
    int hard = 0;  // the block's 90 degree edges stay hard
    for (size_t i = 0; i < smooth.positions.size(); ++i)
        if (smooth.positions[i].x > 2.4f && near(smooth.normals[i].x, 1, 1e-4)) ++hard;
    CHECK(hard >= 4);
    // Smooth shading never changes where the surface is.
    CHECK(near(mesh_volume(smooth), u.solid->volume(), 1e-4));
}

static void test_triangle_limit() {
    Solid a = Solid::from_part(PartShape::Ball, {4, 4, 4}, at(0, 0, 0), {1, 1, 1});
    Solid b = Solid::from_part(PartShape::Ball, {4, 4, 4}, at(1, 0, 0), {1, 1, 1});
    auto normal = combine(Combine::Union, {{a}, {b}});
    CHECK(normal.solid && !normal.simplified);
    int full = normal.solid->triangle_count();
    CHECK(full > 200);

    auto limited = combine(Combine::Union, {{a}, {b}}, 200);
    if (limited.solid) {
        CHECK(limited.simplified && limited.solid->triangle_count() <= 200);
    } else {
        CHECK(limited.error.find("limit") != std::string::npos);
    }
    auto impossible = combine(Combine::Union, {{a}, {b}}, 4);
    CHECK(!impossible.solid && impossible.error.find("limit") != std::string::npos);
}

// Simplifying (for far-away unions) lowers the triangle count of curved
// solids while keeping them closed, about the same size and coloured; a box
// has nothing to merge.
static void test_simplified() {
    Solid ball = Solid::from_part(PartShape::Ball, {8, 8, 8}, at(0, 0, 0), {1, 0, 0});
    Solid block = Solid::from_part(PartShape::Block, {4, 4, 4}, at(4, 0, 0), {0, 0, 1});
    auto u = combine(Combine::Union, {{ball}, {block}});
    CHECK(u.solid.has_value());
    if (!u.solid) return;
    const Solid& full = *u.solid;
    Solid medium = full.simplified(0.25);
    Solid low = full.simplified(0.8);  // Low on a union this size (capped at a twentieth of its size)
    CHECK(medium.is_valid() && !medium.is_empty() && low.is_valid() && !low.is_empty());
    CHECK(medium.triangle_count() < full.triangle_count());
    CHECK(low.triangle_count() < medium.triangle_count());
    CHECK(near(medium.volume(), full.volume(), 0.05));
    CHECK(near(low.volume(), full.volume(), 0.15));
    const Solid::Box fb = full.bounds_in({}), lb = low.bounds_in({});
    CHECK(std::abs(lb.size.x - fb.size.x) <= 1.0f && std::abs(lb.size.y - fb.size.y) <= 2.0f);
    // Both face colours survive.
    Mesh m = low.to_mesh(0);
    bool red = false, blue = false;
    for (Color3 c : m.colors) {
        red = red || (c.r > 0.9f && c.b < 0.1f);
        blue = blue || (c.b > 0.9f && c.r < 0.1f);
    }
    CHECK(red && blue);
    CHECK(near(mesh_volume(m), low.volume(), 1e-3));  // still closed and wound outward

    CHECK(block.simplified(1.0).triangle_count() == block.triangle_count());
    CHECK(full.simplified(0).triangle_count() == full.triangle_count());
}

int main() {
    test_primitives();
    test_booleans();
    test_colors();
    test_smoothing();
    test_triangle_limit();
    test_simplified();
    if (failures) {
        std::fprintf(stderr, "%d geometry check(s) failed\n", failures);
        return 1;
    }
    std::puts("geometry: all checks passed");
    return 0;
}
