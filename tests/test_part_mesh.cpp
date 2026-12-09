// Checks the five part shape meshes are closed, face outwards and have the
// right volume and size rules.
#include <map>
#include <tuple>

#include "check.hpp"
#include "engine/render/part_mesh.hpp"

using namespace goblocks::render;

namespace {

using Key = std::tuple<long, long, long>;
Key key(Vec3 p) { return {std::lround(p.x * 1e4), std::lround(p.y * 1e4), std::lround(p.z * 1e4)}; }

void check_shape(PartShape shape, double expected_volume, double tolerance, const char* name) {
    const Mesh m = build_part_mesh(shape);
    std::fprintf(stderr, "%s: %zu vertices, %zu triangles\n", name, m.vertices.size(), m.indices.size() / 3);
    CHECK(!m.indices.empty() && m.indices.size() % 3 == 0);

    double volume = 0;
    std::map<std::pair<Key, Key>, int> edges;
    bool inside = true, normals_unit = true, faces_agree = true;
    for (const MeshVertex& v : m.vertices) {
        inside &= std::fabs(v.position.x) <= 0.5001f && std::fabs(v.position.y) <= 0.5001f &&
                  std::fabs(v.position.z) <= 0.5001f;
        normals_unit &= std::fabs(length(v.normal) - 1) < 1e-4f;
    }
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const MeshVertex &a = m.vertices[m.indices[i]], &b = m.vertices[m.indices[i + 1]],
                         &c = m.vertices[m.indices[i + 2]];
        // Divergence theorem: positive total only if triangles wind CCW outward.
        volume += dot(a.position, cross(b.position, c.position)) / 6.0;
        const Vec3 face = cross(b.position - a.position, c.position - a.position);
        faces_agree &= dot(face, a.normal + b.normal + c.normal) > 0;
        const Key k[3] = {key(a.position), key(b.position), key(c.position)};
        for (int e = 0; e < 3; ++e) ++edges[{k[e], k[(e + 1) % 3]}];
    }
    // Watertight: every edge is used once in each direction.
    bool closed = true;
    for (const auto& [edge, count] : edges) {
        const auto back = edges.find({edge.second, edge.first});
        closed &= count == 1 && back != edges.end() && back->second == 1;
    }
    CHECK(inside);
    CHECK(normals_unit);
    CHECK(faces_agree);
    CHECK(closed);
    CHECK_NEAR(volume, expected_volume, tolerance);
    if (std::fabs(volume - expected_volume) > tolerance) std::fprintf(stderr, "  volume %f\n", volume);
}

}  // namespace

int main() {
    check_shape(PartShape::Block, 1.0, 1e-5, "Block");
    check_shape(PartShape::Wedge, 0.5, 1e-5, "Wedge");
    check_shape(PartShape::CornerWedge, 1.0 / 3.0, 1e-5, "CornerWedge");
    check_shape(PartShape::Ball, kPi / 6, 0.02, "Ball");          // faceted sphere is a bit smaller
    check_shape(PartShape::Cylinder, kPi / 4, 0.01, "Cylinder");

    // Wedge: tall at the back (+Z), so the top edge has z = +0.5 only.
    for (const MeshVertex& v : build_part_mesh(PartShape::Wedge).vertices)
        if (v.position.y > 0.4f) CHECK(v.position.z > 0.4f);
    // CornerWedge: the only top vertex is the right front corner.
    for (const MeshVertex& v : build_part_mesh(PartShape::CornerWedge).vertices)
        if (v.position.y > 0.4f) CHECK(v.position.x > 0.4f && v.position.z < -0.4f);

    // Size rules for round shapes.
    const Vec3 ball = part_render_size(PartShape::Ball, {4, 1, 2});
    CHECK(ball.x == 1 && ball.y == 1 && ball.z == 1);
    const Vec3 cyl = part_render_size(PartShape::Cylinder, {6, 3, 2});
    CHECK(cyl.x == 6 && cyl.y == 2 && cyl.z == 2);
    const Vec3 block = part_render_size(PartShape::Block, {6, 3, 2});
    CHECK(block.x == 6 && block.y == 3 && block.z == 2);

    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
