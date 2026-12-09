// Builds the meshes and hull points of the built-in part shapes.
#include "primitives.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "cframe_math.hpp"

namespace goblocks::geometry {
namespace {

// Adds a triangle, flipping it if needed so it winds counter-clockwise
// around the vertices' normals. Builders then only have to list corners.
void push_triangle(Mesh& m, uint32_t a, uint32_t b, uint32_t c) {
    Vector3 face = cross(m.positions[b] - m.positions[a], m.positions[c] - m.positions[a]);
    Vector3 want = m.normals[a] + m.normals[b] + m.normals[c];
    if (dot(face, want) < 0) std::swap(b, c);
    m.indices.insert(m.indices.end(), {a, b, c});
}

uint32_t push_vertex(Mesh& m, Vector3 p, Vector3 n, Color3 color) {
    m.positions.push_back(p);
    m.normals.push_back(n);
    m.colors.push_back(color);
    return static_cast<uint32_t>(m.positions.size() - 1);
}

// A flat convex polygon with its own copy of each corner (hard edges). The
// outward normal is worked out from the shape's centre, which every convex
// shape has inside it.
void add_flat_face(Mesh& m, const std::vector<Vector3>& pts, Vector3 shape_centre, Color3 color) {
    Vector3 n = normalized(cross(pts[1] - pts[0], pts[2] - pts[0]));
    Vector3 face_centre{};
    for (Vector3 p : pts) face_centre = face_centre + p * (1.0f / pts.size());
    if (dot(n, face_centre - shape_centre) < 0) n = n * -1.0f;
    uint32_t first = static_cast<uint32_t>(m.positions.size());
    for (Vector3 p : pts) push_vertex(m, p, n, color);
    for (uint32_t i = 1; i + 1 < pts.size(); ++i) push_triangle(m, first, first + i, first + i + 1);
}

Vector3 centre_of(const std::vector<Vector3>& pts) {
    Vector3 c{};
    for (Vector3 p : pts) c = c + p * (1.0f / pts.size());
    return c;
}

float round_radius(PartShape shape, Vector3 size) {
    if (shape == PartShape::Cylinder) return std::min(size.y, size.z) * 0.5f;
    return std::min({size.x, size.y, size.z}) * 0.5f;
}

// Point on the cylinder's circle (in the YZ plane) for segment k.
Vector3 circle_dir(int k) {
    double a = 2 * std::numbers::pi * k / kRoundSegments;
    return {0, static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
}

// Point on the unit sphere for ring i (0 = top pole) and segment j.
Vector3 sphere_dir(int i, int j) {
    double phi = std::numbers::pi * i / kBallRings;
    double theta = 2 * std::numbers::pi * j / kRoundSegments;
    return {static_cast<float>(std::sin(phi) * std::cos(theta)), static_cast<float>(std::cos(phi)),
            static_cast<float>(std::sin(phi) * std::sin(theta))};
}

}  // namespace

std::vector<Vector3> part_hull_points(PartShape shape, Vector3 size) {
    const float x = size.x * 0.5f, y = size.y * 0.5f, z = size.z * 0.5f;
    switch (shape) {
    case PartShape::Block:
        return {{-x, -y, -z}, {x, -y, -z}, {-x, y, -z}, {x, y, -z},
                {-x, -y, z},  {x, -y, z},  {-x, y, z},  {x, y, z}};
    case PartShape::Wedge:
        return {{-x, -y, -z}, {x, -y, -z}, {-x, -y, z}, {x, -y, z}, {-x, y, z}, {x, y, z}};
    case PartShape::CornerWedge:
        return {{-x, -y, -z}, {x, -y, -z}, {-x, -y, z}, {x, -y, z}, {x, y, -z}};
    case PartShape::Cylinder: {
        float r = round_radius(shape, size);
        std::vector<Vector3> pts;
        for (int k = 0; k < kRoundSegments; ++k) {
            Vector3 d = circle_dir(k) * r;
            pts.push_back({-x, d.y, d.z});
            pts.push_back({x, d.y, d.z});
        }
        return pts;
    }
    case PartShape::Ball: {
        float r = round_radius(shape, size);
        std::vector<Vector3> pts{{0, r, 0}, {0, -r, 0}};
        for (int i = 1; i < kBallRings; ++i)
            for (int j = 0; j < kRoundSegments; ++j) pts.push_back(sphere_dir(i, j) * r);
        return pts;
    }
    }
    return {};
}

Mesh make_part_mesh(PartShape shape, Vector3 size, Color3 color) {
    Mesh m;
    const float x = size.x * 0.5f, y = size.y * 0.5f, z = size.z * 0.5f;
    const Vector3 centre{};
    switch (shape) {
    case PartShape::Block:
        add_flat_face(m, {{x, -y, -z}, {x, y, -z}, {x, y, z}, {x, -y, z}}, centre, color);
        add_flat_face(m, {{-x, -y, -z}, {-x, y, -z}, {-x, y, z}, {-x, -y, z}}, centre, color);
        add_flat_face(m, {{-x, y, -z}, {x, y, -z}, {x, y, z}, {-x, y, z}}, centre, color);
        add_flat_face(m, {{-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z}}, centre, color);
        add_flat_face(m, {{-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z}}, centre, color);
        add_flat_face(m, {{-x, -y, -z}, {x, -y, -z}, {x, y, -z}, {-x, y, -z}}, centre, color);
        break;
    case PartShape::Wedge: {
        Vector3 c = centre_of(part_hull_points(shape, size));
        add_flat_face(m, {{-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z}}, c, color);  // bottom
        add_flat_face(m, {{-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z}}, c, color);      // back
        add_flat_face(m, {{-x, -y, -z}, {x, -y, -z}, {x, y, z}, {-x, y, z}}, c, color);    // slope
        add_flat_face(m, {{x, -y, -z}, {x, -y, z}, {x, y, z}}, c, color);
        add_flat_face(m, {{-x, -y, -z}, {-x, -y, z}, {-x, y, z}}, c, color);
        break;
    }
    case PartShape::CornerWedge: {
        Vector3 c = centre_of(part_hull_points(shape, size));
        Vector3 tip{x, y, -z};
        add_flat_face(m, {{-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z}}, c, color);  // bottom
        add_flat_face(m, {{x, -y, -z}, {x, -y, z}, tip}, c, color);    // right, upright
        add_flat_face(m, {{-x, -y, -z}, {x, -y, -z}, tip}, c, color);  // front, upright
        add_flat_face(m, {{-x, -y, -z}, {-x, -y, z}, tip}, c, color);  // left slope
        add_flat_face(m, {{-x, -y, z}, {x, -y, z}, tip}, c, color);    // back slope
        break;
    }
    case PartShape::Cylinder: {
        float r = round_radius(shape, size);
        std::vector<Vector3> left, right;
        for (int k = 0; k < kRoundSegments; ++k) {
            Vector3 d = circle_dir(k) * r;
            left.push_back({-x, d.y, d.z});
            right.push_back({x, d.y, d.z});
        }
        add_flat_face(m, left, centre, color);
        add_flat_face(m, right, centre, color);
        uint32_t first = static_cast<uint32_t>(m.positions.size());
        for (int k = 0; k <= kRoundSegments; ++k) {  // seam vertex repeated so k+1 always exists
            Vector3 n = circle_dir(k);
            push_vertex(m, {-x, n.y * r, n.z * r}, n, color);
            push_vertex(m, {x, n.y * r, n.z * r}, n, color);
        }
        for (uint32_t k = 0; k < kRoundSegments; ++k) {
            uint32_t a = first + 2 * k;
            push_triangle(m, a, a + 1, a + 3);
            push_triangle(m, a, a + 3, a + 2);
        }
        break;
    }
    case PartShape::Ball: {
        float r = round_radius(shape, size);
        const uint32_t row = kRoundSegments + 1;
        for (int i = 0; i <= kBallRings; ++i)
            for (int j = 0; j <= kRoundSegments; ++j) {
                Vector3 n = sphere_dir(i, j);
                push_vertex(m, n * r, n, color);
            }
        for (uint32_t i = 0; i < kBallRings; ++i)
            for (uint32_t j = 0; j < kRoundSegments; ++j) {
                uint32_t a = i * row + j, b = a + 1, c = a + row, d = c + 1;
                if (i != 0) push_triangle(m, a, b, d);               // the top ring's upper triangles are slivers
                if (i + 1 != kBallRings) push_triangle(m, a, d, c);  // and so are the bottom ring's lower ones
            }
        break;
    }
    }
    return m;
}

}  // namespace goblocks::geometry
