// Player input for one script VM: UserInputService, ContextActionService
// and InputObject as scripts see them (docs/design/0016-player-input.md).
//
// The embedder (the editor while playing) makes one InputHost per VM before
// the VM's scripts start, then reports input with the calls below. Each call
// updates what is held, hands an InputObject to the bound
// ContextActionService actions and fires UserInputService's events at once.
//
// Codes are Enum numbers (Enum.KeyCode, Enum.UserInputType), so callers
// translate their own key codes (SDL, a test) into those. No window system
// types cross this header.
//
// Lifetime: destroy the host after its ScriptVM, or together with it. The
// host makes no Luau calls in its destructor.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/instance.hpp"
#include "engine/core/signal.hpp"

namespace goblocks::script {
class ScriptVM;
}

namespace goblocks::input {

class ActionSystem;  // input_actions.hpp: InputContext, InputAction, InputBinding

// Enum.UserInputType numbers the host uses.
namespace input_type {
constexpr int32_t MouseButton1 = 0;
constexpr int32_t MouseButton2 = 1;
constexpr int32_t MouseButton3 = 2;
constexpr int32_t MouseWheel = 3;
constexpr int32_t MouseMovement = 4;
constexpr int32_t Keyboard = 8;
constexpr int32_t Gamepad1 = 12;  // Gamepad2..8 follow (13..19)
constexpr int32_t None = 22;
}  // namespace input_type

// Enum.UserInputState numbers.
namespace input_state {
constexpr int32_t Begin = 0;
constexpr int32_t Change = 1;
constexpr int32_t End = 2;
constexpr int32_t Cancel = 3;
constexpr int32_t None = 4;
}  // namespace input_state

constexpr int kMaxGamepads = 8;

struct Vec2 {
    float x = 0, y = 0;
};

class InputHost {
public:
    // Installs the UserInputService and ContextActionService methods and
    // events in `vm` and makes both services in its game. Call before the
    // VM runs scripts.
    static std::shared_ptr<InputHost> install(script::ScriptVM& vm);
    ~InputHost();
    InputHost(const InputHost&) = delete;
    InputHost& operator=(const InputHost&) = delete;

    // ---- reporting input ----
    // A key (Enum.KeyCode) went down or up. Repeats of a held key are ignored.
    void key(int32_t key_code, bool down);
    // Mouse button 1, 2 or 3 at (x, y) pixels from the top left of the view.
    void mouse_button(int button, bool down, float x, float y);
    // The pointer is at (x, y). Call every frame while it is over the view:
    // an event fires only when it moved.
    void mouse_move(float x, float y);
    // The wheel turned by `amount` notches (positive is away from the user).
    void wheel(float x, float y, float amount);
    // Gamepad `pad` (0 is Gamepad1) appeared or went away.
    void gamepad_connected(int pad, bool connected);
    // A gamepad button (Enum.KeyCode ButtonA, DPadUp...) went down or up.
    void gamepad_button(int pad, int32_t key_code, bool down);
    // A stick (Thumbstick1/2, x and y from -1 to 1, y up) or trigger
    // (ButtonL2/R2, z from 0 to 1) moved.
    void gamepad_axis(int pad, int32_t key_code, float x, float y, float z);
    // Ends every held key, button and stick, as when the view loses focus.
    void release_all();

    // ---- what is held (UserInputService reads these) ----
    bool key_down(int32_t key_code) const { return keys_.count(key_code) != 0; }
    const std::set<int32_t>& keys() const { return keys_; }
    // The InputObject of each held key, in KeyCode order (GetKeysPressed).
    std::vector<std::shared_ptr<Instance>> held_key_objects();
    bool mouse_down(int button) const { return button >= 1 && button <= 3 && buttons_[button - 1]; }
    Vec2 mouse_location() const { return mouse_; }
    Vec2 mouse_delta() const { return mouse_delta_; }
    bool gamepad_connected(int pad) const { return pad >= 0 && pad < kMaxGamepads && pads_[pad].connected; }
    bool gamepad_button_down(int pad, int32_t key_code) const;
    // The pad's InputObject for each button and stick it has reported, in
    // KeyCode order (GetGamepadState).
    std::vector<std::shared_ptr<Instance>> gamepad_state(int pad) const;

    // ---- events (UserInputService) ----
    // Each passes the InputObject and gameProcessedEvent.
    Signal<std::shared_ptr<Instance>, bool> input_began, input_changed, input_ended;
    // Each passes the Enum.UserInputType of the pad.
    Signal<Value> gamepad_added, gamepad_removed;

    // The VM's services (made by install).
    Instance& user_input_service() const { return *uis_; }

    // ---- ContextActionService (context_actions.cpp) ----
    struct Action {
        std::string name;
        int32_t priority = 2000;  // Enum.ContextActionPriority.Medium
        uint64_t order = 0;       // later binds win ties
        std::vector<std::pair<bool, int32_t>> inputs;  // (is KeyCode, value); else a UserInputType
        uint32_t run = 0;         // the script run that bound it
    };
    std::vector<Action>& actions() { return actions_; }
    uint64_t next_order() { return ++order_; }
    script::ScriptVM* vm() const;
    // Calls the bound action's function with (name, state, object) and
    // returns true when it passed the input on (ContextActionResult.Pass).
    bool call_action(const Action& a, int32_t state, const std::shared_ptr<Instance>& object);
    // Cancels whatever the action has held, as UnbindAction does.
    void cancel_action(const Action& a);

    // ---- the Input Action System (input_actions.cpp) ----
    ActionSystem& action_system() { return *action_system_; }

private:
    explicit InputHost(script::ScriptVM& vm);
    struct Pad {
        bool connected = false;
        std::map<int32_t, std::shared_ptr<Instance>> objects;  // KeyCode -> its InputObject
    };
    // The InputObject for one source, made on first use and then reused, as
    // the reference engine reuses one object for a press from Begin to End.
    std::shared_ptr<Instance> object(int32_t type, int32_t key_code);
    // Sets the state, offers the object to the bound actions (highest
    // priority first) and fires the UserInputService event.
    void fire(const std::shared_ptr<Instance>& obj, int32_t state);
    bool matches(const Action& a, const Instance& obj) const;
    // Hands the input to the Input Action System and updates its actions.
    void feed_action_system(const Instance& obj, int32_t state);

    script::ScriptVM* vm_;
    std::weak_ptr<int> vm_alive_;
    std::shared_ptr<Instance> uis_, cas_;
    std::set<int32_t> keys_;
    std::array<bool, 3> buttons_{};
    Vec2 mouse_, mouse_delta_;
    bool mouse_known_ = false;
    std::array<Pad, kMaxGamepads> pads_;
    std::map<std::pair<int32_t, int32_t>, std::shared_ptr<Instance>> objects_;
    std::vector<Action> actions_;
    uint64_t order_ = 0;
    std::unique_ptr<ActionSystem> action_system_;
};

}  // namespace goblocks::input
