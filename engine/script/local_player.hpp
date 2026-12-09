// The local player that play mode adds to the running copy of a place, so
// LocalScripts have somewhere to run. Until play mode gets separate server
// and client worlds (plan, M7), one world plays both sides and this is its
// only player.
#pragma once

#include <memory>

#include "engine/core/instance.hpp"

namespace goblocks::script {

// Adds a Player named "Player1" under the place's Players service, with
// PlayerScripts, PlayerGui and Backpack, and sets Players.LocalPlayer.
// Copies the children of StarterPlayer.StarterPlayerScripts into
// PlayerScripts, of StarterGui into PlayerGui and of StarterPack into
// Backpack, as the reference engine does when a player joins. Returns the
// player, or nullptr when the place has no Players service.
//
// Not done yet: the character (and so StarterCharacterScripts), which comes
// with the default character task. The reference engine copies StarterGui
// and StarterPack again on each respawn; with no character there is no
// respawn, so they are copied once, when the player joins.
std::shared_ptr<Instance> add_local_player(Instance& game);

}  // namespace goblocks::script
