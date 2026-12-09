// Humanoid states, health and death (design note 0017).
//
// The state lives on the Humanoid itself, in engine-only properties that
// scripts cannot see: State, DisabledStates (one bit per state) and
// RunSpeed (-1 when not Running). Play steps each Humanoid once per step
// with update_state; the script events (StateChanged, Died, Running...)
// come from those properties changing (engine/script/humanoid_api.cpp).
#pragma once

#include "../core/instance.hpp"

namespace goblocks::characters {

// Enum.HumanoidStateType, same numbers. 9 and 17 are unused.
enum class HumanoidState {
    FallingDown = 0,
    Ragdoll = 1,
    GettingUp = 2,
    Jumping = 3,
    Swimming = 4,
    Freefall = 5,
    Flying = 6,
    Landed = 7,
    Running = 8,
    RunningNoPhysics = 10,
    StrafingNoPhysics = 11,
    Climbing = 12,
    Seated = 13,
    PlatformStanding = 14,
    Dead = 15,
    Physics = 16,
    None = 18,
};

// What the rules need to know about a humanoid this step. The caller fills
// it from physics and the movement controller; the rules never touch
// physics themselves, so they can be tested alone.
struct StateInputs {
    bool on_floor = true;          // feet touching something
    double vertical_speed = 0;     // root part, studs/s, up is positive
    double horizontal_speed = 0;   // root part, studs/s
};

// Reading and writing the engine-only properties.
HumanoidState get_state(const Instance& humanoid);
void set_state(Instance& humanoid, HumanoidState state);  // no rules applied
bool state_enabled(const Instance& humanoid, HumanoidState state);
void set_state_enabled(Instance& humanoid, HumanoidState state, bool enabled);

// The state the humanoid should be in after this step, from its current
// state, its properties (Health, Jump, Sit, PlatformStand,
// EvaluateStateMachine, RequiresNeck) and the inputs. Changes nothing.
// Dead is final; a disabled state is never entered.
HumanoidState next_state(const Instance& humanoid, const StateInputs& in);

// One Play step for one Humanoid: clamps Health to [0, MaxHealth], moves
// to next_state, updates RunSpeed, and on entering Dead sets Health to 0
// and (with BreakJointsOnDeath) breaks the character's joints. Also
// handles a death a script caused with ChangeState(Dead).
void update_state(Instance& humanoid, const StateInputs& in);

// The rule RequiresNeck uses: false when the humanoid's model has a part
// named Head and no joint named Neck holds it. Unverified (note 0017).
bool neck_intact(const Instance& humanoid);

// Detaches every JointInstance and WeldConstraint inside the humanoid's
// model, so the body falls apart.
void break_joints(Instance& humanoid);

}  // namespace goblocks::characters
