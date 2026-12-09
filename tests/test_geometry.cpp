// Tests for engine/geometry: part shapes, booleans, smoothing, colours and
// the triangle limit. Plain asserts, like the other tests.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>
#include <numbers>
#include <set>
#include <string>
#include <tuple>

#include "../engine/geometry/cframe_math.hpp"
#include "../engine/geometry/mesh_file.hpp"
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

// ---- Mesh files (OBJ, glTF) ----------------------------------------------

static std::string write_file(const std::string& name, const std::string& bytes) {
    const std::string path = (std::filesystem::temp_directory_path() / ("goblocks_test_" + name)).string();
    std::ofstream(path, std::ios::binary) << bytes;
    return path;
}

static std::string base64(const std::string& in) {
    static const char* digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < in.size(); i += 3) {
        uint32_t n = uint32_t(uint8_t(in[i])) << 16;
        if (i + 1 < in.size()) n |= uint32_t(uint8_t(in[i + 1])) << 8;
        if (i + 2 < in.size()) n |= uint32_t(uint8_t(in[i + 2]));
        out += digits[(n >> 18) & 63];
        out += digits[(n >> 12) & 63];
        out += i + 1 < in.size() ? digits[(n >> 6) & 63] : '=';
        out += i + 2 < in.size() ? digits[n & 63] : '=';
    }
    return out;
}

// One triangle (0,0,0) (1,0,0) (0,1,0) as 36 bytes of little-endian floats,
// facing +Z.
static std::string triangle_bytes() {
    const float v[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    return std::string(reinterpret_cast<const char*>(v), sizeof v);
}

// A glTF document with that triangle in one red node, moved by `node`
// (extra node JSON such as "translation":[...]), its buffer at `buffer`.
static std::string gltf_json(const std::string& node, const std::string& buffer) {
    return R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
           R"("nodes":[{"mesh":0)" + node + R"(}],)"
           R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],)"
           R"("materials":[{"pbrMetallicRoughness":{"baseColorFactor":[1,0,0,1]}}],)"
           R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
           R"("min":[0,0,0],"max":[1,1,0]}],)"
           R"("bufferViews":[{"buffer":0,"byteLength":36}],)"
           R"("buffers":[{)" + buffer + R"("byteLength":36}]})";
}

static void test_mesh_files() {
    std::string error;

    // OBJ: a quad (fanned into two triangles) with normals, vertex colours,
    // and corners counted back from the end.
    const std::string obj = write_file("quad.obj",
                                       "# a 2 by 4 quad\r\n"
                                       "v 0 0 0 1 0 0\r\nv 2 0 0 1 0 0\r\nv 2 4 0 1 0 0\r\nv 0 4 0 1 0 0\r\n"
                                       "vn 0 0 5\r\nvt 0 0\r\n"
                                       "f -4//1 -3//1 -2//1 -1//1\r\n");
    auto quad = load_mesh_file(obj, &error);
    CHECK(quad && error.empty());
    if (quad) {
        CHECK(quad->mesh.triangle_count() == 2);
        CHECK(near(quad->size.x, 2) && near(quad->size.y, 4) && near(quad->size.z, 0));
        CHECK(near(quad->mesh.positions[0].x, -1) && near(quad->mesh.positions[0].y, -2));  // centred
        CHECK(near(quad->mesh.normals[0].z, 1));  // unit length
        CHECK(quad->mesh.colors[0].r == 1 && quad->mesh.colors[0].g == 0);
        CHECK(mesh_volume(quad->mesh) == 0);  // flat
    }
    // Texture coordinates: OBJ counts v from the bottom, meshes from the top.
    auto mapped = load_mesh_file(write_file("mapped.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 0.25\n"
                                                          "f 1/1 2/2 3/3\n"), &error);
    CHECK(mapped && mapped->mesh.uvs.size() == 3);
    if (mapped && mapped->mesh.uvs.size() == 3)
        CHECK(near(mapped->mesh.uvs[0].y, 1) && near(mapped->mesh.uvs[1].x, 1) && near(mapped->mesh.uvs[2].y, 0.75f));
    CHECK(quad && quad->mesh.uvs.size() == quad->mesh.positions.size());  // (0, 0) where a file gives none
    // A closed OBJ without normals gets face normals and winds outward.
    auto tet = load_mesh_file(write_file("tet.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n"), &error);
    CHECK(tet && tet->mesh.triangle_count() == 4 && near(mesh_volume(tet->mesh), 1.0 / 6));
    CHECK(!load_mesh_file(write_file("bad.obj", "v 0 0 0\nf 1 2 3\n"), &error) && !error.empty());
    CHECK(!load_mesh_file(write_file("empty.obj", "# nothing\n"), &error));

    // glTF with an embedded buffer: the node's transform is applied, and
    // the material colour becomes the vertex colour.
    const std::string uri = R"("uri":"data:application/octet-stream;base64,)" + base64(triangle_bytes()) + R"(",)";
    auto moved = load_mesh_file(write_file("tri.gltf", gltf_json(R"(,"translation":[10,0,0],"scale":[2,3,1])", uri)), &error);
    CHECK(moved && error.empty());
    if (moved) {
        CHECK(moved->mesh.triangle_count() == 1);
        CHECK(near(moved->size.x, 2) && near(moved->size.y, 3));
        CHECK(near(moved->mesh.normals[0].z, 1));
        CHECK(moved->mesh.colors[0].r == 1 && moved->mesh.colors[0].g == 0);
    }
    // A mirroring node still faces the same way.
    auto mirrored = load_mesh_file(write_file("mirror.gltf", gltf_json(R"(,"scale":[-1,1,1])", uri)), &error);
    CHECK(mirrored && near(mirrored->mesh.normals[0].z, 1));
    if (mirrored) {
        const Mesh& m = mirrored->mesh;
        const Vector3 n = cross(m.positions[1] - m.positions[0], m.positions[2] - m.positions[0]);
        CHECK(n.z > 0);  // the winding agrees with the normal
    }

    // The same as binary .glb: a header, the JSON chunk, then the buffer.
    std::string json = gltf_json("", "");
    while (json.size() % 4) json += ' ';
    const std::string bin = triangle_bytes();
    auto u32 = [](uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
    const std::string glb = "glTF" + u32(2) + u32(uint32_t(12 + 8 + json.size() + 8 + bin.size())) +
                            u32(uint32_t(json.size())) + "JSON" + json + u32(uint32_t(bin.size())) + "BIN" +
                            std::string(1, '\0') + bin;
    auto binary = load_mesh_file(write_file("tri.glb", glb), &error);
    CHECK(binary && binary->mesh.triangle_count() == 1 && near(binary->size.x, 1));

    // Failures are sentences, not crashes.
    CHECK(!load_mesh_file(write_file("broken.gltf", "{\"asset\":"), &error) && !error.empty());
    CHECK(!load_mesh_file(write_file("cut.glb", glb.substr(0, 40)), &error));
    CHECK(!load_mesh_file("/no/such/file.obj", &error));
    CHECK(!load_mesh_file(obj + ".fbx", &error) && error.find(".obj") != std::string::npos);

    // Content ids: only local files.
    CHECK(mesh_file_path("rbxassetid://123").empty() && mesh_file_path("https://x/y.obj").empty());
    CHECK(mesh_file_path("file:///tmp/a.obj") == "/tmp/a.obj" && mesh_file_path("a.obj") == "a.obj");
    CHECK(find_mesh_file(obj) == find_mesh_file("file://" + obj));  // read once, shared
    CHECK(!find_mesh_file("rbxassetid://123"));
}

int main() {
    test_primitives();
    test_booleans();
    test_colors();
    test_smoothing();
    test_triangle_limit();
    test_simplified();
    test_mesh_files();
    if (failures) {
        std::fprintf(stderr, "%d geometry check(s) failed\n", failures);
        return 1;
    }
    std::puts("geometry: all checks passed");
    return 0;
}
