// Builds the unit meshes for the five part shapes. See part_mesh.hpp.
#include "part_mesh.hpp"

#include <algorithm>

namespace goblocks::render {

namespace {

// Collects flat-shaded faces. Triangles are re-ordered here to face along
// their normal, so the shape code below can list corners in any order.
struct Builder {
    Mesh mesh;
    Vec3 inside;  // any point strictly inside the shape, to tell out from in

    uint16_t vertex(Vec3 p, Vec3 n) {
        mesh.vertices.push_back({p, n});
        return uint16_t(mesh.vertices.size() - 1);
    }

    void triangle(uint16_t a, uint16_t b, uint16_t c) {
        const Vec3 pa = mesh.vertices[a].position, pb = mesh.vertices[b].position,
                   pc = mesh.vertices[c].position;
        const Vec3 n = mesh.vertices[a].normal + mesh.vertices[b].normal + mesh.vertices[c].normal;
        if (dot(cross(pb - pa, pc - pa), n) < 0) std::swap(b, c);
        mesh.indices.insert(mesh.indices.end(), {a, b, c});
    }

    // A flat convex polygon (3 or 4 corners, in order around the edge).
    void face(std::initializer_list<Vec3> corners) {
        const Vec3* p = corners.begin();
        Vec3 n = normalize(cross(p[1] - p[0], p[2] - p[0]));
        // Point the normal away from the inside point: every face of these
        // convex shapes faces outwards. (The box centre will not do: the
        // wedge slopes pass right through it.)
        if (dot(n, p[0] - inside) < 0) n = -n;
        uint16_t first = 0;
        for (size_t i = 0; i < corners.size(); ++i) {
            const uint16_t v = vertex(p[i], n);
            if (i == 0) first = v;
        }
        for (uint16_t i = 1; i + 1 < uint16_t(corners.size()); ++i)
            triangle(first, uint16_t(first + i), uint16_t(first + i + 1));
    }
};

constexpr float h = 0.5f;

Mesh block() {
    Builder b;
    b.face({{h, -h, -h}, {h, h, -h}, {h, h, h}, {h, -h, h}});        // right  +X
    b.face({{-h, -h, -h}, {-h, -h, h}, {-h, h, h}, {-h, h, -h}});    // left   -X
    b.face({{-h, h, -h}, {-h, h, h}, {h, h, h}, {h, h, -h}});        // top    +Y
    b.face({{-h, -h, -h}, {h, -h, -h}, {h, -h, h}, {-h, -h, h}});    // bottom -Y
    b.face({{-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h}});        // back   +Z
    b.face({{-h, -h, -h}, {-h, h, -h}, {h, h, -h}, {h, -h, -h}});    // front  -Z
    return b.mesh;
}

// Full height at the back (+Z), sloping down to the bottom front edge, so
// the slope faces forward and up.
Mesh wedge() {
    Builder b;
    b.inside = {0, -h / 3, h / 3};  // the centroid of the wedge
    b.face({{-h, -h, -h}, {h, -h, -h}, {h, -h, h}, {-h, -h, h}});    // bottom
    b.face({{-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h}});        // back
    b.face({{-h, -h, -h}, {h, -h, -h}, {h, h, h}, {-h, h, h}});      // slope
    b.face({{h, -h, -h}, {h, -h, h}, {h, h, h}});                    // right
    b.face({{-h, -h, -h}, {-h, -h, h}, {-h, h, h}});                 // left
    return b.mesh;
}

// A square pyramid whose tip sits above the right front corner: two upright
// triangular sides (right and front) and two slopes down to the left and
// back bottom edges.
Mesh corner_wedge() {
    Builder b;
    const Vec3 tip{h, h, -h};
    b.inside = {h / 4, -h / 2, -h / 4};  // a quarter of the way from the base centre to the tip
    b.face({{-h, -h, -h}, {h, -h, -h}, {h, -h, h}, {-h, -h, h}});    // bottom
    b.face({{h, -h, -h}, {h, -h, h}, tip});                          // right
    b.face({{-h, -h, -h}, {h, -h, -h}, tip});                        // front
    b.face({{h, -h, h}, {-h, -h, h}, tip});                          // back slope
    b.face({{-h, -h, h}, {-h, -h, -h}, tip});                        // left slope
    return b.mesh;
}

// Smooth-shaded: each vertex normal points straight out from the centre.
Mesh ball() {
    constexpr int rings = 16, segments = 32;
    Builder b;
    for (int r = 0; r <= rings; ++r) {
        const float lat = kPi * float(r) / rings;  // 0 at the top pole
        for (int s = 0; s <= segments; ++s) {
            const float lon = 2 * kPi * float(s) / segments;
            const Vec3 n{std::sin(lat) * std::cos(lon), std::cos(lat), std::sin(lat) * std::sin(lon)};
            b.vertex(n * h, n);
        }
    }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < segments; ++s) {
            const auto i0 = uint16_t(r * (segments + 1) + s), i1 = uint16_t(i0 + segments + 1);
            if (r != 0) b.triangle(i0, uint16_t(i0 + 1), i1);  // the pole rows are triangles
            if (r != rings - 1) b.triangle(uint16_t(i0 + 1), uint16_t(i1 + 1), i1);
        }
    return b.mesh;
}

// Runs along X: round side smooth-shaded, flat end caps.
Mesh cylinder() {
    constexpr int segments = 32;
    Builder b;
    auto ring = [](int s) {
        const float a = 2 * kPi * float(s) / segments;
        return Vec3{0, std::cos(a), std::sin(a)};
    };
    for (int s = 0; s <= segments; ++s) {
        const Vec3 n = ring(s);
        b.vertex(Vec3{-h, n.y * h, n.z * h}, n);
        b.vertex(Vec3{h, n.y * h, n.z * h}, n);
    }
    for (int s = 0; s < segments; ++s) {
        const auto i = uint16_t(s * 2);
        b.triangle(i, uint16_t(i + 1), uint16_t(i + 2));
        b.triangle(uint16_t(i + 1), uint16_t(i + 3), uint16_t(i + 2));
    }
    for (float x : {-h, h}) {
        const Vec3 n{x > 0 ? 1.0f : -1.0f, 0, 0};
        const uint16_t centre = b.vertex(Vec3{x, 0, 0}, n);
        for (int s = 0; s <= segments; ++s) {
            const Vec3 r = ring(s);
            b.vertex(Vec3{x, r.y * h, r.z * h}, n);
        }
        for (int s = 0; s < segments; ++s)
            b.triangle(centre, uint16_t(centre + 1 + s), uint16_t(centre + 2 + s));
    }
    return b.mesh;
}

}  // namespace

Mesh build_part_mesh(PartShape shape) {
    switch (shape) {
        case PartShape::Ball: return ball();
        case PartShape::Cylinder: return cylinder();
        case PartShape::Wedge: return wedge();
        case PartShape::CornerWedge: return corner_wedge();
        case PartShape::Block: break;
    }
    return block();
}

Vec3 part_render_size(PartShape shape, Vec3 size) {
    switch (shape) {
        case PartShape::Ball: {
            const float d = std::min({size.x, size.y, size.z});
            return {d, d, d};
        }
        case PartShape::Cylinder: {
            const float d = std::min(size.y, size.z);
            return {size.x, d, d};
        }
        default: return size;
    }
}

}  // namespace goblocks::render
