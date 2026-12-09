// The camera's view volume as six planes, for culling: is a box in view,
// out of view, or across the edge?
#pragma once

#include <cmath>

#include "render_math.hpp"

namespace goblocks::render {

enum class Overlap { Outside, Crosses, Inside };

struct Frustum {
    // Each plane is (normal, d) with the normal pointing into the view
    // volume: a point p is inside when dot(normal, p) + d >= 0 for all six.
    struct Plane {
        Vec3 normal;
        float d = 0;
    };
    Plane planes[6];

    // Reads the planes straight out of a view-projection matrix (the
    // Gribb-Hartmann method). The matrix maps depth to 0..1, so the two
    // depth planes are row 2 alone and row 3 - row 2, rather than
    // row 3 + row 2 and row 3 - row 2 as with OpenGL's -1..1.
    //
    // Which of the two is the near plane depends on the matrix: the
    // camera's projection is reversed (near at depth 1, see
    // render_math.hpp) and the sun's shadow view is not. The volume between
    // them is the same either way, so culling needs to know no more.
    static Frustum from(const Mat4& vp) {
        auto row = [&](int r) { return Plane{{vp.at(r, 0), vp.at(r, 1), vp.at(r, 2)}, vp.at(r, 3)}; };
        auto add = [](Plane a, Plane b, float sign) {
            return Plane{{a.normal.x + sign * b.normal.x, a.normal.y + sign * b.normal.y,
                          a.normal.z + sign * b.normal.z},
                         a.d + sign * b.d};
        };
        const Plane x = row(0), y = row(1), z = row(2), w = row(3);
        Frustum f;
        f.planes[0] = add(w, x, 1);   // left
        f.planes[1] = add(w, x, -1);  // right
        f.planes[2] = add(w, y, 1);   // bottom
        f.planes[3] = add(w, y, -1);  // top
        f.planes[4] = z;              // depth 0: the camera's far plane, the sun's near
        f.planes[5] = add(w, z, -1);  // depth 1: the camera's near plane, the sun's far
        for (Plane& p : f.planes) {
            const float len = length(p.normal);
            if (len > 0) p = {p.normal * (1 / len), p.d / len};
        }
        return f;
    }

    // Where an axis-aligned box lies. Conservative: a box near a corner of
    // the frustum can be called Crosses while lying just outside, which
    // only costs drawing it; a box in view is never called Outside.
    Overlap test_box(Vec3 lo, Vec3 hi) const {
        bool crosses = false;
        for (const Plane& p : planes) {
            // The box corner furthest along the plane normal, and the nearest.
            const Vec3 far_corner{p.normal.x >= 0 ? hi.x : lo.x, p.normal.y >= 0 ? hi.y : lo.y,
                                  p.normal.z >= 0 ? hi.z : lo.z};
            const Vec3 near_corner{p.normal.x >= 0 ? lo.x : hi.x, p.normal.y >= 0 ? lo.y : hi.y,
                                   p.normal.z >= 0 ? lo.z : hi.z};
            if (dot(p.normal, far_corner) + p.d < 0) return Overlap::Outside;
            if (dot(p.normal, near_corner) + p.d < 0) crosses = true;
        }
        return crosses ? Overlap::Crosses : Overlap::Inside;
    }
};

}  // namespace goblocks::render
