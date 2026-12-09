// The hotbar's slots (backpack.hpp). Drawing and keys are the editor's;
// this file only decides which tool is in which slot.
#include <algorithm>

#include "backpack.hpp"

namespace goblocks::backpack {

namespace {

Instance* character_of(const Instance& player) {
    const Value v = player.get("Character", Access::Engine);
    const auto* ref = std::get_if<InstanceRef>(&v);
    return ref ? ref->get() : nullptr;
}

}  // namespace

void Hotbar::update(const Instance& player) {
    // What the player carries now, Backpack first, then the held tool.
    std::vector<std::shared_ptr<Instance>> carried;
    for (const auto& child : player.children())
        if (child->is_a("Backpack"))
            for (const auto& item : child->children())
                if (item->is_a("Tool")) carried.push_back(item);
    if (Instance* character = character_of(player))
        for (const auto& item : character->children())
            if (item->is_a("Tool")) carried.push_back(item);

    auto is_carried = [&](const std::shared_ptr<Instance>& tool) {
        return tool && std::find(carried.begin(), carried.end(), tool) != carried.end();
    };
    std::erase_if(tools_, [&](const std::weak_ptr<Instance>& slot) { return !is_carried(slot.lock()); });
    for (const auto& tool : carried) {
        const bool known = std::any_of(tools_.begin(), tools_.end(),
                                       [&](const std::weak_ptr<Instance>& slot) { return slot.lock() == tool; });
        if (!known) tools_.push_back(tool);
    }
}

std::vector<Instance*> Hotbar::tools() const {
    std::vector<Instance*> out;
    for (const auto& slot : tools_) {
        if (out.size() == kSlots) break;
        if (auto tool = slot.lock()) out.push_back(tool.get());
    }
    return out;
}

void Hotbar::press(const Instance& player, size_t slot) {
    const std::vector<Instance*> shown = tools();
    Instance* character = character_of(player);
    if (slot >= shown.size() || !character) return;
    if (equipped_tool(*character) == shown[slot])
        unequip_tools(*character);
    else
        equip_tool(*character, *shown[slot]);
}

}  // namespace goblocks::backpack
