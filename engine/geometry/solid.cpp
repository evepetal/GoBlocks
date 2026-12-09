// Solids and booleans, built on the Manifold library. The only file in
// GoBlocks that includes Manifold.
#include "solid.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <tuple>

#include <manifold/manifold.h>

#include "cframe_math.hpp"

namespace goblocks::geometry {

// Each vertex carries three extra properties after its position: the face
// colour (r, g, b). Manifold keeps them through booleans and gives new cut
// faces the properties of the solid that made the cut, which is exactly the
// colour rule we want.
struct Solid::Impl {
    manifold::Manifold manifold;
    bool valid = true;  // false: built from non-finite numbers; manifold is empty
};

struct SolidAccess {
    static Solid make(manifold::Manifold m) {
        return Solid(std::make_shared<const Solid::Impl>(Solid::Impl{std::move(m), true}));
    }
    static Solid invalid() { return Solid(std::make_shared<const Solid::Impl>(Solid::Impl{{}, false})); }
    static bool valid(const Solid& s) { return s.impl_->valid; }
    static const manifold::Manifold& get(const Solid& s) { return s.impl_->manifold; }
};

namespace {

constexpr int kColorProps = 3;

manifold::mat3x4 to_matrix(const CFrame& c) {
    const auto& r = c.rot;
    return manifold::mat3x4({r[0], r[3], r[6]}, {r[1], r[4], r[7]}, {r[2], r[5], r[8]},
                            {c.pos.x, c.pos.y, c.pos.z});
}

manifold::Manifold painted(const manifold::Manifold& m, Color3 color) {
    return m.SetProperties(kColorProps, [color](double* prop, manifold::vec3, const double*) {
        prop[0] = color.r;
        prop[1] = color.g;
        prop[2] = color.b;
    });
}

std::string describe(manifold::Manifold::Error e) {
    using E = manifold::Manifold::Error;
    switch (e) {
    case E::NotManifold: return "a part's shape is not closed";
    case E::NonFiniteVertex: return "a part has an invalid position or size";
    case E::ResultTooLarge: return "the result is too large";
    default: return "the geometry library reported error " + std::to_string(static_cast<int>(e));
    }
}

CombineResult failure(std::string message) {
    CombineResult r;
    r.error = std::move(message);
    return r;
}

}  // namespace

bool is_finite(Vector3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool is_finite(const CFrame& c) {
    for (float r : c.rot)
        if (!std::isfinite(r)) return false;
    return is_finite(c.pos);
}

Solid Solid::from_part(PartShape shape, Vector3 size, const CFrame& cframe, Color3 color) {
    if (!is_finite(size) || !is_finite(cframe)) return SolidAccess::invalid();
    std::vector<manifold::vec3> pts;
    for (Vector3 p : part_hull_points(shape, size)) pts.push_back({p.x, p.y, p.z});
    // Every part shape is convex, so its hull is exactly the solid.
    manifold::Manifold m = manifold::Manifold::Hull(pts);
    return SolidAccess::make(painted(m, color).Transform(to_matrix(cframe)));
}

Solid Solid::transformed(const CFrame& cframe, Vector3 scale) const {
    if (!impl_->valid || !is_finite(cframe) || !is_finite(scale)) return SolidAccess::invalid();
    return SolidAccess::make(
        impl_->manifold.Scale({scale.x, scale.y, scale.z}).Transform(to_matrix(cframe)));
}

Solid Solid::recolored(Color3 color) const {
    if (!impl_->valid) return *this;
    return SolidAccess::make(painted(impl_->manifold, color)); }

Solid Solid::simplified(double tolerance) const {
    if (!impl_->valid || !(tolerance > 0)) return *this;
    return SolidAccess::make(impl_->manifold.Simplify(tolerance));
}

bool Solid::is_valid() const { return impl_->valid; }
bool Solid::is_empty() const { return impl_->manifold.IsEmpty(); }
double Solid::volume() const { return impl_->manifold.Volume(); }
int Solid::triangle_count() const { return static_cast<int>(impl_->manifold.NumTri()); }

Solid::Box Solid::bounds_in(const CFrame& frame) const {
    manifold::Box b = impl_->manifold.Transform(to_matrix(inverse(frame))).BoundingBox();
    if (is_empty()) return {};
    manifold::vec3 c = (b.min + b.max) * 0.5, s = b.max - b.min;
    return {{float(c.x), float(c.y), float(c.z)}, {float(s.x), float(s.y), float(s.z)}};
}

namespace {

// The points where a solid's surface really has a corner, once each.
//
// Not every vertex of the mesh is one. When a solid is cut along a plane
// that one of its own faces lies in (which is how convex_pieces cuts),
// Manifold can leave that face behind on the wrong side of the cut as flat
// geometry with no volume: a two-sided sheet, or triangles that fold back
// over each other inside one plane. The volume is still right, but those
// vertices stick out past the solid, and a hull built from them covers
// space the solid is not in.
//
// Around a vertex that is really on the surface, the triangles lying in one
// plane all face the same way, and their angles at the vertex add up to the
// face's angle there. Around a leftover vertex, every plane has triangles
// facing both ways whose angles cancel. So a vertex is kept when, in at
// least one plane, the angles around it (counted negative for triangles
// facing the other way) do not add up to nothing.
std::vector<manifold::vec3> corner_positions(const manifold::Manifold& m) {
    manifold::MeshGL64 gl = m.GetMeshGL64();
    const size_t vert_count = gl.NumVert();
    auto pos = [&](size_t v) {
        const double* p = &gl.vertProperties[size_t(v) * gl.numProp];
        return manifold::vec3(p[0], p[1], p[2]);
    };
    // Vertices split at colour seams repeat a position; the merge lists say
    // which are the same point, and the angles must be added up per point.
    std::vector<size_t> same_point(vert_count);
    for (size_t v = 0; v < vert_count; ++v) same_point[v] = v;
    for (size_t i = 0; i < gl.mergeFromVert.size(); ++i) same_point[gl.mergeFromVert[i]] = gl.mergeToVert[i];

    struct PlaneAngle {
        manifold::vec3 normal;  // of the first triangle seen in this plane
        double net = 0;         // angles facing along normal minus angles facing against it
        double total = 0;       // all of them
    };
    std::vector<std::vector<PlaneAngle>> planes_at(vert_count);
    for (size_t t = 0; t < gl.NumTri(); ++t) {
        const uint64_t* v = &gl.triVerts[3 * t];
        const manifold::vec3 p[3] = {pos(v[0]), pos(v[1]), pos(v[2])};
        manifold::vec3 n = manifold::la::cross(p[1] - p[0], p[2] - p[0]);
        const double twice_area = manifold::la::length(n);
        if (twice_area < 1e-12) continue;  // a triangle with no area has no angles to speak of
        n = n / twice_area;
        for (int k = 0; k < 3; ++k) {
            const manifold::vec3 e1 = p[(k + 1) % 3] - p[k], e2 = p[(k + 2) % 3] - p[k];
            const double angle = std::atan2(manifold::la::length(manifold::la::cross(e1, e2)), manifold::la::dot(e1, e2));
            PlaneAngle* plane = nullptr;
            double facing = 1;
            for (PlaneAngle& known : planes_at[same_point[v[k]]]) {
                const double d = manifold::la::dot(known.normal, n);
                if (std::abs(d) > 1 - 1e-6) {
                    plane = &known;
                    facing = d > 0 ? 1 : -1;
                    break;
                }
            }
            if (!plane) plane = &planes_at[same_point[v[k]]].emplace_back(PlaneAngle{n});
            plane->net += facing * angle;
            plane->total += angle;
        }
    }
    std::vector<manifold::vec3> out;
    for (size_t v = 0; v < vert_count; ++v) {
        bool on_surface = false;
        for (const PlaneAngle& plane : planes_at[v]) on_surface = on_surface || std::abs(plane.net) > 1e-5 * plane.total;
        if (on_surface) out.push_back(pos(v));
    }
    return out;
}

std::vector<Vector3> corner_points(const manifold::Manifold& m) {
    std::vector<Vector3> out;
    for (const manifold::vec3& p : corner_positions(m)) out.push_back({float(p.x), float(p.y), float(p.z)});
    return out;
}

// How much bigger a solid's hull is than the solid itself, in cubic studs.
// Zero (up to rounding) for a convex solid.
double hull_gap(const manifold::Manifold& m) {
    return std::max(0.0, manifold::Manifold::Hull(corner_positions(m)).Volume() - m.Volume());
}

struct Plane {
    manifold::vec3 normal;
    double offset;  // points p with dot(normal, p) == offset
};

// The planes of the solid's own faces that cut through it: the solid has
// material on both sides. On a convex solid there are none. These are the
// natural cuts: a union of boxes, or a box with a doorway cut out, comes
// apart into exact convex pieces along them.
std::vector<Plane> cutting_planes(const manifold::Manifold& m) {
    manifold::MeshGL64 gl = m.GetMeshGL64();
    auto pos = [&](size_t v) {
        const double* p = &gl.vertProperties[size_t(v) * gl.numProp];
        return manifold::vec3(p[0], p[1], p[2]);
    };
    manifold::Box box = m.BoundingBox();
    const double eps = 1e-4 * std::max(1e-6, manifold::la::length(box.max - box.min));

    // One entry per distinct plane: faces split into several triangles, and
    // the coplanar faces of different parts, share it.
    std::map<std::tuple<long, long, long, long>, Plane> unique;
    for (size_t t = 0; t < gl.NumTri(); ++t) {
        manifold::vec3 a = pos(gl.triVerts[3 * t]), b = pos(gl.triVerts[3 * t + 1]), c = pos(gl.triVerts[3 * t + 2]);
        manifold::vec3 n = manifold::la::cross(b - a, c - a);
        double len = manifold::la::length(n);
        if (len < 1e-12) continue;  // a sliver triangle has no reliable plane
        n = n / len;
        double d = manifold::la::dot(n, a);
        // A plane and its mirror (both faces of a thin slot) are the same
        // cut; keep one sign so they share an entry.
        if (n.x < 0 || (n.x == 0 && (n.y < 0 || (n.y == 0 && n.z < 0)))) {
            n = -n;
            d = -d;
        }
        auto q = [](double x, double s) { return std::lround(x * s); };
        unique.try_emplace({q(n.x, 1e4), q(n.y, 1e4), q(n.z, 1e4), q(d, 1e3)}, Plane{n, d});
    }
    // Only real corners count as material (see corner_positions).
    const std::vector<manifold::vec3> corners = corner_positions(m);
    std::vector<Plane> out;
    for (const auto& [key, plane] : unique) {
        double lo = 0, hi = 0;
        for (const manifold::vec3& corner : corners) {
            double s = manifold::la::dot(plane.normal, corner) - plane.offset;
            lo = std::min(lo, s);
            hi = std::max(hi, s);
        }
        if (lo < -eps && hi > eps) out.push_back(plane);
    }
    return out;
}

}  // namespace

std::vector<Vector3> Solid::points() const {
    if (!impl_->valid) return {};
    return corner_points(impl_->manifold);
}

namespace {

// A closed surface's volume, and its volume times its centre of mass, from
// the signed volumes of the tetrahedra between the origin and each triangle.
struct VolumeMoment {
    double volume = 0;
    manifold::vec3 moment{0, 0, 0};
};

VolumeMoment volume_moment(const manifold::Manifold& m) {
    manifold::MeshGL64 gl = m.GetMeshGL64();
    auto pos = [&](size_t v) {
        const double* p = &gl.vertProperties[size_t(v) * gl.numProp];
        return manifold::vec3(p[0], p[1], p[2]);
    };
    VolumeMoment out;
    for (size_t t = 0; t < gl.NumTri(); ++t) {
        manifold::vec3 a = pos(gl.triVerts[3 * t]), b = pos(gl.triVerts[3 * t + 1]), c = pos(gl.triVerts[3 * t + 2]);
        double tetra = manifold::la::dot(a, manifold::la::cross(b, c)) / 6;
        out.volume += tetra;
        out.moment = out.moment + (a + b + c) * (tetra / 4);
    }
    return out;
}

// Three planes through the middle of the space a piece's hull covers and
// the piece does not, one across each axis. The overhang is the hull with
// the piece taken out, so its centre comes from the two centres of mass.
std::vector<Plane> planes_through_overhang(const manifold::Manifold& m) {
    VolumeMoment hull = volume_moment(manifold::Manifold::Hull(corner_positions(m)));
    VolumeMoment solid = volume_moment(m);
    double overhang = hull.volume - solid.volume;
    if (overhang <= 1e-9 * hull.volume) return {};
    manifold::vec3 centre = (hull.moment - solid.moment) / overhang;
    return {Plane{{1, 0, 0}, centre.x}, Plane{{0, 1, 0}, centre.y}, Plane{{0, 0, 1}, centre.z}};
}

// The area of the flat section a plane cuts through a solid.
//
// Each triangle the plane passes through crosses it in one line segment, and
// the segments together are the outline of the section. For a flat region,
// area = 1/2 * sum over its outline of (position . outward direction) *
// length (the divergence theorem, as position has divergence 2). The outward
// direction of a segment is its triangle's normal laid flat in the plane.
double section_area(const manifold::MeshGL64& gl, const Plane& plane) {
    auto pos = [&](size_t v) {
        const double* p = &gl.vertProperties[v * gl.numProp];
        return manifold::vec3(p[0], p[1], p[2]);
    };
    double twice_area = 0;
    for (size_t t = 0; t < gl.NumTri(); ++t) {
        manifold::vec3 corner[3];
        double height[3];
        for (int k = 0; k < 3; ++k) {
            corner[k] = pos(gl.triVerts[3 * t + k]);
            height[k] = manifold::la::dot(plane.normal, corner[k]) - plane.offset;
        }
        // The two edges that cross the plane, if any, and where.
        manifold::vec3 crossing[2];
        int crossings = 0;
        for (int k = 0; k < 3; ++k) {
            double h0 = height[k], h1 = height[(k + 1) % 3];
            if ((h0 >= 0) == (h1 >= 0)) continue;
            crossing[crossings++] = corner[k] + (corner[(k + 1) % 3] - corner[k]) * (h0 / (h0 - h1));
        }
        if (crossings != 2) continue;
        manifold::vec3 normal = manifold::la::cross(corner[1] - corner[0], corner[2] - corner[0]);
        manifold::vec3 outward = normal - plane.normal * manifold::la::dot(normal, plane.normal);
        double flat_length = manifold::la::length(outward);
        if (flat_length < 1e-300) continue;
        manifold::vec3 middle = (crossing[0] + crossing[1]) * 0.5;
        twice_area += manifold::la::dot(middle, outward / flat_length) * manifold::la::length(crossing[1] - crossing[0]);
    }
    return twice_area / 2;
}

// How much of a solid a cut along `plane` has to go through: the area where
// the two halves meet. Right at a face plane the section jumps (the face
// itself is solid on one side only), so it is taken just to either side and
// the smaller one counts: the halves touch only where both sides are solid.
double cut_area(const manifold::MeshGL64& gl, const Plane& plane, double nudge) {
    return std::min(section_area(gl, Plane{plane.normal, plane.offset - nudge}),
                    section_area(gl, Plane{plane.normal, plane.offset + nudge}));
}

// One piece of a solid on its way to being split into convex pieces.
struct Piece {
    manifold::Manifold m;
    double volume;
    double gap;         // how much its hull overhangs it, see hull_gap
    bool done = false;  // convex enough, or no plane left to cut it with
};

Piece make_piece(manifold::Manifold m) {
    double volume = m.Volume(), gap = hull_gap(m);
    return Piece{std::move(m), volume, gap};
}

// Adds the separate bodies of `m` to `out`, each as a piece of its own.
// A cut can leave a piece in several bodies that touch nowhere: cut a
// square with a round hole along one side of the hole and the two corners
// beyond it come away as two bodies. One hull round both would fill the
// space between them, so each gets its own.
//
// A sealed cavity is a separate surface too, with a negative volume. It
// belongs to the body round it, and telling which body that is takes more
// than this needs, so a solid with a cavity stays in one piece here and
// leaves the splitting to the planes.
void add_bodies(const manifold::Manifold& m, std::vector<Piece>& out) {
    std::vector<manifold::Manifold> bodies = m.Decompose();
    double tiny = 1e-9 * std::abs(m.Volume());
    size_t real = 0;
    bool cavity = false;
    for (const manifold::Manifold& body : bodies) {
        double volume = body.Volume();
        if (volume < -tiny) cavity = true;
        if (volume > tiny) ++real;
    }
    if (cavity || real <= 1) {
        out.push_back(make_piece(m));
        return;
    }
    // Bodies with no volume are the flat leftovers of a cut; see corner_positions.
    for (manifold::Manifold& body : bodies)
        if (body.Volume() > tiny) out.push_back(make_piece(std::move(body)));
}

}  // namespace

// Greedy splitting, a small cousin of hierarchical convex decomposition:
//   1. Start with the solid, one piece for each separate body.
//   2. Take the piece whose hull overhangs it the most (hull_gap) among
//      those not done. If that overhang is within `concavity` of its hull,
//      mark it done and take the next. Stop when every piece is done.
//   3. Try each plane of its own faces that cuts through it (about
//      kMaxTries of them, spread evenly when there are more), and keep the
//      cut that leaves the least overhang in total. If no plane cuts
//      through it, the piece is done as it is.
//   4. Repeat from 2 until max_pieces.
// Cuts along face planes make the pieces exact for flat-faced solids
// (blocks, wedges and their unions and cut-outs). Curved surfaces are
// already flat facets here, and are convex on their own, so they only
// need cuts where they meet other shapes.
//
// Step 3 takes the best cut even when it removes no overhang at all. A cut
// never adds any (each half's hull lies inside the old hull, on its own
// side of the plane), but around a hole the first cuts do not remove any
// either: cut one bar off a window frame and the three bars left still
// have the whole opening inside their hull. Only a later cut frees it, so
// stopping at the first cut that does not pay would leave every frame,
// pipe and hollow box solid. Face-plane cuts cannot go on for ever: a
// piece that none of its face planes cuts through is convex.
//
// What is still approximate: round holes and the insides of balls and
// domes. They are opened up as far as max_pieces goes, so some of the
// hollow near its wall stays filled in, more at Default than at Precise.
std::vector<std::vector<Vector3>> Solid::convex_pieces(double concavity, int max_pieces) const {
    if (!impl_->valid || impl_->manifold.IsEmpty()) return {};
    constexpr size_t kMaxTries = 32;
    size_t most = static_cast<size_t>(std::max(1, max_pieces));
    std::vector<Piece> pieces;
    add_bodies(impl_->manifold, pieces);
    if (pieces.size() > most) pieces = {make_piece(impl_->manifold)};

    while (pieces.size() < most) {
        Piece* worst = nullptr;
        for (Piece& p : pieces)
            if (!p.done && (!worst || p.gap > worst->gap)) worst = &p;
        if (!worst) break;
        double hull_volume = worst->volume + worst->gap;
        // The test is relative, so a piece with a bigger overhang can pass
        // while a smaller one with a deep notch still fails: mark this one
        // done and look at the rest, rather than stopping here.
        if (worst->gap <= concavity * hull_volume) {
            worst->done = true;
            continue;
        }

        std::vector<Plane> planes = cutting_planes(worst->m);
        size_t cuts_left = most - pieces.size();
        bool too_many_planes = planes.size() > cuts_left;
        if (size_t stride = planes.size() / kMaxTries; stride > 1) {
            std::vector<Plane> sample;
            for (size_t i = 0; i < planes.size(); i += stride) sample.push_back(planes[i]);
            planes = std::move(sample);
        }
        // More face planes than cuts left means a curved hollow, like a
        // round hole or the inside of a ball. Its face planes only touch
        // the hollow, so each shaves a sliver off and leaves the rest
        // wrapped round it; there are not enough cuts to finish that way.
        // Planes through the middle of the hollow open it up at once.
        if (too_many_planes)
            for (const Plane& plane : planes_through_overhang(worst->m)) planes.push_back(plane);
        double tiny = 1e-9 * hull_volume;
        // Overhangs closer than this count as equal, so that rounding does
        // not pick between two cuts that free the same space.
        double same = 1e-7 * hull_volume;
        manifold::MeshGL64 mesh = worst->m.GetMeshGL64();
        manifold::Box box = worst->m.BoundingBox();
        double nudge = 1e-7 * manifold::la::length(box.max - box.min);
        std::vector<Piece> best;
        double best_gap = 0, best_effort = 0;
        for (const Plane& plane : planes) {
            auto [a, b] = worst->m.SplitByPlane(plane.normal, plane.offset);
            double smaller_half = std::min(a.Volume(), b.Volume());
            if (smaller_half <= tiny) continue;  // everything is on one side: not a cut
            std::vector<Piece> parts;
            add_bodies(a, parts);
            add_bodies(b, parts);
            // No room for every body: keep each half together.
            if (pieces.size() - 1 + parts.size() > most) parts = {make_piece(a), make_piece(b)};
            double gap = 0;
            for (const Piece& p : parts) gap += p.gap;
            // Less overhang wins. Between cuts that leave the same overhang
            // (around a hole, often all of them) the one that goes through
            // the least material for the volume it splits off wins. That
            // is a cut through the thin walls on both sides of a hole,
            // which opens the ring round it, rather than one across solid
            // material beside the hole or one that shaves off a sliver.
            double effort = cut_area(mesh, plane, nudge) / smaller_half;
            if (!best.empty() && (gap > best_gap + same || (gap > best_gap - same && effort >= best_effort))) continue;
            best_gap = gap;
            best_effort = effort;
            best = std::move(parts);
        }
        if (best.empty()) {
            worst->done = true;
            continue;
        }
        *worst = std::move(best[0]);
        for (size_t i = 1; i < best.size(); ++i) pieces.push_back(std::move(best[i]));
    }

    std::vector<std::vector<Vector3>> out;
    for (const Piece& p : pieces) out.push_back(corner_points(p.m));
    return out;
}

Mesh Solid::to_mesh(float smoothing_angle, std::optional<Color3> one_color) const {
    manifold::MeshGL gl = impl_->manifold.GetMeshGL();
    const uint32_t stride = gl.numProp;
    const size_t vert_count = gl.NumVert(), tri_count = gl.NumTri();

    // Manifold splits a vertex where its properties differ (a colour seam);
    // the merge lists say which split vertices are the same point. Smoothing
    // must look across those seams, so work with the merged ids.
    std::vector<uint32_t> same_point(vert_count);
    for (uint32_t v = 0; v < vert_count; ++v) same_point[v] = v;
    for (size_t i = 0; i < gl.mergeFromVert.size(); ++i) same_point[gl.mergeFromVert[i]] = gl.mergeToVert[i];

    auto position = [&](uint32_t v) {
        const float* p = &gl.vertProperties[size_t(v) * stride];
        return Vector3{p[0], p[1], p[2]};
    };
    auto color_of = [&](uint32_t v) {
        if (one_color) return *one_color;
        if (stride < 3 + kColorProps) return Color3{1, 1, 1};
        const float* p = &gl.vertProperties[size_t(v) * stride + 3];
        return Color3{p[0], p[1], p[2]};
    };

    // Shared normals are weighted by each face's angle at the corner, which
    // does not depend on how a flat face happened to be split into triangles.
    std::vector<Vector3> face_normal(tri_count);
    struct Corner { uint32_t tri; float angle; };
    std::vector<std::vector<Corner>> corners_at(vert_count);
    for (uint32_t t = 0; t < tri_count; ++t) {
        const uint32_t* v = &gl.triVerts[3 * t];
        Vector3 p[3] = {position(v[0]), position(v[1]), position(v[2])};
        face_normal[t] = normalized(cross(p[1] - p[0], p[2] - p[0]));
        for (int k = 0; k < 3; ++k) {
            Vector3 e1 = normalized(p[(k + 1) % 3] - p[k]), e2 = normalized(p[(k + 2) % 3] - p[k]);
            float angle = std::acos(std::clamp(dot(e1, e2), -1.0f, 1.0f));
            corners_at[same_point[v[k]]].push_back({t, angle});
        }
    }

    // A tiny tolerance so faces that are coplanar up to rounding count as
    // one flat surface even at a smoothing angle of 0.
    const float min_cos = static_cast<float>(
        std::cos(std::max(0.0f, smoothing_angle) * std::numbers::pi / 180.0)) - 1e-4f;

    Mesh out;
    using Key = std::tuple<uint32_t, int, int, int, int, int, int>;
    std::map<Key, uint32_t> seen;  // identical corners share one output vertex
    auto q = [](float f) { return static_cast<int>(std::lround(f * 1e4f)); };
    for (uint32_t t = 0; t < tri_count; ++t) {
        Vector3 own = face_normal[t];
        for (int corner = 0; corner < 3; ++corner) {
            uint32_t v = gl.triVerts[3 * t + corner];
            Vector3 n{};
            for (Corner c : corners_at[same_point[v]])
                if (dot(own, face_normal[c.tri]) >= min_cos) n = n + face_normal[c.tri] * c.angle;
            n = normalized(n);
            Color3 col = color_of(v);
            Key key{same_point[v], q(n.x), q(n.y), q(n.z), q(col.r), q(col.g), q(col.b)};
            auto [it, inserted] = seen.try_emplace(key, static_cast<uint32_t>(out.positions.size()));
            if (inserted) {
                out.positions.push_back(position(v));
                out.normals.push_back(n);
                out.colors.push_back(col);
            }
            out.indices.push_back(it->second);
        }
    }
    return out;
}

CombineResult combine(Combine op, const std::vector<CombineInput>& inputs, int triangle_limit) {
    std::vector<manifold::Manifold> positive, negative;
    for (const CombineInput& in : inputs) {
        if (!SolidAccess::valid(in.solid)) return failure("A part has an invalid position or size.");
        (in.negated ? negative : positive).push_back(SolidAccess::get(in.solid));
    }

    if (positive.empty()) return failure("At least one part must not be negated.");
    if (op == Combine::Intersect && positive.size() < 2)
        return failure("Intersect needs at least two parts that are not negated.");

    manifold::Manifold result = manifold::Manifold::BatchBoolean(
        positive, op == Combine::Union ? manifold::OpType::Add : manifold::OpType::Intersect);
    if (!negative.empty())
        result = result - manifold::Manifold::BatchBoolean(negative, manifold::OpType::Add);

    if (auto status = result.Status(); status != manifold::Manifold::Error::NoError)
        return failure("The operation failed: " + describe(status) + ".");
    if (result.IsEmpty())
        return failure(op == Combine::Intersect ? "The parts do not overlap, so there is nothing to keep."
                                                : "Nothing is left after subtracting the negated parts.");

    // Over the limit: merge nearly coplanar detail, a little more each pass,
    // starting at a size no one can see.
    bool simplified = false;
    if (static_cast<int>(result.NumTri()) > triangle_limit) {
        manifold::Box b = result.BoundingBox();
        double tolerance = linalg::length(b.max - b.min) * 1e-5;
        for (int pass = 0; pass < 16 && static_cast<int>(result.NumTri()) > triangle_limit; ++pass) {
            result = result.Simplify(tolerance);
            tolerance *= 2;
        }
        simplified = true;
        if (static_cast<int>(result.NumTri()) > triangle_limit)
            return failure("The result has " + std::to_string(result.NumTri()) +
                           " triangles, more than the limit of " + std::to_string(triangle_limit) +
                           ", even after simplifying.");
    }
    CombineResult ok;
    ok.solid = SolidAccess::make(std::move(result));
    ok.simplified = simplified;
    return ok;
}

}  // namespace goblocks::geometry
