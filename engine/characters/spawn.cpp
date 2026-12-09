#include "spawn.hpp"

#include <algorithm>
#include <limits>
#include <vector>

#include "../geometry/cframe_math.hpp"

namespace goblocks::characters {
namespace {

using namespace geometry;

Instance* child_of_class(const Instance& parent, std::string_view class_name) {
    for (const auto& child : parent.children())
        if (child->is_a(class_name)) return child.get();
    return nullptr;
}

// The first SpawnLocation under `node` that is Enabled, in tree order.
Instance* find_spawn(Instance& node) {
    if (node.is_a("SpawnLocation") && std::get<bool>(node.get("Enabled", Access::Engine))) return &node;
    for (const auto& child : node.children())
        if (Instance* found = find_spawn(*child)) return found;
    return nullptr;
}

// A custom rig is usable when it has a Humanoid and a HumanoidRootPart as
// direct children (what the Humanoid code and the camera look for).
bool usable_rig(const Instance& model) {
    const Instance* root = model.find_first_child("HumanoidRootPart");
    return root && root->is_a("BasePart") && child_of_class(model, "Humanoid");
}

// The lowest point of any part under `node`, from each part's own box
// (rotation ignored; this only sets where a custom rig's feet start).
void lowest_point(const Instance& node, float* low) {
    if (node.is_a("BasePart")) {
        const float y = std::get<CFrame>(node.get("CFrame", Access::Engine)).pos.y;
        *low = std::min(*low, y - std::get<Vector3>(node.get("Size", Access::Engine)).y * 0.5f);
    }
    for (const auto& child : node.children()) lowest_point(*child, low);
}

void move_parts(Instance& node, Vector3 by) {
    if (node.is_a("BasePart")) {
        CFrame cf = std::get<CFrame>(node.get("CFrame", Access::Engine));
        cf.pos = cf.pos + by;
        node.set("CFrame", cf, Access::Engine);
    }
    for (const auto& child : node.children()) move_parts(*child, by);
}

}  // namespace

// Stands the rig in the world and wires up the player, camera and scripts.
static std::shared_ptr<Instance> place_character(Instance& game, Instance& player, std::shared_ptr<Instance> rig,
                                                 bool feet_unknown);

std::shared_ptr<Instance> spawn_character(Instance& game, Instance& player) {
    // Avatar Settings: StarterPlayer.CharacterRig, with the custom rig in
    // StarterPlayer.StarterCharacter. Anything unusable spawns Jointed.
    RigPreset preset = RigPreset::Jointed;
    std::shared_ptr<Instance> custom;
    if (const Instance* starter = child_of_class(game, "StarterPlayer")) {
        const int choice = static_cast<int>(std::get<EnumValue>(starter->get("CharacterRig", Access::Engine)).value);
        if (choice == 0) preset = RigPreset::Blocky;
        if (choice == 2)
            if (const Instance* model = starter->find_first_child("StarterCharacter"))
                if (model->is_a("Model") && usable_rig(*model)) custom = model->clone(Access::Engine);
    }
    return place_character(game, player, custom ? custom : build_rig(preset), custom != nullptr);
}

std::shared_ptr<Instance> spawn_character(Instance& game, Instance& player, RigPreset preset) {
    return place_character(game, player, build_rig(preset), false);
}

static std::shared_ptr<Instance> place_character(Instance& game, Instance& player, std::shared_ptr<Instance> rig,
                                                 bool feet_unknown) {
    Instance* workspace = child_of_class(game, "Workspace");
    if (!workspace) return nullptr;

    rig->set("Name", player.name(), Access::Engine);

    // Stand the rig on top of the spawn's upper face, facing -Z. The rig's
    // feet are on y = 0, so moving it by the spawn's top surface is enough.
    Vector3 stand{0, 0, 0};
    if (const Instance* spawn = find_spawn(*workspace)) {
        const CFrame cf = std::get<CFrame>(spawn->get("CFrame", Access::Engine));
        const Vector3 size = std::get<Vector3>(spawn->get("Size", Access::Engine));
        stand = cf.pos;
        stand.y += size.y * 0.5f;
    }
    // A little above the surface so the feet start clear of it; gravity
    // settles the rest.
    stand.y += 0.1f;
    // The presets have their feet on y = 0; a custom rig is lifted so its
    // lowest part sits there first.
    if (feet_unknown) {
        float low = std::numeric_limits<float>::max();
        lowest_point(*rig, &low);
        if (low != std::numeric_limits<float>::max()) stand.y -= low;
    }
    move_parts(*rig, stand);
    rig->set("WorldPivot", rig->find_first_child("HumanoidRootPart")->get("CFrame", Access::Engine), Access::Engine);

    Instance* humanoid = nullptr;
    for (const auto& c : rig->children())
        if (c->is_a("Humanoid")) humanoid = c.get();
    Instance* root = rig->find_first_child("HumanoidRootPart");
    if (humanoid && root) humanoid->set("RootPart", InstanceRef(root), Access::Engine);

    // The character's scripts are copied in before it joins, so each one
    // starts as the character arrives.
    if (const Instance* starter = child_of_class(game, "StarterPlayer"))
        if (const Instance* scripts = child_of_class(*starter, "StarterCharacterScripts"))
            for (const auto& child : scripts->children())
                if (auto copy = child->clone(Access::Script)) copy->set_parent(rig.get());

    // A landing character must not bounce: with the floor's elasticity it
    // bounced three times after each jump, flickering between Freefall and
    // Landed. Our fix; parts a custom rig already tuned are left alone.
    std::vector<Instance*> stack{rig.get()};
    while (!stack.empty()) {
        Instance* i = stack.back();
        stack.pop_back();
        for (const auto& c : i->children()) stack.push_back(c.get());
        if (!i->is_a("BasePart")) continue;
        const Value custom = i->get("CustomPhysicalProperties", Access::Engine);
        const auto* set = std::get_if<std::optional<PhysicalProperties>>(&custom);
        if (set && *set) continue;
        PhysicalProperties no_bounce;  // Plastic's density and friction
        no_bounce.elasticity = 0;
        no_bounce.elasticity_weight = 100;
        i->set("CustomPhysicalProperties", std::optional<PhysicalProperties>(no_bounce), Access::Engine);
    }

    rig->set_parent(workspace);
    player.set("Character", InstanceRef(rig), Access::Engine);

    // The camera follows the character, as the default camera does.
    const Value cam_value = workspace->get("CurrentCamera", Access::Engine);
    if (const InstanceRef* ref = std::get_if<InstanceRef>(&cam_value); ref && ref->get() && humanoid) {
        ref->get()->set("CameraSubject", InstanceRef(humanoid), Access::Engine);
        ref->get()->set("CameraType", EnumValue{"CameraType", 5}, Access::Engine);  // Custom
    }
    return rig;
}

}  // namespace goblocks::characters
