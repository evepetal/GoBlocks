// Respawning players after their character dies (design note 0017).
//
// The Respawner does not build bodies: it is handed the spawn function
// (spawn_character from the default character task) and only decides when
// to call it, from Players.RespawnTime and Players.CharacterAutoLoads.
#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "../core/instance.hpp"

namespace goblocks::characters {

// Builds a new character for a player and sets Player.Character.
using SpawnFn = std::function<void(Instance& player)>;

// The first Humanoid directly inside a character, or nullptr.
Instance* find_humanoid(const Instance& character);

// Player:LoadCharacter: sets Player.Character to nil (scripts see
// CharacterRemoving), detaches the old body, then calls spawn (scripts see
// CharacterAdded when spawn sets Player.Character).
void load_character(Instance& player, const SpawnFn& spawn);

class Respawner {
public:
    // Once per Play step on the server, after the humanoids have been
    // stepped. A player whose character's Humanoid is Dead gets a new
    // character RespawnTime seconds later, if CharacterAutoLoads is on.
    void step(Instance& players, double dt, const SpawnFn& spawn);

private:
    struct Waiting {
        std::weak_ptr<Instance> player;
        std::weak_ptr<Instance> character;  // the dead one
        double seconds = 0;
    };
    std::vector<Waiting> waiting_;
};

}  // namespace goblocks::characters
