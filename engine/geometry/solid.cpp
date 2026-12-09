// Solids and booleans, built on the Manifold library. The only file in
// GoBlocks that includes Manifold.
#include "solid.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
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
