#include "local_player.hpp"

namespace goblocks::script {
namespace {

Instance* child_of_class(const Instance& parent, std::string_view class_name) {
    for (const auto& child : parent.children())
        if (child->is_a(class_name)) return child.get();
    return nullptr;
}

// Puts a copy of each child of `from` into `to`. Archivable is honoured as
// it is for scripts' Clone, so a starter object marked not Archivable stays
// behind.
void copy_children(const Instance* from, Instance& to) {
    if (!from) return;
    for (const auto& child : from->children())
        if (auto copy = child->clone(Access::Script)) copy->set_parent(&to);
}

}  // namespace

std::shared_ptr<Instance> add_local_player(Instance& game, bool make_local) {
    Instance* players = child_of_class(game, "Players");
    if (!players) return nullptr;

    auto player = Instance::create("Player", Access::Engine);
    player->set("Name", std::string("Player1"), Access::Engine);
    player->set("DisplayName", std::string("Player1"), Access::Engine);
    auto add = [&](const char* class_name) {
        auto folder = Instance::create(class_name, Access::Engine);
        folder->set("Name", std::string(class_name), Access::Engine);
        folder->set_parent(player.get());
        return folder.get();
    };
    Instance* backpack = add("Backpack");
    Instance* gui = add("PlayerGui");
    Instance* scripts = add("PlayerScripts");

    // The containers are filled before the player joins the place, so the
    // script runner sees every LocalScript arrive at once, in tree order.
    const Instance* starter_player = child_of_class(game, "StarterPlayer");
    copy_children(starter_player ? child_of_class(*starter_player, "StarterPlayerScripts") : nullptr,
                  *scripts);
    copy_children(child_of_class(game, "StarterGui"), *gui);
    copy_children(child_of_class(game, "StarterPack"), *backpack);

    // LocalPlayer is set first so code watching Players (the script runner)
    // already knows this is the local player when it arrives.
    if (make_local) players->set("LocalPlayer", InstanceRef(player), Access::Engine);
    player->set_parent(players);
    return player;
}

}  // namespace goblocks::script
