#include "humanoid_controller.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "../geometry/cframe_math.hpp"
#include "humanoid_state.hpp"

namespace goblocks::characters {
namespace {

using namespace geometry;

constexpr float kTurnSpeed = 12.0f;       // radians per second, AutoRotate
constexpr float kAirAcceleration = 60.0f; // studs per second squared in the air
constexpr float kFloorSlack = 0.15f;      // how far under the feet still counts as standing

// States in which the Humanoid does not walk or jump: it lies, sits,
// stands on a platform, is dead, or a script handed it to physics.
bool moves_itself(HumanoidState s) {
    using S = HumanoidState;
    return s != S::Dead && s != S::Physics && s != S::PlatformStanding && s != S::Seated && s != S::Ragdoll &&
           s != S::FallingDown;
}

template <class T>
T read(const Instance& i, const char* prop) {
    return std::get<T>(i.get(prop, Access::Engine));
}

// A property with no default reads as nil until something sets it.
Vector3 vector(const Instance& i, const char* prop) {
    const Value v = i.get(prop, Access::Engine);
    if (const Vector3* p = std::get_if<Vector3>(&v)) return *p;
    return {};
}

float number(const Instance& i, const char* prop) {
    const Value v = i.get(prop, Access::Engine);
    if (const double* d = std::get_if<double>(&v)) return float(*d);
    if (const int64_t* n = std::get_if<int64_t>(&v)) return float(*n);
    return 0;
}

// Lowest point of a part, in world space.
float bottom_of(const CFrame& cf, Vector3 size) {
    float low = std::numeric_limits<float>::max();
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                low = std::min(low, to_world(cf, {size.x * 0.5f * sx, size.y * 0.5f * sy, size.z * 0.5f * sz}).y);
    return low;
}

// Distance down a ray from `origin` to the top face of the part, or a
// negative number if the straight-down ray misses it. Every shape is treated
// as its bounding box.
// shortcut: balls and cylinders count as boxes, found by a scan of every
// part; use the physics world's own ray cast once it has one.
float down_hit(Vector3 origin, const CFrame& cf, Vector3 size) {
    const Vector3 local = to_local(cf, origin);
    const Vector3 dir = unrotate(cf, Vector3{0, -1, 0});
    float t_min = 0, t_max = std::numeric_limits<float>::max();
    const float o[3] = {local.x, local.y, local.z};
    const float d[3] = {dir.x, dir.y, dir.z};
    const float h[3] = {size.x * 0.5f, size.y * 0.5f, size.z * 0.5f};
    for (int a = 0; a < 3; ++a) {
        if (std::fabs(d[a]) < 1e-8f) {
            if (std::fabs(o[a]) > h[a]) return -1;
            continue;
        }
        float t0 = (-h[a] - o[a]) / d[a], t1 = (h[a] - o[a]) / d[a];
        if (t0 > t1) std::swap(t0, t1);
        t_min = std::max(t_min, t0);
        t_max = std::min(t_max, t1);
        if (t_min > t_max) return -1;
    }
    return t_min;
}

void collect_parts(Instance& node, std::vector<Instance*>& out) {
    if (node.is_a("BasePart")) out.push_back(&node);
    for (const auto& c : node.children()) collect_parts(*c, out);
}

// Whether `inner` is `outer` or inside it.
bool inside(const Instance* inner, const Instance* outer) {
    for (; inner; inner = inner->parent())
        if (inner == outer) return true;
    return false;
}

// The distance from the character's root centre to the lowest solid point of
// the character, and from the root centre down to the nearest floor.
struct Ground {
    float feet = 0;     // root centre to lowest colliding point of the character
    float floor = -1;   // root centre to the floor below, or negative for none
    Instance* part = nullptr;
};

Ground find_ground(Instance& workspace, Instance& character, const CFrame& root_cf) {
    Ground g;
    std::vector<Instance*> parts;
    collect_parts(workspace, parts);
    float low = root_cf.pos.y;
    for (Instance* p : parts) {
        if (!inside(p, &character) || !read<bool>(*p, "CanCollide")) continue;
        low = std::min(low, bottom_of(read<CFrame>(*p, "CFrame"), read<Vector3>(*p, "Size")));
    }
    g.feet = root_cf.pos.y - low;
    // Probe from the middle of the feet footprint, which is the root's
    // centre as far as sideways goes.
    float best = std::numeric_limits<float>::max();
    for (Instance* p : parts) {
        if (inside(p, &character) || !read<bool>(*p, "CanCollide")) continue;
        const float t = down_hit(root_cf.pos, read<CFrame>(*p, "CFrame"), read<Vector3>(*p, "Size"));
        if (t >= 0 && t < best) {
            best = t;
            g.part = p;
        }
    }
    if (g.part) g.floor = best;
    return g;
}

}  // namespace

HumanoidStatus step_humanoid(Instance& humanoid, Instance& workspace, double dt) {
    HumanoidStatus status;
    Instance* root = std::get<InstanceRef>(humanoid.get("RootPart", Access::Engine)).get();
    Instance* character = humanoid.parent();
    if (!root || !character) return status;

    CFrame cf = read<CFrame>(*root, "CFrame");
    Vector3 vel = read<Vector3>(*root, "AssemblyLinearVelocity");
    status.vertical_speed = vel.y;

    const Ground ground = find_ground(workspace, *character, cf);
    // Standing: the floor is no further below the feet than the slack, and
    // the character is not already shooting upward.
    status.on_floor = ground.part && ground.floor - ground.feet <= kFloorSlack && vel.y <= 0.5f;
    if (status.on_floor) humanoid.set("FloorMaterial", ground.part->get("Material", Access::Engine), Access::Engine);

    // The state first, while Jump is still set (the jump below clears it),
    // so a jump on the floor shows as Jumping (design note 0017).
    update_state(humanoid, {status.on_floor, vel.y, std::hypot(vel.x, vel.z)});
    if (read<bool>(*root, "Anchored") || !moves_itself(get_state(humanoid))) return status;

    // Walk: ground speed follows the wanted velocity at once on the floor
    // and gradually in the air, where a jump keeps its sideways speed.
    Vector3 want = vector(humanoid, "MoveDirection");
    want.y = 0;
    const float want_len = length(want);
    if (want_len > 1) want = want * (1.0f / want_len);
    const Vector3 target = want * number(humanoid, "WalkSpeed");
    if (status.on_floor) {
        vel.x = target.x;
        vel.z = target.z;
    } else {
        const float dx = target.x - vel.x, dz = target.z - vel.z;
        const float dist = std::sqrt(dx * dx + dz * dz);
        const float step = kAirAcceleration * float(dt);
        const float k = dist > step ? step / dist : 1.0f;
        vel.x += dx * k;
        vel.z += dz * k;
    }

    if (read<bool>(humanoid, "Jump")) {
        if (status.on_floor) {
            const float gravity = std::max(1.0f, number(workspace, "Gravity"));
            vel.y = read<bool>(humanoid, "UseJumpPower") ? number(humanoid, "JumpPower")
                                                           : std::sqrt(2.0f * gravity * number(humanoid, "JumpHeight"));
            status.on_floor = false;
            status.vertical_speed = vel.y;
        }
        humanoid.set("Jump", false, Access::Engine);
    }
    root->set("AssemblyLinearVelocity", vel, Access::Engine);

    // Stay upright: only the turn about Y is kept. facing is the angle of
    // the root's back axis in the XZ plane (see CFrame: rot columns are the
    // right, up and back vectors).
    float yaw = std::atan2(cf.rot[2], cf.rot[8]);
    if (read<bool>(humanoid, "AutoRotate") && want_len > 0.01f) {
        const float wanted = std::atan2(-want.x, -want.z);
        float diff = wanted - yaw;
        while (diff > 3.14159265f) diff -= 6.2831853f;
        while (diff < -3.14159265f) diff += 6.2831853f;
        const float max_turn = kTurnSpeed * float(dt);
        yaw += std::clamp(diff, -max_turn, max_turn);
    }
    const bool tilted = cf.rot[4] < 0.9999f;
    const float old_yaw = std::atan2(cf.rot[2], cf.rot[8]);
    if (tilted || std::fabs(yaw - old_yaw) > 1e-5f) {
        const float c = std::cos(yaw), s = std::sin(yaw);
        cf.rot = {c, 0, s, 0, 1, 0, -s, 0, c};
        root->set("CFrame", cf, Access::Engine);  // moves the whole assembly
    }
    root->set("AssemblyAngularVelocity", Vector3{}, Access::Engine);
    return status;
}

void step_humanoids(Instance& workspace, double dt) {
    // Collected first: stepping writes properties, which can fire handlers
    // that change the tree.
    std::vector<std::shared_ptr<Instance>> found;
    std::vector<Instance*> stack{&workspace};
    while (!stack.empty()) {
        Instance* node = stack.back();
        stack.pop_back();
        if (node->is_a("Humanoid")) found.push_back(node->shared_from_this());
        for (const auto& c : node->children()) stack.push_back(c.get());
    }
    for (const auto& h : found) step_humanoid(*h, workspace, dt);
}

}  // namespace goblocks::characters
