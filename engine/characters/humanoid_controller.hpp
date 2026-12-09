// Moving a Humanoid's character: walking, jumping and turning.
//
// Called once per Play step on the server, just before physics steps. The
// controller does not move parts itself: it sets the character's root part
// velocity and keeps it upright, and physics does the colliding.
#pragma once

#include "../core/instance.hpp"

namespace goblocks::characters {

struct HumanoidStatus {
    bool on_floor = false;    // the feet are on something solid
    float vertical_speed = 0; // root part's Y velocity in studs per second
};

// Moves one Humanoid for `dt` seconds. `workspace` is searched for floors.
//   - walks at Humanoid.WalkSpeed toward MoveDirection (a world direction,
//     length 0 to 1; a longer one is shortened to 1);
//   - jumps when Humanoid.Jump is set and the feet are on the floor, with
//     JumpPower (UseJumpPower) or enough speed to rise JumpHeight, then
//     clears Jump;
//   - when AutoRotate is on, turns to face the way it walks;
//   - writes Humanoid.FloorMaterial.
// First updates the Humanoid's state (humanoid_state.hpp) from where it
// stands. Does not move a Humanoid with no RootPart, an Anchored root part,
// or a state it does not walk in (Dead, Physics, Seated, PlatformStanding,
// Ragdoll, FallingDown); the returned status still says where it stands.
HumanoidStatus step_humanoid(Instance& humanoid, Instance& workspace, double dt);

// step_humanoid for every Humanoid in a character Model under `workspace`.
void step_humanoids(Instance& workspace, double dt);

}  // namespace goblocks::characters
