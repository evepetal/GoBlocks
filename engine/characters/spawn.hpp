// Putting a player's character into the world when Play starts.
#pragma once

#include <memory>

#include "rig_presets.hpp"

namespace goblocks::characters {

// Builds the preset's rig, names it after the player, stands it on the first
// enabled SpawnLocation under Workspace (or at the origin when there is
// none), adds it to Workspace and sets Player.Character, Humanoid.RootPart
// and Workspace.CurrentCamera's subject and type, so the camera follows it
// (follow_camera.hpp). Copies the children of
// StarterPlayer.StarterCharacterScripts into the character before it joins
// the place. `game` is the DataModel the player belongs to.
// Returns the character Model, or nullptr when the place has no Workspace.
//
// Respawning and Player:LoadCharacter call this through respawn.hpp.
std::shared_ptr<Instance> spawn_character(Instance& game, Instance& player, RigPreset preset);

// The same, with the rig the place chose in Avatar Settings:
// StarterPlayer.CharacterRig (Blocky, Jointed or Custom). Custom spawns a
// copy of the Model StarterPlayer.StarterCharacter when it has a Humanoid and
// a HumanoidRootPart, and a Jointed rig when it does not.
std::shared_ptr<Instance> spawn_character(Instance& game, Instance& player);

}  // namespace goblocks::characters
