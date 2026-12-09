// The Blocky and Jointed rigs as tables, and the code that turns a table
// into instances. To change a body, edit the tables; the code below them
// works out joint offsets and attachment positions from the pivots, so the
// joints always hold the parts where the tables put them.
#include "rig_presets.hpp"

#include <string>
#include <vector>

#include "../geometry/cframe_math.hpp"
#include "skin_builder.hpp"

namespace goblocks::characters {

using namespace geometry;

namespace {

// ---------------------------------------------------------------- tables
//
// All positions are in rig space: studs, feet on y = 0, facing -Z. Sizes
// and colours are GoBlocks' own; names are the ones scripts look for.

// Original GoBlocks palette.
constexpr Color3 kSkin{0.91f, 0.71f, 0.58f};
constexpr Color3 kShirt{0.18f, 0.55f, 0.60f};
constexpr Color3 kTrousers{0.27f, 0.30f, 0.45f};
constexpr Color3 kShoes{0.20f, 0.22f, 0.30f};

struct PartSpec {
    const char* name;
    Vector3 size;
    Vector3 position;
    Color3 color;
    bool can_collide;
    // Jointed only: the mesh outline at the part's top and bottom (see
    // Outline). Neighbouring limb segments share the outline where they
    // meet, so the skin is closed across the joint.
    Outline top{}, bottom{};
};

// A joint turns about `pivot`. `rotation` is the joint frame's rotation
// (row-major, like CFrame.rot), used for both C0 and C1.
struct JointSpec {
    const char* name;
    const char* parent;  // where the Motor6D instance lives
    const char* part0;
    const char* part1;
    Vector3 pivot;
    std::array<float, 9> rotation;
};

struct AttachmentSpec {
    const char* part;
    const char* name;
    Vector3 position;  // rig space
    std::array<float, 9> rotation;
};

constexpr std::array<float, 9> kIdentity{1, 0, 0, 0, 1, 0, 0, 0, 1};
// Blocky joint frames. Scripts written for the classic six-joint rig turn
// these joints about their own Z axis and edit Neck.C0 and the shoulders'
// C0 directly, so the frames are turned the same way that rig turns them:
// the Z axis runs along X for limbs (sideways swing) and the neck and root
// frames are flipped to face forward. Rotations only; no sizes involved.
constexpr std::array<float, 9> kRightLimb{0, 0, 1, 0, 1, 0, -1, 0, 0};
constexpr std::array<float, 9> kLeftLimb{0, 0, -1, 0, 1, 0, 1, 0, 0};
constexpr std::array<float, 9> kNeck{-1, 0, 0, 0, 0, 1, 0, 1, 0};
// Grip attachments point their Y axis forward, so a tool's handle held in
// the hand lies along the arm's reach.
constexpr std::array<float, 9> kGrip{1, 0, 0, 0, 0, 1, 0, -1, 0};

// --- Blocky: 5.0 studs tall. Legs 1.9, torso 1.9, head 1.2.
const std::vector<PartSpec> kBlockyParts = {
    {"HumanoidRootPart", {2.1f, 1.9f, 1.05f}, {0, 2.85f, 0}, kShirt, false},
    {"Torso", {2.1f, 1.9f, 1.05f}, {0, 2.85f, 0}, kShirt, true},
    {"Head", {1.2f, 1.2f, 1.2f}, {0, 4.4f, 0}, kSkin, true},
    {"Left Arm", {0.95f, 1.9f, 1.0f}, {-1.525f, 2.85f, 0}, kSkin, false},
    {"Right Arm", {0.95f, 1.9f, 1.0f}, {1.525f, 2.85f, 0}, kSkin, false},
    {"Left Leg", {0.95f, 1.9f, 1.0f}, {-0.525f, 0.95f, 0}, kTrousers, false},
    {"Right Leg", {0.95f, 1.9f, 1.0f}, {0.525f, 0.95f, 0}, kTrousers, false},
};

const std::vector<JointSpec> kBlockyJoints = {
    {"RootJoint", "HumanoidRootPart", "HumanoidRootPart", "Torso", {0, 2.85f, 0}, kNeck},
    {"Neck", "Torso", "Torso", "Head", {0, 3.8f, 0}, kNeck},
    {"Right Shoulder", "Torso", "Torso", "Right Arm", {1.05f, 3.325f, 0}, kRightLimb},
    {"Left Shoulder", "Torso", "Torso", "Left Arm", {-1.05f, 3.325f, 0}, kLeftLimb},
    {"Right Hip", "Torso", "Torso", "Right Leg", {1.05f, 1.9f, 0}, kRightLimb},
    {"Left Hip", "Torso", "Torso", "Left Leg", {-1.05f, 1.9f, 0}, kLeftLimb},
};

// Accessory and tool attachments, by the names accessories look for.
const std::vector<AttachmentSpec> kBlockyAttachments = {
    {"HumanoidRootPart", "RootAttachment", {0, 2.85f, 0}, kIdentity},
    {"Head", "HairAttachment", {0, 5.0f, 0}, kIdentity},
    {"Head", "HatAttachment", {0, 5.0f, 0}, kIdentity},
    {"Head", "FaceFrontAttachment", {0, 4.4f, -0.6f}, kIdentity},
    {"Head", "FaceCenterAttachment", {0, 4.4f, 0}, kIdentity},
    {"Torso", "NeckAttachment", {0, 3.8f, 0}, kIdentity},
    {"Torso", "BodyFrontAttachment", {0, 2.85f, -0.525f}, kIdentity},
    {"Torso", "BodyBackAttachment", {0, 2.85f, 0.525f}, kIdentity},
    {"Torso", "LeftCollarAttachment", {-1.05f, 3.8f, 0}, kIdentity},
    {"Torso", "RightCollarAttachment", {1.05f, 3.8f, 0}, kIdentity},
    {"Torso", "WaistFrontAttachment", {0, 1.9f, -0.525f}, kIdentity},
    {"Torso", "WaistCenterAttachment", {0, 1.9f, 0}, kIdentity},
    {"Torso", "WaistBackAttachment", {0, 1.9f, 0.525f}, kIdentity},
    {"Left Arm", "LeftShoulderAttachment", {-1.525f, 3.8f, 0}, kIdentity},
    {"Left Arm", "LeftGripAttachment", {-1.525f, 1.9f, 0}, kGrip},
    {"Right Arm", "RightShoulderAttachment", {1.525f, 3.8f, 0}, kIdentity},
    {"Right Arm", "RightGripAttachment", {1.525f, 1.9f, 0}, kGrip},
    {"Left Leg", "LeftFootAttachment", {-0.525f, 0, 0}, kIdentity},
    {"Right Leg", "RightFootAttachment", {0.525f, 0, 0}, kIdentity},
};

// --- Jointed: about 6.05 studs tall. Feet 0.35, lower legs 1.25, upper
// legs 1.35 (hips at 2.95), lower torso 0.5, upper torso 1.4, head 1.2.
// Limbs taper towards the hands and feet.
const std::vector<PartSpec> kJointedParts = {
    {"HumanoidRootPart", {2, 2, 1}, {0, 3.95f, 0}, kShirt, true},
    {"LowerTorso", {1.9f, 0.5f, 1.05f}, {0, 3.2f, 0}, kTrousers, true,
     {1.9f, 1.0f}, {1.9f, 1.05f}},
    {"UpperTorso", {2.1f, 1.4f, 1.1f}, {0, 4.15f, 0}, kShirt, true,
     {2.1f, 1.1f}, {1.9f, 1.0f}},
    {"Head", {1.2f, 1.2f, 1.2f}, {0, 5.45f, 0}, kSkin, true,
     {1.15f, 1.15f}, {1.2f, 1.2f}},
    {"LeftUpperArm", {0.85f, 1.15f, 0.9f}, {-1.5f, 4.175f, 0}, kShirt, false,
     {0.85f, 0.9f}, {0.75f, 0.8f}},
    {"LeftLowerArm", {0.75f, 1.1f, 0.8f}, {-1.5f, 3.05f, 0}, kSkin, false,
     {0.75f, 0.8f}, {0.65f, 0.7f}},
    {"LeftHand", {0.75f, 0.4f, 0.8f}, {-1.5f, 2.3f, 0}, kSkin, false,
     {0.65f, 0.7f}, {0.75f, 0.8f}},
    {"RightUpperArm", {0.85f, 1.15f, 0.9f}, {1.5f, 4.175f, 0}, kShirt, false,
     {0.85f, 0.9f}, {0.75f, 0.8f}},
    {"RightLowerArm", {0.75f, 1.1f, 0.8f}, {1.5f, 3.05f, 0}, kSkin, false,
     {0.75f, 0.8f}, {0.65f, 0.7f}},
    {"RightHand", {0.75f, 0.4f, 0.8f}, {1.5f, 2.3f, 0}, kSkin, false,
     {0.65f, 0.7f}, {0.75f, 0.8f}},
    {"LeftUpperLeg", {0.95f, 1.35f, 1.0f}, {-0.5f, 2.275f, 0}, kTrousers, false,
     {0.95f, 1.0f}, {0.85f, 0.9f}},
    {"LeftLowerLeg", {0.85f, 1.25f, 0.9f}, {-0.5f, 0.975f, 0}, kTrousers, false,
     {0.85f, 0.9f}, {0.75f, 0.8f}},
    // Feet reach forward: the top outline sits under the leg (0.1 behind the
    // foot's centre), the sole is the full foot.
    {"LeftFoot", {0.9f, 0.35f, 1.15f}, {-0.5f, 0.175f, -0.1f}, kShoes, false,
     {0.75f, 0.8f, 0, 0.1f}, {0.9f, 1.15f}},
    {"RightUpperLeg", {0.95f, 1.35f, 1.0f}, {0.5f, 2.275f, 0}, kTrousers, false,
     {0.95f, 1.0f}, {0.85f, 0.9f}},
    {"RightLowerLeg", {0.85f, 1.25f, 0.9f}, {0.5f, 0.975f, 0}, kTrousers, false,
     {0.85f, 0.9f}, {0.75f, 0.8f}},
    {"RightFoot", {0.9f, 0.35f, 1.15f}, {0.5f, 0.175f, -0.1f}, kShoes, false,
     {0.75f, 0.8f, 0, 0.1f}, {0.9f, 1.15f}},
};

// Jointed joints sit in their part1, with unrotated frames, and each is
// mirrored by a "<joint name>RigAttachment" in both parts at the pivot.
const std::vector<JointSpec> kJointedJoints = {
    {"Root", "LowerTorso", "HumanoidRootPart", "LowerTorso", {0, 2.95f, 0}, kIdentity},
    {"Waist", "UpperTorso", "LowerTorso", "UpperTorso", {0, 3.45f, 0}, kIdentity},
    {"Neck", "Head", "UpperTorso", "Head", {0, 4.85f, 0}, kIdentity},
    {"LeftShoulder", "LeftUpperArm", "UpperTorso", "LeftUpperArm", {-1.5f, 4.5f, 0}, kIdentity},
    {"LeftElbow", "LeftLowerArm", "LeftUpperArm", "LeftLowerArm", {-1.5f, 3.6f, 0}, kIdentity},
    {"LeftWrist", "LeftHand", "LeftLowerArm", "LeftHand", {-1.5f, 2.5f, 0}, kIdentity},
    {"RightShoulder", "RightUpperArm", "UpperTorso", "RightUpperArm", {1.5f, 4.5f, 0}, kIdentity},
    {"RightElbow", "RightLowerArm", "RightUpperArm", "RightLowerArm", {1.5f, 3.6f, 0}, kIdentity},
    {"RightWrist", "RightHand", "RightLowerArm", "RightHand", {1.5f, 2.5f, 0}, kIdentity},
    {"LeftHip", "LeftUpperLeg", "LowerTorso", "LeftUpperLeg", {-0.5f, 2.95f, 0}, kIdentity},
    {"LeftKnee", "LeftLowerLeg", "LeftUpperLeg", "LeftLowerLeg", {-0.5f, 1.6f, 0}, kIdentity},
    {"LeftAnkle", "LeftFoot", "LeftLowerLeg", "LeftFoot", {-0.5f, 0.35f, 0}, kIdentity},
    {"RightHip", "RightUpperLeg", "LowerTorso", "RightUpperLeg", {0.5f, 2.95f, 0}, kIdentity},
    {"RightKnee", "RightLowerLeg", "RightUpperLeg", "RightLowerLeg", {0.5f, 1.6f, 0}, kIdentity},
    {"RightAnkle", "RightFoot", "RightLowerLeg", "RightFoot", {0.5f, 0.35f, 0}, kIdentity},
};

const std::vector<AttachmentSpec> kJointedAttachments = {
    {"HumanoidRootPart", "RootAttachment", {0, 3.95f, 0}, kIdentity},
    {"Head", "HairAttachment", {0, 6.05f, 0}, kIdentity},
    {"Head", "HatAttachment", {0, 6.05f, 0}, kIdentity},
    {"Head", "FaceFrontAttachment", {0, 5.45f, -0.6f}, kIdentity},
    {"Head", "FaceCenterAttachment", {0, 5.45f, 0}, kIdentity},
    {"UpperTorso", "NeckAttachment", {0, 4.85f, 0}, kIdentity},
    {"UpperTorso", "BodyFrontAttachment", {0, 4.15f, -0.55f}, kIdentity},
    {"UpperTorso", "BodyBackAttachment", {0, 4.15f, 0.55f}, kIdentity},
    {"UpperTorso", "LeftCollarAttachment", {-1.05f, 4.85f, 0}, kIdentity},
    {"UpperTorso", "RightCollarAttachment", {1.05f, 4.85f, 0}, kIdentity},
    {"LowerTorso", "WaistFrontAttachment", {0, 2.95f, -0.525f}, kIdentity},
    {"LowerTorso", "WaistCenterAttachment", {0, 2.95f, 0}, kIdentity},
    {"LowerTorso", "WaistBackAttachment", {0, 2.95f, 0.525f}, kIdentity},
    {"LeftUpperArm", "LeftShoulderAttachment", {-1.5f, 4.75f, 0}, kIdentity},
    {"RightUpperArm", "RightShoulderAttachment", {1.5f, 4.75f, 0}, kIdentity},
    {"LeftHand", "LeftGripAttachment", {-1.5f, 2.1f, 0}, kGrip},
    {"RightHand", "RightGripAttachment", {1.5f, 2.1f, 0}, kGrip},
    {"LeftFoot", "LeftFootAttachment", {-0.5f, 0, 0}, kIdentity},
    {"RightFoot", "RightFootAttachment", {0.5f, 0, 0}, kIdentity},
};

// --------------------------------------------------------------- builder

CFrame frame(Vector3 pos, const std::array<float, 9>& rot) {
    CFrame c;
    c.pos = pos;
    c.rot = rot;
    return c;
}

std::shared_ptr<Instance> add(Instance& parent, const char* class_name, const char* name) {
    auto inst = Instance::create(class_name, Access::Engine);
    inst->set("Name", std::string(name), Access::Engine);
    inst->set_parent(&parent);
    return inst;
}

void add_attachment(Instance& rig, const char* part_name, const std::string& name, const CFrame& world) {
    Instance* part = rig.find_first_child(part_name);
    const CFrame rest = std::get<CFrame>(part->get("CFrame", Access::Engine));
    auto a = add(*part, "Attachment", name.c_str());
    a->set("CFrame", multiply(inverse(rest), world), Access::Engine);
}

}  // namespace

const char* preset_name(RigPreset preset) {
    return preset == RigPreset::Blocky ? "Blocky" : "Jointed";
}

float rig_height(RigPreset preset) {
    return preset == RigPreset::Blocky ? 5.0f : 6.05f;
}

std::shared_ptr<Instance> build_rig(RigPreset preset) {
    const bool jointed = preset == RigPreset::Jointed;
    const auto& parts = jointed ? kJointedParts : kBlockyParts;
    const auto& joints = jointed ? kJointedJoints : kBlockyJoints;
    const auto& attachments = jointed ? kJointedAttachments : kBlockyAttachments;

    auto rig = Instance::create("Model", Access::Engine);
    rig->set("Name", std::string("Rig"), Access::Engine);

    for (const PartSpec& spec : parts) {
        auto part = add(*rig, "Part", spec.name);
        part->set("Size", spec.size, Access::Engine);
        part->set("CFrame", translation(spec.position), Access::Engine);
        part->set("Color", spec.color, Access::Engine);
        part->set("CanCollide", spec.can_collide, Access::Engine);
        if (std::string(spec.name) == "HumanoidRootPart") {
            // The invisible part the Humanoid moves the character by.
            part->set("Transparency", 1.0, Access::Engine);
        }
    }

    // A Motor6D holds Part1 at Part0 * C0 * inverse(C1). Taking both C0
    // and C1 from the same pivot frame makes that exactly Part1's rest
    // CFrame, so the tables only need pivots.
    for (const JointSpec& spec : joints) {
        Instance* part0 = rig->find_first_child(spec.part0);
        Instance* part1 = rig->find_first_child(spec.part1);
        const CFrame pivot = frame(spec.pivot, spec.rotation);
        const CFrame rest0 = std::get<CFrame>(part0->get("CFrame", Access::Engine));
        const CFrame rest1 = std::get<CFrame>(part1->get("CFrame", Access::Engine));
        auto motor = add(*rig->find_first_child(spec.parent), "Motor6D", spec.name);
        motor->set("Part0", InstanceRef{part0->shared_from_this()}, Access::Engine);
        motor->set("Part1", InstanceRef{part1->shared_from_this()}, Access::Engine);
        motor->set("C0", multiply(inverse(rest0), pivot), Access::Engine);
        motor->set("C1", multiply(inverse(rest1), pivot), Access::Engine);
        if (jointed) {
            const std::string rig_attachment = std::string(spec.name) + "RigAttachment";
            add_attachment(*rig, spec.part0, rig_attachment, pivot);
            add_attachment(*rig, spec.part1, rig_attachment, pivot);
        }
    }

    for (const AttachmentSpec& spec : attachments)
        add_attachment(*rig, spec.part, spec.name, frame(spec.position, spec.rotation));

    auto humanoid = add(*rig, "Humanoid", "Humanoid");
    humanoid->set("RigType", EnumValue{"HumanoidRigType", jointed ? 1 : 0}, Access::Engine);
    // Jointed: the root part floats this far above the ground, the length of
    // the legs. Blocky keeps 0, as the classic rig does: its legs hold it up.
    humanoid->set("HipHeight", jointed ? 2.95 : 0.0, Access::Engine);
    // Set explicitly because the class default here still differs from
    // Studio's (true); see docs/design/0005-rig-presets.md.
    humanoid->set("UseJumpPower", true, Access::Engine);
    // Scripts play animations through this (Animator:LoadAnimation).
    add(*humanoid, "Animator", "Animator");

    Instance* root = rig->find_first_child("HumanoidRootPart");
    rig->set("PrimaryPart", InstanceRef{root->shared_from_this()}, Access::Engine);
    rig->set("WorldPivot", root->get("CFrame", Access::Engine), Access::Engine);

    if (jointed) {
        // Skins for every visible part. The root joint is left out: the
        // root part is invisible and should not pull on the hips.
        std::vector<SkinPart> skin_parts;
        for (const PartSpec& spec : parts)
            skin_parts.push_back({spec.name, translation(spec.position), spec.size, spec.top, spec.bottom});
        std::vector<SkinJoint> skin_joints;
        for (const JointSpec& spec : joints) {
            if (std::string(spec.part0) == "HumanoidRootPart") continue;
            const Instance* part1 = rig->find_first_child(spec.part1);
            const Vector3 centre1 = std::get<CFrame>(part1->get("CFrame", Access::Engine)).pos;
            // Into part1: up for the waist and neck, down for the limbs.
            const Vector3 axis{0, centre1.y >= spec.pivot.y ? 1.0f : -1.0f, 0};
            skin_joints.push_back({spec.part0, spec.part1, spec.pivot, axis});
        }
        for (const SkinPart& sp : skin_parts) {
            if (sp.name == "HumanoidRootPart") continue;
            rig->find_first_child(sp.name)->set_engine_data(build_body_skin(sp, skin_parts, skin_joints));
        }
    }
    return rig;
}

}  // namespace goblocks::characters
