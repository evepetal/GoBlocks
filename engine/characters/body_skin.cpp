// Building and bending the skins of Jointed body parts. See body_skin.hpp
// for what a skin is and skin_builder.hpp for the inputs.
#include "body_skin.hpp"

#include <algorithm>
#include <cmath>

#include "../core/error.hpp"
#include "../geometry/cframe_math.hpp"
#include "skin_builder.hpp"

namespace goblocks::characters {

using namespace geometry;

namespace {

// Rings are cut this far apart (at most) up the height of a part, so a
// bend near a joint has vertices to bend.
constexpr float kRingSpacing = 0.1f;
// How much of each corner of the outline is bevelled, as a share of the
// shorter half-side. Gives the bodies a softer, less boxy look.
constexpr float kBevel = 0.3f;
constexpr int kSides = 8;

Outline lerp(const Outline& a, const Outline& b, float t) {
    return {a.width + (b.width - a.width) * t, a.depth + (b.depth - a.depth) * t,
            a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t};
}

// The 8 corners of a bevelled rectangle at height y, going round the Y axis.
std::array<Vector3, kSides> corners(const Outline& o, float y) {
    const float a = o.width / 2, b = o.depth / 2;
    const float c = kBevel * std::min(a, b);
    const std::array<Vector3, kSides> local = {{
        {a, y, -b + c}, {a, y, b - c}, {a - c, y, b}, {-a + c, y, b},
        {-a, y, b - c}, {-a, y, -b + c}, {-a + c, y, -b}, {a - c, y, -b},
    }};
    std::array<Vector3, kSides> out;
    for (int i = 0; i < kSides; ++i) out[i] = local[i] + Vector3{o.x, 0, o.z};
    return out;
}

// Adds triangle (i, j, k), flipped if needed so it winds counter-clockwise
// seen from the side `outward` points to. Working the order out from the
// geometry is easier to check than keeping every corner list in the right
// order by hand.
void add_triangle(Mesh& m, uint32_t i, uint32_t j, uint32_t k, Vector3 outward) {
    const Vector3 n = cross(m.positions[j] - m.positions[i], m.positions[k] - m.positions[i]);
    if (dot(n, outward) < 0) std::swap(j, k);
    m.indices.insert(m.indices.end(), {i, j, k});
}

uint32_t add_vertex(Mesh& m, Vector3 p, Vector3 n) {
    m.positions.push_back(p);
    m.normals.push_back(n);
    // White, so the part's own Color shows, as with every other part mesh.
    m.colors.push_back({1, 1, 1});
    return static_cast<uint32_t>(m.positions.size() - 1);
}

// The tapered, bevelled prism of a body part, in the part's own space.
Mesh make_body_mesh(const SkinPart& part) {
    Mesh m;
    const float h = part.size.y;
    const int rings = std::max(1, static_cast<int>(std::ceil(h / kRingSpacing - 1e-4f)));
    std::vector<std::array<Vector3, kSides>> ring(rings + 1);
    for (int r = 0; r <= rings; ++r) {
        const float t = static_cast<float>(r) / rings;
        ring[r] = corners(lerp(part.top, part.bottom, t), h / 2 - h * t);
    }
    // Sides: each of the 8 faces gets its own vertices, so the edges stay
    // crisp. A face is flat even when tapered, because its top and bottom
    // edges are parallel, so one normal fits all of it.
    for (int s = 0; s < kSides; ++s) {
        const int s2 = (s + 1) % kSides;
        const Vector3 mid = (ring[0][s] + ring[0][s2]) * 0.5f;
        const Vector3 centre_top{part.top.x, h / 2, part.top.z};
        Vector3 outward = mid - centre_top;
        outward.y = 0;
        Vector3 n = normalized(cross(ring[rings][s] - ring[0][s], ring[0][s2] - ring[0][s]));
        if (dot(n, outward) < 0) n = n * -1.0f;
        std::vector<uint32_t> left, right;
        for (int r = 0; r <= rings; ++r) {
            left.push_back(add_vertex(m, ring[r][s], n));
            right.push_back(add_vertex(m, ring[r][s2], n));
        }
        for (int r = 0; r < rings; ++r) {
            add_triangle(m, left[r], left[r + 1], right[r + 1], n);
            add_triangle(m, left[r], right[r + 1], right[r], n);
        }
    }
    // Caps: a fan around the centre of the top and bottom outlines.
    for (int end = 0; end < 2; ++end) {
        const auto& c = end == 0 ? ring[0] : ring[rings];
        const Outline& o = end == 0 ? part.top : part.bottom;
        const Vector3 n{0, end == 0 ? 1.0f : -1.0f, 0};
        const uint32_t centre = add_vertex(m, {o.x, c[0].y, o.z}, n);
        uint32_t first = add_vertex(m, c[0], n), prev = first;
        for (int s = 1; s <= kSides; ++s) {
            const uint32_t cur = s == kSides ? first : add_vertex(m, c[s], n);
            add_triangle(m, centre, prev, cur, n);
            prev = cur;
        }
    }
    return m;
}

const SkinPart* find_part(const std::vector<SkinPart>& parts, const std::string& name) {
    for (const auto& p : parts)
        if (p.name == name) return &p;
    return nullptr;
}

// How hard the far side of `joint` pulls on rig-space point `p` of `owner`:
// 0.5 on the joint, falling to 0 at kBlendDistance from the joint plane.
// A point on part0's side also has to lie across from part1, so the middle
// of a torso does not follow a leg. That test fades too, over the same
// distance sideways beyond part1's X/Z extent: limbs taper, so the rings of
// an upper arm just above the elbow stick out a little past the forearm,
// and a hard cut-off would give them no pull at all (a crease one ring high
// instead of a smooth bend, and a jagged hem where the legs meet the hips).
float joint_pull(const SkinJoint& joint, const std::string& owner, const SkinPart& part1, Vector3 p) {
    const bool is_part1 = owner == joint.part1;
    // Distance from the joint plane, positive going into the owner part.
    const float s = dot(p - joint.pivot, joint.axis) * (is_part1 ? 1.0f : -1.0f);
    const float along = std::max(s, 0.0f) / kBlendDistance;
    float sideways = 0;
    if (!is_part1) {
        const Vector3 d = p - part1.rest.pos;
        const float outside = std::max({0.0f, std::fabs(d.x) - part1.size.x / 2,
                                        std::fabs(d.z) - part1.size.z / 2});
        sideways = outside / kBlendDistance;
    }
    const float pull = 0.5f * (1 - along) * (1 - sideways);
    return along >= 1 || sideways >= 1 ? 0 : pull;
}

template <class T>
T get_or(const Instance& inst, const char* prop, T fallback) {
    const Value v = inst.get(prop, Access::Engine);
    if (const T* t = std::get_if<T>(&v)) return *t;
    return fallback;
}

}  // namespace

std::shared_ptr<const BodySkin> build_body_skin(const SkinPart& owner,
                                                const std::vector<SkinPart>& parts,
                                                const std::vector<SkinJoint>& joints) {
    auto skin = std::make_shared<BodySkin>();
    skin->mesh = make_body_mesh(owner);
    skin->bones.push_back(owner.name);
    skin->bone_rest.push_back(owner.rest);

    // The joints this part takes part in, and the bone index of the part on
    // their other side.
    struct Near {
        const SkinJoint* joint;
        const SkinPart* part1;
        uint8_t bone;
    };
    std::vector<Near> near;
    for (const auto& j : joints) {
        // The sideways test in joint_pull works in the X/Z plane, which is
        // only "across the joint" when the joint axis is vertical.
        if (std::fabs(j.axis.x) > 1e-6f || std::fabs(j.axis.z) > 1e-6f || std::fabs(std::fabs(j.axis.y) - 1) > 1e-6f)
            throw Error{"body skin joint " + j.part0 + "/" + j.part1 + " must have a +Y or -Y axis"};
        if (j.part0 != owner.name && j.part1 != owner.name) continue;
        const std::string& other = j.part0 == owner.name ? j.part1 : j.part0;
        const SkinPart* other_part = find_part(parts, other);
        const SkinPart* part1 = find_part(parts, j.part1);
        if (!other_part || !part1) continue;
        skin->bones.push_back(other);
        skin->bone_rest.push_back(other_part->rest);
        near.push_back({&j, part1, static_cast<uint8_t>(skin->bones.size() - 1)});
    }

    skin->influences.resize(skin->mesh.vertex_count());
    for (size_t v = 0; v < skin->mesh.vertex_count(); ++v) {
        const Vector3 p = to_world(owner.rest, skin->mesh.positions[v]);
        std::vector<Influence> pulls;
        for (const auto& n : near) {
            const float w = joint_pull(*n.joint, owner.name, *n.part1, p);
            if (w > 0) pulls.push_back({n.bone, w});
        }
        // Keep the strongest; the owner always keeps a slot.
        std::sort(pulls.begin(), pulls.end(),
                  [](const Influence& a, const Influence& b) { return a.weight > b.weight; });
        if (pulls.size() > kMaxInfluences - 1) pulls.resize(kMaxInfluences - 1);
        // Where two joints are close, scale their pulls so the owner always
        // keeps at least half the vertex.
        float total = 0;
        for (const auto& i : pulls) total += i.weight;
        if (total > 0.5f)
            for (auto& i : pulls) i.weight *= 0.5f / total;
        total = 0;
        for (const auto& i : pulls) total += i.weight;
        auto& slots = skin->influences[v];
        slots[0] = {0, 1 - total};
        for (size_t i = 0; i < pulls.size(); ++i) slots[i + 1] = pulls[i];
    }
    return skin;
}

const BodySkin* find_body_skin(const Instance& part) {
    return dynamic_cast<const BodySkin*>(part.engine_data().get());
}

geometry::Mesh deform(const BodySkin& skin, const Instance& part, const Instance& rig) {
    // For each bone, the move that takes a point of the owner's rest mesh to
    // where that bone now carries it, seen from the owner's current frame:
    //   inverse(owner now) * bone now * inverse(bone rest) * owner rest
    const CFrame owner_now = get_or<CFrame>(part, "CFrame", CFrame{});
    const CFrame owner_rest = skin.bone_rest[0];
    std::vector<CFrame> moves(skin.bones.size());
    for (size_t b = 0; b < skin.bones.size(); ++b) {
        const Instance* bone = b == 0 ? &part : rig.find_first_child(skin.bones[b]);
        if (!bone) continue;  // missing: identity, so the vertex stays with the owner
        const CFrame bone_now = get_or<CFrame>(*bone, "CFrame", CFrame{});
        moves[b] = multiply(multiply(inverse(owner_now), bone_now),
                            multiply(inverse(skin.bone_rest[b]), owner_rest));
    }

    geometry::Mesh out = skin.mesh;
    for (size_t v = 0; v < out.vertex_count(); ++v) {
        Vector3 p{}, n{};
        for (const Influence& i : skin.influences[v]) {
            if (i.weight == 0) continue;
            p = p + to_world(moves[i.bone], skin.mesh.positions[v]) * i.weight;
            n = n + rotate(moves[i.bone], skin.mesh.normals[v]) * i.weight;
        }
        out.positions[v] = p;
        out.normals[v] = normalized(n);
    }
    return out;
}

}  // namespace goblocks::characters
