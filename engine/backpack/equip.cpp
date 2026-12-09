// Equipping: the Instance-level rules of backpack.hpp.
#include <algorithm>

#include "backpack.hpp"
#include "engine/geometry/cframe_math.hpp"

namespace goblocks::backpack {

namespace {

constexpr const char* kGripName = "RightGrip";
constexpr const char* kGripAttachment = "RightGripAttachment";

Instance* child_of_class(const Instance& parent, std::string_view class_name) {
    for (const auto& child : parent.children())
        if (child->is_a(class_name)) return child.get();
    return nullptr;
}

Instance* root_of(const Instance& i) {
    const Instance* node = &i;
    while (node->parent()) node = node->parent();
    return const_cast<Instance*>(node);
}

// The hand a tool is held in: the part with a RightGripAttachment. The
// Jointed preset has it on RightHand, the Blocky preset on its right arm.
Instance* hand_of(const Instance& character) {
    for (const auto& part : character.children())
        if (part->is_a("BasePart") && part->find_first_child(kGripAttachment)) return part.get();
    return nullptr;
}

void remove_grip(Instance& hand) {
    while (Instance* old = hand.find_first_child(kGripName)) old->set_parent(nullptr);
}

// The weld that holds the Handle in the hand: Part1.CFrame =
// Part0.CFrame * C0 * C1:Inverse(), with C0 the grip attachment's frame in
// the hand and C1 the tool's Grip in the handle.
void weld_to_hand(Instance& hand, Instance& handle, const CFrame& grip) {
    const Instance* attach = hand.find_first_child(kGripAttachment);
    const CFrame c0 = std::get<CFrame>(attach->get("CFrame", Access::Engine));

    // Put the handle where the weld will hold it now, so the tool does not
    // jump on the first physics step.
    const CFrame hand_cf = std::get<CFrame>(hand.get("CFrame", Access::Engine));
    handle.set("CFrame",
               geometry::multiply(geometry::multiply(hand_cf, c0), geometry::inverse(grip)),
               Access::Engine);

    auto weld = Instance::create("Weld", Access::Engine);
    weld->set("Name", std::string(kGripName), Access::Engine);
    weld->set("Part0", InstanceRef(&hand), Access::Engine);
    weld->set("Part1", InstanceRef(&handle), Access::Engine);
    weld->set("C0", c0, Access::Engine);
    weld->set("C1", grip, Access::Engine);
    weld->set_parent(&hand);
}

}  // namespace

Instance* equipped_tool(const Instance& character) { return child_of_class(character, "Tool"); }

Instance* backpack_of(const Instance& character) {
    Instance* players = child_of_class(*root_of(character), "Players");
    if (!players) return nullptr;
    for (const auto& player : players->children()) {
        const Value character_ref = player->get("Character", Access::Engine);
        const auto* ref = std::get_if<InstanceRef>(&character_ref);
        if (ref && ref->get() == &character) return child_of_class(*player, "Backpack");
    }
    return nullptr;
}

bool equip_tool(Instance& character, Instance& tool) {
    if (!tool.is_a("Tool") || !character.is_a("Model") || !child_of_class(character, "Humanoid")) return false;
    if (!std::get<bool>(tool.get("Enabled", Access::Engine))) return false;

    unequip_tools(character);
    tool.set_parent(&character);

    Instance* handle = tool.find_first_child("Handle");
    Instance* hand = hand_of(character);
    if (handle && handle->is_a("BasePart") && hand) {
        remove_grip(*hand);
        weld_to_hand(*hand, *handle, std::get<CFrame>(tool.get("Grip", Access::Engine)));
    }
    return true;
}

void unequip_tools(Instance& character) {
    Instance* backpack = backpack_of(character);
    // Copy first: moving a tool changes the children being walked.
    std::vector<std::shared_ptr<Instance>> held;
    for (const auto& child : character.children())
        if (child->is_a("Tool")) held.push_back(child);
    if (held.empty()) return;

    if (Instance* hand = hand_of(character)) remove_grip(*hand);
    for (const auto& tool : held) tool->set_parent(backpack);
}

}  // namespace goblocks::backpack
