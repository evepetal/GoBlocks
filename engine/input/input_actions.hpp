// Private to engine/input: the Input Action System's state for one VM
// (docs/design/0017-input-action-system.md). InputContext, InputAction and
// InputBinding are ordinary instances; this keeps what they cannot hold as
// properties: the raw value of each input, each action's state and events,
// and each binding's last value.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "engine/core/instance.hpp"
#include "engine/core/signal.hpp"

struct lua_State;

namespace goblocks::input {

class ActionSystem {
public:
    // One binding of an action, or (key nullptr) InputAction:Fire.
    struct BindingState {
        Value computed;              // from input, at the last update
        std::optional<Value> fired;  // from Fire, until input changes `computed`
        bool pressed = false;        // Bool actions: past PressedThreshold, not yet below ReleasedThreshold
        uint64_t since = 0;          // when it last left the default; the latest wins
    };
    struct ActionState {
        Value state;  // Nil until first resolved; GetState then gives the type's default
        Signal<> pressed, released;
        Signal<Value> state_changed;
        std::map<const Instance*, BindingState> bindings;
    };

    // The input `code` (an Enum.KeyCode) now reads `raw`: x is 1 for a held
    // key or button, the amount for a trigger; x and y for a stick or the
    // pointer. Zero when let go.
    void set_input(int32_t code, Vector3 raw);
    // Recomputes every action under an InputContext in `game` from the raw
    // inputs and fires the events of those whose state changed.
    void update(Instance& game);
    // Sets a binding's value as InputBinding:Fire (or, with binding nullptr,
    // InputAction:Fire) does, and fires the action's events if it changed.
    void fire(const std::shared_ptr<Instance>& action, const Instance* binding, Value value);

    // The state kept for `action`, made on first use.
    std::shared_ptr<ActionState> state_of(const std::shared_ptr<Instance>& action);
    // The action's state, or its type's default before any input.
    Value current(const std::shared_ptr<Instance>& action);

private:
    struct Change {
        std::shared_ptr<ActionState> st;
        Value before, after;
        bool is_default_before, is_default_after;
    };
    // Recomputes the action's bindings from the raw inputs, skipping masked codes.
    void refresh_bindings(Instance& action, ActionState& st, const std::set<int32_t>& masked);
    // Picks the action's state from its bindings; records a Change if it moved.
    void resolve(Instance& action, const std::shared_ptr<ActionState>& st, bool enabled, std::vector<Change>& changes);
    Value binding_value(const Instance& binding, int32_t type, const std::set<int32_t>& masked, BindingState& bs) const;
    Vector3 raw(int32_t code, const std::set<int32_t>& masked) const;
    static void fire_changes(const std::vector<Change>& changes);

    std::map<int32_t, Vector3> raw_;
    std::map<const Instance*, std::pair<std::weak_ptr<Instance>, std::shared_ptr<ActionState>>> actions_;
    uint64_t clock_ = 0;
};

// The default state of an Enum.InputActionType: false, 0, a zero vector or
// an identity CFrame.
Value default_state(int32_t action_type);

// input_actions.cpp: InputAction and InputBinding methods and events.
void register_input_actions(lua_State* L);

}  // namespace goblocks::input
