// When dead characters come back. See respawn.hpp.
#include "respawn.hpp"

#include <algorithm>

#include "humanoid_state.hpp"

namespace goblocks::characters {

Instance* find_humanoid(const Instance& character) {
    for (const auto& c : character.children())
        if (c->is_a("Humanoid")) return c.get();
    return nullptr;
}

void load_character(Instance& player, const SpawnFn& spawn) {
    std::shared_ptr<Instance> old = std::get<InstanceRef>(player.get("Character", Access::Engine)).lock();
    if (old) {
        player.set("Character", InstanceRef(), Access::Engine);
        old->set_parent(nullptr);
    }
    spawn(player);
}

void Respawner::step(Instance& players, double dt, const SpawnFn& spawn) {
    // Start a timer for each newly dead character.
    for (const auto& player : players.children()) {
        if (!player->is_a("Player")) continue;
        std::shared_ptr<Instance> character = std::get<InstanceRef>(player->get("Character", Access::Engine)).lock();
        if (!character) continue;
        Instance* humanoid = find_humanoid(*character);
        if (!humanoid || get_state(*humanoid) != HumanoidState::Dead) continue;
        bool known = std::any_of(waiting_.begin(), waiting_.end(),
                                 [&](const Waiting& w) { return w.character.lock() == character; });
        if (!known) waiting_.push_back({player, character, 0});
    }

    const double respawn_time = std::get<double>(players.get("RespawnTime", Access::Engine));
    const bool auto_loads = std::get<bool>(players.get("CharacterAutoLoads", Access::Engine));
    std::vector<std::shared_ptr<Instance>> due;
    std::erase_if(waiting_, [&](Waiting& w) {
        std::shared_ptr<Instance> player = w.player.lock();
        // Gone, or already given a new character (a script called LoadCharacter).
        if (!player || player->parent() != &players) return true;
        if (std::get<InstanceRef>(player->get("Character", Access::Engine)).lock() != w.character.lock()) return true;
        w.seconds += dt;
        if (w.seconds < respawn_time || !auto_loads) return false;
        due.push_back(player);
        return true;
    });
    // Spawned after the scan, so spawn may change Players freely.
    for (const auto& player : due) load_character(*player, spawn);
}

}  // namespace goblocks::characters
