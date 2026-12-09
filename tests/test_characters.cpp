// Tests for engine/characters: the Blocky and Jointed rig presets and the
// skins that bend Jointed bodies at their joints.
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "../engine/characters/body_skin.hpp"
#include "../engine/characters/rig_presets.hpp"
#include "../engine/characters/skin_builder.hpp"
#include "../engine/geometry/cframe_math.hpp"
#include "check.hpp"

using namespace goblocks;
using namespace goblocks::characters;
using namespace goblocks::geometry;

namespace {

CFrame cframe_of(const Instance& i, const char* prop = "CFrame") {
    const Value v = i.get(prop, Access::Engine);
    if (const CFrame* c = std::get_if<CFrame>(&v)) return *c;
    return CFrame{};
}

Vector3 size_of(const Instance& part) { return std::get<Vector3>(part.get("Size", Access::Engine)); }

bool near(Vector3 a, Vector3 b, float eps = 1e-4f) { return length(a - b) <= eps; }

bool near(const CFrame& a, const CFrame& b, float eps = 1e-4f) {
    if (!near(a.pos, b.pos, eps)) return false;
    for (int i = 0; i < 9; ++i)
        if (std::fabs(a.rot[i] - b.rot[i]) > eps) return false;
    return true;
}

Instance* part_named(const Instance& rig, const char* name) {
    Instance* p = rig.find_first_child(name);
    if (!p) std::fprintf(stderr, "missing part %s\n", name);
    return p;
}

std::vector<Instance*> motors_of(const Instance& rig) {
    std::vector<Instance*> out;
    for (const auto& part : rig.children())
        for (const auto& c : part->children())
            if (c->is_a("Motor6D")) out.push_back(c.get());
    return out;
}

// Rotation of `angle` radians about the X axis.
CFrame about_x(float angle) {
    CFrame c;
    const float s = std::sin(angle), k = std::cos(angle);
    c.rot = {1, 0, 0, 0, k, -s, 0, s, k};
    return c;
}

// Every Motor6D puts Part1 where the rest pose has it.
void check_joints_hold_rest_pose(const Instance& rig) {
    for (Instance* m : motors_of(rig)) {
        Instance* p0 = std::get<InstanceRef>(m->get("Part0", Access::Engine)).get();
        Instance* p1 = std::get<InstanceRef>(m->get("Part1", Access::Engine)).get();
        CHECK(p0 && p1);
        if (!p0 || !p1) continue;
        const CFrame held = multiply(multiply(cframe_of(*p0), cframe_of(*m, "C0")), inverse(cframe_of(*m, "C1")));
        if (!near(held, cframe_of(*p1))) std::fprintf(stderr, "joint %s off\n", m->name().c_str());
        CHECK(near(held, cframe_of(*p1)));
    }
}

// Feet on y = 0, top at rig_height, and the whole body inside the documented
// body limits (1 x 4 x 0.5 to 8 x 10 x 4 studs).
void check_extent(const Instance& rig, RigPreset preset) {
    Vector3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const auto& c : rig.children()) {
        if (!c->is_a("BasePart") || c->name() == "HumanoidRootPart") continue;
        const Vector3 p = cframe_of(*c).pos, h = size_of(*c) * 0.5f;
        lo = {std::min(lo.x, p.x - h.x), std::min(lo.y, p.y - h.y), std::min(lo.z, p.z - h.z)};
        hi = {std::max(hi.x, p.x + h.x), std::max(hi.y, p.y + h.y), std::max(hi.z, p.z + h.z)};
    }
    CHECK_NEAR(lo.y, 0, 1e-4);
    CHECK_NEAR(hi.y, rig_height(preset), 1e-4);
    const Vector3 extent = hi - lo;
    CHECK(extent.x >= 1 && extent.x <= 8);
    CHECK(extent.y >= 4 && extent.y <= 10);
    CHECK(extent.z >= 0.5f && extent.z <= 4);
    const Vector3 head = size_of(*part_named(rig, "Head"));
    CHECK(head.x >= 0.5f && head.x <= 3 && head.y >= 0.5f && head.y <= 3 && head.z >= 0.5f && head.z <= 3);
}

void check_common(const Instance& rig, int rig_type, double hip_height) {
    CHECK(rig.is_a("Model"));
    CHECK(rig.name() == "Rig");
    Instance* root = part_named(rig, "HumanoidRootPart");
    CHECK(root && std::get<InstanceRef>(rig.get("PrimaryPart", Access::Engine)).get() == root);
    CHECK(std::get<double>(root->get("Transparency", Access::Engine)) == 1.0);
    Instance* humanoid = rig.find_first_child("Humanoid");
    CHECK(humanoid && humanoid->is_a("Humanoid"));
    CHECK(humanoid && humanoid->find_first_child("Animator") && humanoid->find_first_child("Animator")->is_a("Animator"));
    CHECK(std::get<EnumValue>(humanoid->get("RigType", Access::Engine)).value == rig_type);
    CHECK_NEAR(std::get<double>(humanoid->get("HipHeight", Access::Engine)), hip_height, 1e-6);
    CHECK(std::get<bool>(humanoid->get("UseJumpPower", Access::Engine)));
    check_joints_hold_rest_pose(rig);
}

void test_blocky() {
    auto rig = build_rig(RigPreset::Blocky);
    check_common(*rig, 0, 0.0);
    check_extent(*rig, RigPreset::Blocky);
    CHECK(std::string(preset_name(RigPreset::Blocky)) == "Blocky");

    for (const char* name : {"HumanoidRootPart", "Torso", "Head", "Left Arm", "Right Arm", "Left Leg", "Right Leg"}) {
        Instance* p = part_named(*rig, name);
        CHECK(p && p->is_a("Part"));
        CHECK(p && find_body_skin(*p) == nullptr);  // Blocky stays rigid blocks
    }
    // Six joints, where scripts written for the classic rig look for them.
    const std::vector<std::pair<const char*, const char*>> joints = {
        {"HumanoidRootPart", "RootJoint"}, {"Torso", "Neck"},
        {"Torso", "Left Shoulder"},       {"Torso", "Right Shoulder"},
        {"Torso", "Left Hip"},            {"Torso", "Right Hip"}};
    for (const auto& [parent, name] : joints) {
        Instance* j = part_named(*rig, parent)->find_first_child(name);
        CHECK(j && j->is_a("Motor6D") && j->is_a("JointInstance"));
    }
    CHECK(motors_of(*rig).size() == 6);

    // The neck frame is turned the way the classic rig turns it, so scripts
    // that rotate Neck.C0 move the head the same way.
    const CFrame neck_c0 = cframe_of(*part_named(*rig, "Torso")->find_first_child("Neck"), "C0");
    CHECK_NEAR(neck_c0.rot[0], -1, 1e-6);
    CHECK_NEAR(neck_c0.rot[5], 1, 1e-6);
    CHECK_NEAR(neck_c0.rot[7], 1, 1e-6);

    for (const auto& [part, name] :
         std::vector<std::pair<const char*, const char*>>{{"Head", "HatAttachment"},
                                                          {"Head", "FaceFrontAttachment"},
                                                          {"Torso", "BodyFrontAttachment"},
                                                          {"Right Arm", "RightGripAttachment"},
                                                          {"Left Leg", "LeftFootAttachment"},
                                                          {"HumanoidRootPart", "RootAttachment"}}) {
        Instance* a = part_named(*rig, part)->find_first_child(name);
        CHECK(a && a->is_a("Attachment"));
    }
}

void test_jointed_structure() {
    auto rig = build_rig(RigPreset::Jointed);
    check_common(*rig, 1, 2.95);
    check_extent(*rig, RigPreset::Jointed);
    CHECK(std::string(preset_name(RigPreset::Jointed)) == "Jointed");

    const std::vector<const char*> body = {
        "Head", "UpperTorso", "LowerTorso", "LeftUpperArm", "LeftLowerArm", "LeftHand",
        "RightUpperArm", "RightLowerArm", "RightHand", "LeftUpperLeg", "LeftLowerLeg",
        "LeftFoot", "RightUpperLeg", "RightLowerLeg", "RightFoot"};
    for (const char* name : body) {
        Instance* p = part_named(*rig, name);
        CHECK(p && find_body_skin(*p) != nullptr);
    }
    CHECK(find_body_skin(*part_named(*rig, "HumanoidRootPart")) == nullptr);

    // Each joint lives in its part1, with a matching rig attachment in both
    // parts at the pivot.
    const std::vector<std::pair<const char*, const char*>> joints = {
        {"LowerTorso", "Root"},        {"UpperTorso", "Waist"},       {"Head", "Neck"},
        {"LeftUpperArm", "LeftShoulder"}, {"LeftLowerArm", "LeftElbow"}, {"LeftHand", "LeftWrist"},
        {"RightUpperArm", "RightShoulder"}, {"RightLowerArm", "RightElbow"}, {"RightHand", "RightWrist"},
        {"LeftUpperLeg", "LeftHip"},   {"LeftLowerLeg", "LeftKnee"},  {"LeftFoot", "LeftAnkle"},
        {"RightUpperLeg", "RightHip"}, {"RightLowerLeg", "RightKnee"}, {"RightFoot", "RightAnkle"}};
    for (const auto& [part, name] : joints) {
        Instance* j = part_named(*rig, part)->find_first_child(name);
        CHECK(j && j->is_a("Motor6D"));
        if (!j) continue;
        Instance* p0 = std::get<InstanceRef>(j->get("Part0", Access::Engine)).get();
        const std::string att = std::string(name) + "RigAttachment";
        Instance* a0 = p0->find_first_child(att);
        Instance* a1 = part_named(*rig, part)->find_first_child(att);
        CHECK(a0 && a1);
        if (a0 && a1) {
            CHECK(near(cframe_of(*a0), cframe_of(*j, "C0")));
            CHECK(near(cframe_of(*a1), cframe_of(*j, "C1")));
        }
    }
    CHECK(motors_of(*rig).size() == 15);
}

void test_skins_at_rest() {
    auto rig = build_rig(RigPreset::Jointed);
    for (const auto& c : rig->children()) {
        const BodySkin* skin = find_body_skin(*c);
        if (!skin) continue;
        const Mesh& m = skin->mesh;
        CHECK(m.vertex_count() > 0 && m.indices.size() % 3 == 0);
        CHECK(skin->influences.size() == m.vertex_count());
        CHECK(skin->bones.size() == skin->bone_rest.size() && skin->bones[0] == c->name());
        // Weights add up to 1 and point at real bones.
        for (const auto& slots : skin->influences) {
            float total = 0;
            for (const Influence& i : slots) {
                total += i.weight;
                CHECK(i.weight >= 0 && i.bone < skin->bones.size());
            }
            CHECK_NEAR(total, 1, 1e-5);
        }
        // Triangles wind counter-clockwise seen from outside: their winding
        // normal agrees with the stored normals.
        for (size_t t = 0; t < m.triangle_count(); ++t) {
            const uint32_t a = m.indices[3 * t], b = m.indices[3 * t + 1], k = m.indices[3 * t + 2];
            const Vector3 n = cross(m.positions[b] - m.positions[a], m.positions[k] - m.positions[a]);
            CHECK(dot(n, m.normals[a]) > 0);
        }
        // The mesh stays inside the part's box.
        const Vector3 h = size_of(*c) * 0.5f;
        for (const Vector3& p : m.positions)
            CHECK(std::fabs(p.x) <= h.x + 1e-4f && std::fabs(p.y) <= h.y + 1e-4f && std::fabs(p.z) <= h.z + 1e-4f);
        // In the rest pose nothing bends.
        const Mesh bent = deform(*skin, *c, *rig);
        for (size_t v = 0; v < m.vertex_count(); ++v) {
            CHECK(near(bent.positions[v], m.positions[v]));
            CHECK(near(bent.normals[v], m.normals[v]));
        }
    }
    // A vertex on a joint is shared half and half; one far from any joint
    // belongs to its own part alone.
    const BodySkin* upper = find_body_skin(*part_named(*rig, "LeftUpperArm"));
    bool found_seam = false, found_middle = false;
    for (size_t v = 0; v < upper->mesh.vertex_count(); ++v) {
        const float y = upper->mesh.positions[v].y;
        const auto& s = upper->influences[v];
        if (std::fabs(y - (-1.15f / 2)) < 1e-4f) {  // bottom ring: the elbow
            found_seam = true;
            CHECK_NEAR(s[0].weight, 0.5, 1e-5);
            CHECK(upper->bones[s[1].bone] == "LeftLowerArm");
            CHECK_NEAR(s[1].weight, 0.5, 1e-5);
        }
        // 0.15 below the middle: more than kBlendDistance from both the
        // shoulder pivot (0.325 above the middle) and the elbow.
        if (std::fabs(y - (-0.15f)) < 0.06f) {
            found_middle = true;
            CHECK_NEAR(s[0].weight, 1, 1e-6);
        }
    }
    CHECK(found_seam && found_middle);
}

// Walking up the outer edge of an upper limb from its lower joint, the pull
// of the part below falls steadily from 0.5 on the joint to 0 at
// kBlendDistance. Limbs taper, so this edge sticks out past the part below;
// the pull must fade, not stop at the first ring.
void check_fade_up_edge(const Instance& rig, const char* upper_name, const char* lower_name) {
    const BodySkin* skin = find_body_skin(*rig.find_first_child(upper_name));
    const float bottom = -size_of(*rig.find_first_child(upper_name)).y / 2;
    // The outermost vertex (largest |x|) of each ring, by height.
    std::vector<std::pair<float, size_t>> edge;  // (height above joint, vertex)
    for (size_t v = 0; v < skin->mesh.vertex_count(); ++v) {
        const Vector3 p = skin->mesh.positions[v];
        const float d = p.y - bottom;
        bool seen = false;
        for (auto& e : edge) {
            if (std::fabs(e.first - d) > 1e-4f) continue;
            seen = true;
            if (std::fabs(p.x) > std::fabs(skin->mesh.positions[e.second].x) + 1e-6f) {
                e.second = v;
            }
        }
        if (!seen) edge.push_back({d, v});
    }
    std::sort(edge.begin(), edge.end());
    auto pull_of = [&](size_t v) {
        float w = 0;
        for (const Influence& i : skin->influences[v])
            if (i.weight > 0 && skin->bones[i.bone] == lower_name) w += i.weight;
        return w;
    };
    CHECK(edge.size() > 4);
    CHECK_NEAR(pull_of(edge[0].second), 0.5, 1e-5);
    float previous = 0.5f;
    int fading = 0;
    for (size_t k = 1; k < edge.size(); ++k) {
        const float d = edge[k].first, w = pull_of(edge[k].second);
        if (d >= kBlendDistance - 1e-4f) {
            CHECK(w == 0);
            continue;
        }
        CHECK(w > 0 && w < previous);  // still pulled, and less than below
        previous = w;
        ++fading;
    }
    CHECK(fading >= 3);  // rings at 0.1, 0.2 and 0.3 above the joint
}

void test_fade_along_limbs() {
    auto rig = build_rig(RigPreset::Jointed);
    check_fade_up_edge(*rig, "LeftUpperArm", "LeftLowerArm");
    check_fade_up_edge(*rig, "RightUpperLeg", "RightLowerLeg");
}

// Bend the left elbow by 90 degrees: the skin of the upper arm and the skin
// of the lower arm still meet, vertex for vertex, along the elbow.
void test_bent_elbow_stays_closed() {
    auto rig = build_rig(RigPreset::Jointed);
    Instance* upper = part_named(*rig, "LeftUpperArm");
    Instance* lower = part_named(*rig, "LeftLowerArm");
    Instance* hand = part_named(*rig, "LeftHand");
    Instance* elbow = lower->find_first_child("LeftElbow");
    const CFrame elbow_world = multiply(cframe_of(*upper), cframe_of(*elbow, "C0"));
    // Turn the forearm and hand about the elbow: pivot * turn * inverse(pivot).
    const CFrame turn = multiply(multiply(elbow_world, about_x(-1.5707963f)), inverse(elbow_world));
    const CFrame lower_rest = cframe_of(*lower), hand_rest = cframe_of(*hand);
    lower->set("CFrame", multiply(turn, lower_rest), Access::Engine);
    hand->set("CFrame", multiply(turn, hand_rest), Access::Engine);

    const BodySkin* su = find_body_skin(*upper);
    const BodySkin* sl = find_body_skin(*lower);
    const Mesh bu = deform(*su, *upper, *rig);
    const Mesh bl = deform(*sl, *lower, *rig);
    int matched = 0;
    for (size_t i = 0; i < su->mesh.vertex_count(); ++i) {
        const Vector3 rest_u = to_world(cframe_of(*upper), su->mesh.positions[i]);
        for (size_t k = 0; k < sl->mesh.vertex_count(); ++k) {
            const Vector3 rest_l = to_world(lower_rest, sl->mesh.positions[k]);
            if (!near(rest_u, rest_l)) continue;
            ++matched;
            const Vector3 now_u = to_world(cframe_of(*upper), bu.positions[i]);
            const Vector3 now_l = to_world(cframe_of(*lower), bl.positions[k]);
            CHECK(near(now_u, now_l, 1e-3f));
        }
    }
    CHECK(matched >= 16);  // at least the 8 corners on each side of the seam

    // The bend really happened: a forearm vertex near the hand moved away
    // from where it was at rest.
    bool moved = false;
    for (size_t k = 0; k < sl->mesh.vertex_count(); ++k) {
        const Vector3 rest_l = to_world(lower_rest, sl->mesh.positions[k]);
        const Vector3 now_l = to_world(cframe_of(*lower), bl.positions[k]);
        if (length(now_l - rest_l) > 0.5f) moved = true;
    }
    CHECK(moved);
}

void test_clone_keeps_rig() {
    auto rig = build_rig(RigPreset::Jointed);
    auto copy = rig->clone(Access::Engine);
    CHECK(copy != nullptr);
    Instance* head = copy->find_first_child("Head");
    CHECK(head && find_body_skin(*head) == find_body_skin(*rig->find_first_child("Head")));
    Instance* neck = head->find_first_child("Neck");
    CHECK(neck && std::get<InstanceRef>(neck->get("Part1", Access::Engine)).get() == head);
    CHECK(std::get<InstanceRef>(copy->get("PrimaryPart", Access::Engine)).get() ==
          copy->find_first_child("HumanoidRootPart"));
    check_joints_hold_rest_pose(*copy);
}

void test_motor6d_class() {
    auto m = Instance::create("Motor6D");
    CHECK(m->is_a("Motor") && m->is_a("JointInstance"));
    m->set("Transform", CFrame{{0, 1, 0}});
    CHECK(near(cframe_of(*m, "Transform").pos, Vector3{0, 1, 0}));
    m->set("DesiredAngle", 0.5);
    CHECK(std::get<double>(m->get("DesiredAngle")) == 0.5);
    // Transform is pose state set by animation, never saved.
    bool saved = false;
    for (const auto* p : m->modified_properties()) saved |= std::string(p->name) == "Transform";
    CHECK(!saved);
}

}  // namespace

int main() {
    test_blocky();
    test_jointed_structure();
    test_skins_at_rest();
    test_fade_along_limbs();
    test_bent_elbow_stays_closed();
    test_clone_keeps_rig();
    test_motor6d_class();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    else std::printf("characters: all tests passed\n");
    return failures == 0 ? 0 : 1;
}
