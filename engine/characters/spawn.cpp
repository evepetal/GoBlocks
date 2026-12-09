#include "spawn.hpp"

#include <algorithm>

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

}  // namespace

std::shared_ptr<Instance> spawn_character(Instance& game, Instance& player, RigPreset preset) {
    Instance* workspace = child_of_class(game, "Workspace");
    if (!workspace) return nullptr;

    std::shared_ptr<Instance> rig = build_rig(preset);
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
    for (const auto& part : rig->children()) {
        if (!part->is_a("BasePart")) continue;
        CFrame cf = std::get<CFrame>(part->get("CFrame", Access::Engine));
        cf.pos = cf.pos + stand;
        part->set("CFrame", cf, Access::Engine);
    }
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
