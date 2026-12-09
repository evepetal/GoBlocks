// Closed solids and the boolean operations on them, for Union, Intersect and
// Negate. This header hides the Manifold library: nothing outside
// solid.cpp includes it, so it could be swapped without touching callers.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mesh.hpp"
#include "primitives.hpp"

namespace goblocks::geometry {

// Results above this many triangles are simplified until they fit, as the
// reference engine does; if they still do not fit, the operation fails.
inline constexpr int kTriangleLimit = 20000;

// A watertight solid with a colour on every face. Immutable and cheap to
// copy (the geometry is shared), so it can be kept with a union for later
// nesting and separating.
class Solid {
public:
    // A part shape of the given size placed at cframe, painted one colour.
    // A non-finite size or cframe (NaN or infinity, easy to make from a
    // script) gives an invalid solid instead of reaching Manifold, which does
    // not guard against them; combine refuses invalid inputs.
    static Solid from_part(PartShape shape, Vector3 size, const CFrame& cframe, Color3 color);

    // This solid scaled along its own axes, then moved by cframe. Used to put
    // a stored union back into the world at its current size and place.
    Solid transformed(const CFrame& cframe, Vector3 scale = {1, 1, 1}) const;
    Solid recolored(Color3 color) const;
    // This solid with detail smaller than tolerance studs merged away: edges
    // are collapsed wherever that moves the surface less than tolerance. The
    // result stays closed and keeps face colours. Used for the lower
    // RenderFidelity levels of far-away unions. 0 or less returns it as is.
    Solid simplified(double tolerance) const;

    bool is_valid() const;
    bool is_empty() const;
    double volume() const;
    int triangle_count() const;

    // Smallest box in frame's axes that holds the solid: its centre and size.
    struct Box { Vector3 centre, size; };
    Box bounds_in(const CFrame& frame) const;

    // The mesh to draw. Edges whose faces meet at less than smoothing_angle
    // degrees get shared (averaged) normals; sharper edges stay hard, so 0
    // gives flat faces everywhere. one_color replaces every face colour
    // (UsePartColor).
    Mesh to_mesh(float smoothing_angle, std::optional<Color3> one_color = std::nullopt) const;

    // Every corner point of the solid, once each. Their convex hull is the
    // solid's hull (CollisionFidelity Hull).
    std::vector<Vector3> points() const;

    // Splits the solid into convex pieces that fill it without overlapping,
    // for collision shapes (CollisionFidelity Default and
    // PreciseConvexDecomposition). Each piece comes back as its corner
    // points. See convex_pieces in solid.cpp for how the cuts are chosen.
    //   concavity   a piece is done once its hull is at most this fraction
    //               bigger than the piece (0.01 = 1%)
    //   max_pieces  stop splitting here
    // Hollows made of flat faces (a doorway, a window frame, a cup or a
    // sealed box) come apart exactly, in a handful of pieces. A piece can
    // stay concave, and then collides as its hull, when max_pieces is
    // reached first: that leaves part of a round hole or of the inside of
    // a ball filled in near its wall.
    std::vector<std::vector<Vector3>> convex_pieces(double concavity, int max_pieces) const;

    struct Impl;

private:
    explicit Solid(std::shared_ptr<const Impl> impl) : impl_(std::move(impl)) {}
    std::shared_ptr<const Impl> impl_;
    friend struct SolidAccess;
};

enum class Combine { Union, Intersect };

struct CombineInput {
    Solid solid;
    bool negated = false;  // subtracted from the result instead of combined
};

struct CombineResult {
    std::optional<Solid> solid;  // set on success
    std::string error;           // set on failure, written for the Output panel
    bool simplified = false;     // true if the triangle limit forced a simplification
};

// True when every component is a finite number.
bool is_finite(Vector3 v);
bool is_finite(const CFrame& c);

// Union adds every positive input; Intersect keeps only what all positive
// inputs share. Negated inputs are then subtracted in both cases. Cut faces
// take the colour of the negated input that cut them.
CombineResult combine(Combine op, const std::vector<CombineInput>& inputs,
                      int triangle_limit = kTriangleLimit);

}  // namespace goblocks::geometry
