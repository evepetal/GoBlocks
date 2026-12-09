// Tests for engine/modeling: Union, Intersect, Negate and Separate on
// instances, and the rules for what the result inherits.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../engine/geometry/cframe_math.hpp"
#include "../engine/modeling/solid_modeling.hpp"

using namespace goblocks;
using namespace goblocks::geometry;
using namespace goblocks::modeling;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

static bool near(double a, double b, double tol = 1e-3) { return std::abs(a - b) <= tol; }
static bool near(Vector3 a, Vector3 b) { return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z); }

static std::shared_ptr<Instance> block(Vector3 pos, Vector3 size, Color3 color = {0.5f, 0.5f, 0.5f}) {
    auto p = Instance::create("Part");
    p->set("CFrame", translation(pos));
    p->set("Size", size);
    p->set("Color", color);
    return p;
}

template <class T>
static T get(const Instance& i, const char* prop) {
    return std::get<T>(i.get(prop, Access::Engine));
}

static double volume(const Instance& part) {
    auto m = mesh_for(part);
    double v = 0;
    for (size_t t = 0; m && t < m->indices.size(); t += 3) {
        Vector3 a = m->positions[m->indices[t]], b = m->positions[m->indices[t + 1]],
                c = m->positions[m->indices[t + 2]];
        v += dot(a, cross(b, c)) / 6.0;
    }
    return v;
}

static void test_union() {
    auto a = block({0, 0, 0}, {2, 2, 2}, {1, 0, 0});
    auto b = block({1, 0, 0}, {2, 2, 2}, {0, 0, 1});
    a->set("Material", EnumValue{"Material", 288});  // Neon
    a->set("Anchored", true);
    auto r = union_parts({a.get(), b.get()});
    CHECK(r.result && r.error.empty() && r.main_part == a.get());
    const Instance& u = *r.result;
    CHECK(u.class_name() == "UnionOperation" && u.name() == "Union");
    CHECK(near(get<Vector3>(u, "Size"), {3, 2, 2}));
    CHECK(near(get<CFrame>(u, "CFrame").pos, {0.5f, 0, 0}));
    // Look and behaviour come from the main (first) part.
    CHECK(get<EnumValue>(u, "Material").value == 288 && get<bool>(u, "Anchored"));
    CHECK(get<Color3>(u, "Color").r == 1);
    CHECK(get<int64_t>(u, "TriangleCount") > 0);
    CHECK(near(volume(u), 12));
    CHECK(!u.parent());  // the caller parents it

    CHECK(!union_parts({a.get()}).result);
    auto folder = Instance::create("Folder");
    CHECK(union_parts({a.get(), folder.get()}).error.find("cannot be used") != std::string::npos);
}

static void test_rotated_main_part() {
    auto a = block({0, 0, 0}, {4, 1, 1});
    CFrame turned;  // 90 degrees about Y: right vector becomes -Z
    turned.rot = {0, 0, 1, 0, 1, 0, -1, 0, 0};
    a->set("CFrame", turned);
    auto b = block({0, 0, 0}, {1, 1, 1});
    auto r = union_parts({a.get(), b.get()});
    CHECK(r.result);
    CFrame cf = get<CFrame>(*r.result, "CFrame");
    for (int i = 0; i < 9; ++i) CHECK(near(cf.rot[i], turned.rot[i]));
    CHECK(near(get<Vector3>(*r.result, "Size"), {4, 1, 1}));  // measured along the main part's axes
}

static void test_negate_and_subtract() {
    auto a = block({0, 0, 0}, {4, 2, 2});
    auto hole = block({2, 0, 0}, {2, 4, 4}, {0, 1, 0});
    auto neg = negate(*hole);
    CHECK(neg.result && neg.result->class_name() == "NegateOperation");
    CHECK(neg.result->name() == hole->name());
    CHECK(near(get<CFrame>(*neg.result, "CFrame").pos, {2, 0, 0}));

    auto r = union_parts({neg.result.get(), a.get()});  // the main part is the first one not negated
    CHECK(r.result && r.main_part == a.get());
    CHECK(near(volume(*r.result), 12));  // x from -2 to 1 is left
    CHECK(near(get<Vector3>(*r.result, "Size"), {3, 2, 2}));
    CHECK(near(get<CFrame>(*r.result, "CFrame").pos, {-0.5f, 0, 0}));

    // Negating again gives the part back.
    auto back = negate(*neg.result);
    CHECK(back.result && back.result->class_name() == "Part");
    CHECK(near(get<CFrame>(*back.result, "CFrame").pos, {2, 0, 0}));
    CHECK(near(get<Vector3>(*back.result, "Size"), {2, 4, 4}));
    CHECK(get<Color3>(*back.result, "Color").g == 1);
}

static void test_intersect() {
    auto a = block({0, 0, 0}, {2, 2, 2});
    auto b = block({1, 0, 0}, {2, 2, 2});
    auto r = intersect_parts({a.get(), b.get()});
    CHECK(r.result && r.result->class_name() == "IntersectOperation");
    CHECK(near(volume(*r.result), 4));
    auto far = block({10, 0, 0}, {1, 1, 1});
    CHECK(!intersect_parts({a.get(), far.get()}).result);
}

static void test_separate_follows_moves() {
    auto a = block({0, 0, 0}, {2, 2, 2});
    auto b = block({2, 0, 0}, {2, 2, 2});
    auto u = union_parts({a.get(), b.get()}).result;
    CHECK(near(get<CFrame>(*u, "CFrame").pos, {1, 0, 0}));

    // Unchanged: parts come back where they were.
    auto same = separate(*u);
    CHECK(same.parts.size() == 2);
    CHECK(near(get<CFrame>(*same.parts[0], "CFrame").pos, {0, 0, 0}));
    CHECK(near(get<CFrame>(*same.parts[1], "CFrame").pos, {2, 0, 0}));

    // Moved 10 studs up and stretched to twice its length.
    u->set("CFrame", translation({1, 10, 0}));
    u->set("Size", Vector3{8, 2, 2});
    CHECK(near(volume(*u), 32));
    auto moved = separate(*u);
    CHECK(moved.parts.size() == 2);
    CHECK(near(get<CFrame>(*moved.parts[0], "CFrame").pos, {-1, 10, 0}));
    CHECK(near(get<CFrame>(*moved.parts[1], "CFrame").pos, {3, 10, 0}));
    CHECK(near(get<Vector3>(*moved.parts[1], "Size"), {4, 2, 2}));

    CHECK(!separate(*a).error.empty());
}

static void test_nesting_and_colors() {
    auto a = block({0, 0, 0}, {2, 2, 2}, {1, 0, 0});
    auto b = block({1, 0, 0}, {2, 2, 2}, {0, 0, 1});
    auto inner = union_parts({a.get(), b.get()}).result;
    auto c = block({0, 2, 0}, {2, 2, 2}, {0, 1, 0});
    auto outer = union_parts({inner.get(), c.get()}).result;
    CHECK(outer && near(volume(*outer), 20));

    auto mesh = mesh_for(*outer);
    bool red = false, blue = false, green = false;
    for (Color3 col : mesh->colors) {
        red |= col.r == 1;
        blue |= col.b == 1;
        green |= col.g == 1;
    }
    CHECK(red && blue && green);

    outer->set("UsePartColor", true);
    auto one_color = mesh_for(*outer);
    for (Color3 col : one_color->colors) CHECK(col.r == 1 && col.g == 0 && col.b == 0);

    // Separating the outer union gives back the inner union, still whole.
    auto parts = separate(*outer).parts;
    CHECK(parts.size() == 2 && parts[0]->class_name() == "UnionOperation");
    CHECK(near(volume(*parts[0]), 12));
    CHECK(get<int64_t>(*parts[0], "TriangleCount") > 0);

    // Copies keep their geometry; unrelated parts have none.
    outer->set_attribute("Health", 5.0);
    auto copy = outer->clone(Access::Engine);
    CHECK(operation_data(*copy) != nullptr);
    CHECK(std::get<double>(copy->get_attribute("Health")) == 5.0);
    CHECK(operation_data(*c) == nullptr);
}

static void test_invalid_numbers_refused() {
    // NaN and infinity come easily from scripts (a divide by zero). They must
    // give a normal error, never reach the geometry library.
    const float nan = std::nanf(""), inf = INFINITY;
    auto good = block({0, 0, 0}, {2, 2, 2});
    auto bad_pos = block({nan, 0, 0}, {2, 2, 2});
    auto bad_size = block({1, 0, 0}, {inf, 2, 2});
    auto bad_rot = block({1, 0, 0}, {2, 2, 2});
    CFrame cf = translation({1, 0, 0});
    cf.rot[4] = nan;
    bad_rot->set("CFrame", cf);
    for (auto* bad : {bad_pos.get(), bad_size.get(), bad_rot.get()}) {
        auto r = union_parts({good.get(), bad});
        CHECK(!r.result && r.error.find("invalid position or size") != std::string::npos);
        CHECK(!intersect_parts({good.get(), bad}).result);
        CHECK(!negate(*bad).result);
    }
    // An operation moved or resized to a non-finite value afterwards.
    auto other = block({1, 0, 0}, {2, 2, 2});
    auto u = union_parts({good.get(), other.get()}).result;
    u->set("Size", Vector3{nan, 2, 2});
    CHECK(!union_parts({u.get(), good.get()}).result);
    CHECK(!mesh_for(*u));
    CHECK(!mesh_for(*bad_size));
}

static void test_separate_rotated_source() {
    // A source turned 45 degrees about Y inside a union that is then
    // stretched to twice its width along X. A box cannot shear, so each axis
    // of the part stretches by how much its direction stretches: here both
    // of its horizontal axes by sqrt((4 + 1) / 2).
    auto a = block({0, 0, 0}, {4, 1, 4});
    auto b = block({0, 0, 0}, {2, 1, 2});
    const float h = std::sqrt(0.5f);
    CFrame turned;
    turned.rot = {h, 0, h, 0, 1, 0, -h, 0, h};
    b->set("CFrame", turned);
    auto u = union_parts({a.get(), b.get()}).result;
    CHECK(near(get<Vector3>(*u, "Size"), {4, 1, 4}));
    u->set("Size", Vector3{8, 1, 4});
    auto parts = separate(*u).parts;
    CHECK(parts.size() == 2);
    float stretch = std::sqrt(2.5f);
    CHECK(near(get<Vector3>(*parts[1], "Size"), {2 * stretch, 1, 2 * stretch}));
    CHECK(near(get<CFrame>(*parts[1], "CFrame").pos, {0, 0, 0}));
    for (int i = 0; i < 9; ++i) CHECK(near(get<CFrame>(*parts[1], "CFrame").rot[i], turned.rot[i]));
    CHECK(near(get<Vector3>(*parts[0], "Size"), {8, 1, 4}));  // lined up, so exact
}

static void test_smoothing_angle_property() {
    auto a = block({0, 0, 0}, {2, 2, 2});
    auto ball = Instance::create("Part");
    ball->set("Shape", EnumValue{"PartType", 0});
    ball->set("Size", Vector3{2, 2, 2});
    ball->set("CFrame", translation({1, 0, 0}));
    auto u = union_parts({a.get(), ball.get()}).result;
    size_t flat = mesh_for(*u)->vertex_count();
    u->set("SmoothingAngle", 45.0);
    size_t smooth = mesh_for(*u)->vertex_count();
    CHECK(smooth < flat);  // shared normals mean fewer split vertices
}

// An operation read from a file runs its boolean only when its shape is
// first needed (docs/design/0002-lazy-union-rebuild.md).
static void test_lazy_rebuild() {
    auto a = block({0, 0, 0}, {2, 2, 2});
    auto b = block({1, 0, 0}, {2, 2, 2});
    auto u = union_parts({a.get(), b.get()}).result;
    CHECK(u && operation_data(*u)->is_built());  // made in the editor: built at once
    if (!u) return;
    const CFrame cf = get<CFrame>(*u, "CFrame");
    const Vector3 size = get<Vector3>(*u, "Size");

    // Rebuilt from its sources, as opening a file does: nothing built yet.
    auto copy = Instance::create("UnionOperation");
    copy->set("CFrame", cf);
    copy->set("Size", size);
    RebuildResult r = rebuild_operation_data(*copy, operation_data(*u)->sources, size, cf);
    CHECK(r.error.empty() && r.data && !r.data->is_built());
    set_operation_data(*copy, r.data);

    // A union made from it, also read back lazily: asking the outer one for
    // its shape builds the inner one too.
    auto c = block({0, 3, 0}, {2, 2, 2});
    auto outer = union_parts({copy.get(), c.get()}).result;  // needs copy's solid now
    CHECK(outer && r.data->is_built());
    CHECK(near(volume(*copy), volume(*u)));
    if (!outer) return;
    auto lazy_inner = Instance::create("UnionOperation");
    lazy_inner->set("CFrame", cf);
    lazy_inner->set("Size", size);
    auto inner_data = rebuild_operation_data(*lazy_inner, operation_data(*u)->sources, size, cf).data;
    set_operation_data(*lazy_inner, inner_data);
    std::vector<std::shared_ptr<Instance>> outer_sources = {lazy_inner, c};
    auto lazy_outer = Instance::create("UnionOperation");
    const CFrame ocf = get<CFrame>(*outer, "CFrame");
    const Vector3 osize = get<Vector3>(*outer, "Size");
    lazy_outer->set("CFrame", ocf);
    lazy_outer->set("Size", osize);
    auto outer_data = rebuild_operation_data(*lazy_outer, outer_sources, osize, ocf).data;
    set_operation_data(*lazy_outer, outer_data);
    CHECK(!outer_data->is_built() && !inner_data->is_built());
    CHECK(near(volume(*lazy_outer), volume(*outer)));
    CHECK(outer_data->is_built() && inner_data->is_built() && outer_data->build_error().empty());

    // Usable parts whose boolean fails only later: a stand-in box, and the
    // reason in build_error().
    auto far_a = block({0, 0, 0}, {2, 2, 2});
    auto far_b = block({10, 0, 0}, {2, 2, 2});
    auto inter = Instance::create("IntersectOperation");
    inter->set("Size", Vector3{2, 3, 4});
    RebuildResult apart = rebuild_operation_data(*inter, {far_a, far_b}, {2, 3, 4}, CFrame{});
    CHECK(apart.error.empty() && !apart.data->is_built());
    set_operation_data(*inter, apart.data);
    CHECK(near(volume(*inter), 24));
    CHECK(apart.data->build_error().find("overlap") != std::string::npos);

    // Sources a damaged file can hold are refused straight away, unbuilt.
    auto folder = Instance::create("Folder");
    RebuildResult bad = rebuild_operation_data(*copy, {folder}, size, cf);
    CHECK(!bad.error.empty() && bad.data && bad.data->is_built());
    auto neg = Instance::create("NegateOperation");
    CHECK(!rebuild_operation_data(*neg, {a, b}, size, cf).error.empty());
}

// convex_pieces keeps splitting every piece that is still too concave, not
// only the one with the biggest overhang: a big block with a shallow dent
// (3% overhang, within the 5% limit) beside a small block with a deep notch
// (32%). The notched block must still come apart.
static void test_convex_pieces_relative_limit() {
    using geometry::Solid;
    using geometry::PartShape;
    auto at = [](float x, float y, float z) {
        CFrame c;
        c.pos = {x, y, z};
        return c;
    };
    Color3 white{1, 1, 1};
    std::vector<geometry::CombineInput> in = {
        {Solid::from_part(PartShape::Block, {20, 10, 20}, at(0, 0, 0), white), false},
        {Solid::from_part(PartShape::Block, {18, 0.4f, 18}, at(0, 4.8f, 0), white), true},  // shallow dent
        {Solid::from_part(PartShape::Block, {2, 2, 2}, at(15, 0, 0), white), false},
        {Solid::from_part(PartShape::Block, {0.8f, 1.6f, 3}, at(15, 0.2f, 0), white), true},  // deep notch
    };
    auto r = geometry::combine(geometry::Combine::Union, in);
    CHECK(r.solid.has_value());
    if (!r.solid) return;
    auto pieces = r.solid->convex_pieces(0.05, 16);
    // The notched block: every piece that lies in it (x > 12) must be
    // convex, so the notch splits it into at least two prongs.
    int small = 0;
    for (const auto& piece : pieces) {
        bool in_small = true;
        for (Vector3 p : piece) in_small = in_small && p.x > 12;
        small += in_small;
    }
    CHECK(small >= 2);
}

// --- Convex pieces of hollow shapes ---
//
// These check the pieces a second way, without their volumes: sample points
// are sorted into "in the solid" and "in the hollow" from the shape's own
// description (a block with a block or a cylinder taken out), and then
// looked up in the pieces' hulls. A point of the solid must be in a piece,
// or parts would fall through the union; a point of the hollow must be in
// none, or the hollow is blocked.

// One flat side of a convex hull: the hull is where dot(normal, p) <= offset.
struct HullSide {
    double nx, ny, nz, offset;
};

// The sides of the hull of `points`, by trying every three of them: they
// make a side when all the other points lie behind their plane. Slow, but
// plain, and the pieces here are small.
static std::vector<HullSide> hull_sides(const std::vector<Vector3>& points) {
    std::vector<HullSide> sides;
    const size_t n = points.size();
    auto at = [&](size_t i, int axis) { return double(axis == 0 ? points[i].x : axis == 1 ? points[i].y : points[i].z); };
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j)
            for (size_t k = j + 1; k < n; ++k) {
                double e1[3], e2[3];
                for (int a = 0; a < 3; ++a) {
                    e1[a] = at(j, a) - at(i, a);
                    e2[a] = at(k, a) - at(i, a);
                }
                double nx = e1[1] * e2[2] - e1[2] * e2[1], ny = e1[2] * e2[0] - e1[0] * e2[2],
                       nz = e1[0] * e2[1] - e1[1] * e2[0];
                double len = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (len < 1e-9) continue;  // the three are in a line
                nx /= len, ny /= len, nz /= len;
                double offset = nx * at(i, 0) + ny * at(i, 1) + nz * at(i, 2);
                double lowest = 0, highest = 0;
                for (size_t m = 0; m < n; ++m) {
                    double h = nx * at(m, 0) + ny * at(m, 1) + nz * at(m, 2) - offset;
                    lowest = std::min(lowest, h);
                    highest = std::max(highest, h);
                }
                if (highest <= 1e-4) sides.push_back({nx, ny, nz, offset});
                if (lowest >= -1e-4) sides.push_back({-nx, -ny, -nz, -offset});
            }
    return sides;
}

static bool in_a_piece(const std::vector<std::vector<HullSide>>& pieces, Vector3 p) {
    for (const auto& sides : pieces) {
        bool inside = !sides.empty();
        for (const HullSide& s : sides) inside = inside && s.nx * p.x + s.ny * p.y + s.nz * p.z <= s.offset;
        if (inside) return true;
    }
    return false;
}

// A solid made by taking `hole` out of `body`, with a way to tell where a
// point is: in the solid, in the hollow, or 0 for outside or too close to
// a surface to say.
struct HollowShape {
    const char* name;
    PartShape body_shape, hole_shape;
    Vector3 body_size, hole_size, hole_at;
    int (*where)(Vector3 p);  // +1 in the solid, -1 in the hollow, 0 neither
    size_t most_pieces;       // at Default
};
static const int kSolid = 1, kHollow = -1;

// How many sample points of each kind end up on the wrong side.
struct Wrong {
    int solid = 0, solid_missing = 0, hollow = 0, hollow_blocked = 0;
    size_t pieces = 0;
};

static Wrong check_hollow(const HollowShape& shape, const CFrame& turn, double concavity, int max_pieces) {
    Color3 white{1, 1, 1};
    std::vector<CombineInput> in = {
        {Solid::from_part(shape.body_shape, shape.body_size, turn, white), false},
        {Solid::from_part(shape.hole_shape, shape.hole_size, multiply(turn, translation(shape.hole_at)), white), true},
    };
    auto r = combine(Combine::Union, in);
    CHECK(r.solid.has_value());
    Wrong wrong;
    if (!r.solid) return wrong;
    std::vector<std::vector<HullSide>> pieces;
    for (const auto& piece : r.solid->convex_pieces(concavity, max_pieces)) pieces.push_back(hull_sides(piece));
    wrong.pieces = pieces.size();
    // A grid that stays 0.1 studs or more off every whole and half stud,
    // where the faces of these shapes are.
    for (float x = -5.9f; x < 6; x += 0.4f)
        for (float y = -5.9f; y < 6; y += 0.4f)
            for (float z = -5.9f; z < 6; z += 0.4f) {
                int where = shape.where({x, y, z});
                if (where == 0) continue;
                bool found = in_a_piece(pieces, to_world(turn, {x, y, z}));
                if (where == kSolid) {
                    ++wrong.solid;
                    wrong.solid_missing += !found;
                } else {
                    ++wrong.hollow;
                    wrong.hollow_blocked += found;
                }
            }
    return wrong;
}

static bool in_box(Vector3 p, Vector3 centre, Vector3 size) {
    return std::abs(p.x - centre.x) < size.x / 2 && std::abs(p.y - centre.y) < size.y / 2 &&
           std::abs(p.z - centre.z) < size.z / 2;
}

// A turn about a skew axis, so that no face lines up with an axis and the
// numbers are no longer round.
static CFrame skew_turn() {
    Vector3 axis = normalized({1, 2, 3});
    float angle = 0.6458f, c = std::cos(angle), s = std::sin(angle), t = 1 - c;
    CFrame turn;
    turn.rot = {t * axis.x * axis.x + c,          t * axis.x * axis.y - s * axis.z, t * axis.x * axis.z + s * axis.y,
                t * axis.x * axis.y + s * axis.z, t * axis.y * axis.y + c,          t * axis.y * axis.z - s * axis.x,
                t * axis.x * axis.z - s * axis.y, t * axis.y * axis.z + s * axis.x, t * axis.z * axis.z + c};
    turn.pos = {3, -2, 5};
    return turn;
}

// Hollows with flat faces come apart exactly: nothing of the solid is
// missing and nothing of the hollow is blocked, in a few pieces, whichever
// way the union is turned. Before, the first cut round a hole never looked
// better than no cut, so a frame, a cup and a hollow box stayed solid, and
// even a doorway kept half its opening blocked.
static void test_convex_pieces_flat_hollows() {
    const HollowShape shapes[] = {
        {"doorway", PartShape::Block, PartShape::Block, {10, 10, 2}, {4, 6, 4}, {0, -2, 0},
         [](Vector3 p) {
             if (!in_box(p, {0, 0, 0}, {10, 10, 2})) return 0;
             return in_box(p, {0, -2, 0}, {4, 6, 4}) ? kHollow : kSolid;
         },
         3},
        {"window frame", PartShape::Block, PartShape::Block, {8, 8, 1}, {6, 6, 2}, {0, 0, 0},
         [](Vector3 p) {
             if (!in_box(p, {0, 0, 0}, {8, 8, 1})) return 0;
             return in_box(p, {0, 0, 0}, {6, 6, 2}) ? kHollow : kSolid;
         },
         4},
        {"cup", PartShape::Block, PartShape::Block, {8, 8, 8}, {6, 8, 6}, {0, 1, 0},
         [](Vector3 p) {
             if (!in_box(p, {0, 0, 0}, {8, 8, 8})) return 0;
             return in_box(p, {0, 1, 0}, {6, 8, 6}) ? kHollow : kSolid;
         },
         5},
        {"sealed box", PartShape::Block, PartShape::Block, {8, 8, 8}, {6, 6, 6}, {0, 0, 0},
         [](Vector3 p) {
             if (!in_box(p, {0, 0, 0}, {8, 8, 8})) return 0;
             return in_box(p, {0, 0, 0}, {6, 6, 6}) ? kHollow : kSolid;
         },
         6},
    };
    for (const HollowShape& shape : shapes)
        for (const CFrame& turn : {CFrame{}, skew_turn()}) {
            Wrong wrong = check_hollow(shape, turn, 0.05, 16);
            bool ok = wrong.solid > 100 && wrong.hollow > 100 && wrong.solid_missing == 0 &&
                      wrong.hollow_blocked == 0 && wrong.pieces <= shape.most_pieces;
            if (!ok)
                std::fprintf(stderr, "%s: %zu pieces, %d of %d solid points missing, %d of %d hollow points blocked\n",
                             shape.name, wrong.pieces, wrong.solid_missing, wrong.solid, wrong.hollow_blocked,
                             wrong.hollow);
            CHECK(ok);
        }
}

// A round hole is only approximated: its wall is 32 flat facets, more than
// Default has pieces for. Default must still open most of it, and Precise
// all of it. The sample points keep clear of the wall (between the round
// hole meant and the facets that stand in for it).
static void test_convex_pieces_round_holes() {
    auto pipe = [](Vector3 p) {  // a cylinder along X, 6 long and 6 across, with a hole 4 across
        double r = std::sqrt(double(p.y) * p.y + double(p.z) * p.z);
        if (std::abs(p.x) > 2.9) return 0;
        return r < 1.9 ? kHollow : (r > 2.05 && r < 2.9 ? kSolid : 0);
    };
    auto holed_block = [](Vector3 p) {  // a block 4 thick with a hole 4 across, off its middle
        double r = std::sqrt(double(p.y - 1) * (p.y - 1) + double(p.z + 2) * (p.z + 2));
        if (!in_box(p, {0, 0, 0}, {4, 8, 10})) return 0;
        return r < 1.9 ? kHollow : (r > 2.05 ? kSolid : 0);
    };
    const HollowShape shapes[] = {
        {"pipe", PartShape::Cylinder, PartShape::Cylinder, {6, 6, 6}, {8, 4, 4}, {0, 0, 0}, pipe, 16},
        {"holed block", PartShape::Block, PartShape::Cylinder, {4, 8, 10}, {6, 4, 4}, {0, 1, -2}, holed_block, 16},
    };
    for (const HollowShape& shape : shapes)
        for (const CFrame& turn : {CFrame{}, skew_turn()}) {
            Wrong coarse = check_hollow(shape, turn, 0.05, 16);
            Wrong fine = check_hollow(shape, turn, 0.01, 64);
            bool ok = coarse.solid > 100 && coarse.hollow > 100 && coarse.solid_missing == 0 &&
                      coarse.hollow_blocked * 5 <= coarse.hollow && fine.solid_missing == 0 &&
                      fine.hollow_blocked == 0;
            if (!ok)
                std::fprintf(stderr, "%s: Default %d of %d solid missing, %d of %d hollow blocked; Precise %d missing, %d blocked\n",
                             shape.name, coarse.solid_missing, coarse.solid, coarse.hollow_blocked, coarse.hollow,
                             fine.solid_missing, fine.hollow_blocked);
            CHECK(ok);
        }
}

// Two bodies in one union that touch nowhere each get their own piece; one
// hull round both would block the space between them.
static void test_convex_pieces_separate_bodies() {
    Color3 white{1, 1, 1};
    std::vector<CombineInput> in = {
        {Solid::from_part(PartShape::Block, {2, 2, 2}, translation({0, 0, 0}), white), false},
        {Solid::from_part(PartShape::Block, {2, 2, 2}, translation({10, 0, 0}), white), false},
    };
    auto r = combine(Combine::Union, in);
    CHECK(r.solid.has_value());
    if (!r.solid) return;
    std::vector<std::vector<HullSide>> pieces;
    for (const auto& piece : r.solid->convex_pieces(0.05, 16)) pieces.push_back(hull_sides(piece));
    CHECK(pieces.size() == 2);
    CHECK(in_a_piece(pieces, {0.5f, 0.5f, 0.5f}));
    CHECK(in_a_piece(pieces, {10.5f, 0.5f, 0.5f}));
    CHECK(!in_a_piece(pieces, {5, 0, 0}));
}

int main() {
    test_convex_pieces_relative_limit();
    test_convex_pieces_flat_hollows();
    test_convex_pieces_round_holes();
    test_convex_pieces_separate_bodies();
    test_union();
    test_rotated_main_part();
    test_negate_and_subtract();
    test_intersect();
    test_separate_follows_moves();
    test_nesting_and_colors();
    test_smoothing_angle_property();
    test_invalid_numbers_refused();
    test_separate_rotated_source();
    test_lazy_rebuild();
    if (failures) {
        std::fprintf(stderr, "%d solid modeling check(s) failed\n", failures);
        return 1;
    }
    std::puts("solid modeling: all checks passed");
    return 0;
}
