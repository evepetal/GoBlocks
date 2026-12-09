// Player input while playing: the keyboard and mouse over the 3D view, and
// gamepads, handed to the client world's InputHost (engine/input), which
// gives them to UserInputService and ContextActionService.
//
// Keys reach scripts only while the 3D view has focus and no text field
// has the keyboard; mouse presses only while the pointer is over the view.
// Releases always get through, so nothing a script saw go down stays down.
// The editor's own shortcuts (F5, the camera keys) keep working, and
// scripts see those keys too, as in Studio.
#include "editor.hpp"

#include <imgui.h>

#include <cmath>
#include <iterator>

namespace goblocks::editor {

namespace {

// Dear ImGui keys and the Enum.KeyCode number each one reports. Letters,
// digits, F keys and keypad digits are runs and are handled in key_code().
struct KeyPair {
    ImGuiKey key;
    int32_t code;
};
constexpr KeyPair kKeys[] = {
    {ImGuiKey_Space, 32}, {ImGuiKey_Enter, 13}, {ImGuiKey_Escape, 27}, {ImGuiKey_Backspace, 8},
    {ImGuiKey_Tab, 9}, {ImGuiKey_Delete, 127}, {ImGuiKey_Insert, 277}, {ImGuiKey_Home, 278},
    {ImGuiKey_End, 279}, {ImGuiKey_PageUp, 280}, {ImGuiKey_PageDown, 281}, {ImGuiKey_UpArrow, 273},
    {ImGuiKey_DownArrow, 274}, {ImGuiKey_RightArrow, 275}, {ImGuiKey_LeftArrow, 276},
    {ImGuiKey_LeftShift, 304}, {ImGuiKey_RightShift, 303}, {ImGuiKey_LeftCtrl, 306},
    {ImGuiKey_RightCtrl, 305}, {ImGuiKey_LeftAlt, 308}, {ImGuiKey_RightAlt, 307},
    {ImGuiKey_LeftSuper, 311}, {ImGuiKey_RightSuper, 312}, {ImGuiKey_CapsLock, 301},
    {ImGuiKey_ScrollLock, 302}, {ImGuiKey_NumLock, 300}, {ImGuiKey_PrintScreen, 316},
    {ImGuiKey_Pause, 19}, {ImGuiKey_Menu, 319}, {ImGuiKey_Apostrophe, 39}, {ImGuiKey_Comma, 44},
    {ImGuiKey_Minus, 45}, {ImGuiKey_Period, 46}, {ImGuiKey_Slash, 47}, {ImGuiKey_Semicolon, 59},
    {ImGuiKey_Equal, 61}, {ImGuiKey_LeftBracket, 91}, {ImGuiKey_Backslash, 92},
    {ImGuiKey_RightBracket, 93}, {ImGuiKey_GraveAccent, 96}, {ImGuiKey_KeypadDecimal, 266},
    {ImGuiKey_KeypadDivide, 267}, {ImGuiKey_KeypadMultiply, 268}, {ImGuiKey_KeypadSubtract, 269},
    {ImGuiKey_KeypadAdd, 270}, {ImGuiKey_KeypadEnter, 271}, {ImGuiKey_KeypadEqual, 272},
};

// Calls f(key, code) for every key scripts can see.
template <class F>
void each_key(F f) {
    for (int i = 0; i < 26; ++i) f(ImGuiKey(ImGuiKey_A + i), 97 + i);       // A..Z
    for (int i = 0; i < 10; ++i) f(ImGuiKey(ImGuiKey_0 + i), 48 + i);       // Zero..Nine
    for (int i = 0; i < 12; ++i) f(ImGuiKey(ImGuiKey_F1 + i), 282 + i);     // F1..F12
    for (int i = 0; i < 10; ++i) f(ImGuiKey(ImGuiKey_Keypad0 + i), 256 + i);  // KeypadZero..Nine
    for (const KeyPair& k : kKeys) f(k.key, k.code);
}

// SDL gamepad buttons and their Enum.KeyCode numbers. SDL names buttons by
// position (south, east...), which matches the reference engine's Xbox
// layout names: south is A.
int32_t button_code(Uint8 button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return 1002;           // ButtonA
    case SDL_GAMEPAD_BUTTON_EAST: return 1003;            // ButtonB
    case SDL_GAMEPAD_BUTTON_WEST: return 1000;            // ButtonX
    case SDL_GAMEPAD_BUTTON_NORTH: return 1001;           // ButtonY
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return 1005;   // ButtonL1
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return 1004;  // ButtonR1
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return 1009;      // ButtonL3
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return 1008;     // ButtonR3
    case SDL_GAMEPAD_BUTTON_START: return 1010;           // ButtonStart
    case SDL_GAMEPAD_BUTTON_BACK: return 1011;            // ButtonSelect
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return 1014;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return 1015;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return 1012;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return 1013;
    default: return -1;
    }
}

float axis(SDL_Gamepad* pad, SDL_GamepadAxis a) { return SDL_GetGamepadAxis(pad, a) / 32767.0f; }

}  // namespace

void Editor::play_input(float origin_x, float origin_y, bool hovered, bool focused) {
    if (!client_input_) return;
    input::InputHost& in = *client_input_;
    ImGuiIO& io = ImGui::GetIO();
    const float x = io.MousePos.x - origin_x, y = io.MousePos.y - origin_y;

    const bool keys_on = focused && !io.WantTextInput;
    each_key([&](ImGuiKey key, int32_t code) {
        if (keys_on && ImGui::IsKeyPressed(key, false)) in.key(code, true);
        if (ImGui::IsKeyReleased(key)) in.key(code, false);
    });

    if (hovered) {
        in.mouse_move(x, y);
        if (io.MouseWheel != 0) in.wheel(x, y, io.MouseWheel);
    }
    for (int b = 0; b < 3; ++b) {
        // ImGui counts left, right, middle; so does Enum.UserInputType.
        if (hovered && ImGui::IsMouseClicked(b)) in.mouse_button(b + 1, true, x, y);
        if (ImGui::IsMouseReleased(b)) in.mouse_button(b + 1, false, x, y);
    }
}

void Editor::gamepad_event(const SDL_Event& e) {
    // Which of our slots (Gamepad1..8) a device is in, or -1.
    auto slot_of = [this](SDL_JoystickID id) {
        for (int i = 0; i < input::kMaxGamepads; ++i)
            if (gamepads_[i] && SDL_GetGamepadID(gamepads_[i]) == id) return i;
        return -1;
    };
    switch (e.type) {
    case SDL_EVENT_GAMEPAD_ADDED: {
        if (slot_of(e.gdevice.which) >= 0) return;
        for (int i = 0; i < input::kMaxGamepads; ++i) {
            if (gamepads_[i]) continue;
            gamepads_[i] = SDL_OpenGamepad(e.gdevice.which);
            if (gamepads_[i] && client_input_) client_input_->gamepad_connected(i, true);
            return;
        }
        return;  // more than eight pads: the rest are ignored
    }
    case SDL_EVENT_GAMEPAD_REMOVED: {
        int i = slot_of(e.gdevice.which);
        if (i < 0) return;
        if (client_input_) client_input_->gamepad_connected(i, false);
        SDL_CloseGamepad(gamepads_[i]);
        gamepads_[i] = nullptr;
        return;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        int i = slot_of(e.gbutton.which);
        int32_t code = button_code(e.gbutton.button);
        if (i >= 0 && code >= 0 && client_input_) client_input_->gamepad_button(i, code, e.gbutton.down);
        return;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int i = slot_of(e.gaxis.which);
        if (i < 0 || !client_input_) return;
        SDL_Gamepad* pad = gamepads_[i];
        // Sticks report x and y together, y up (SDL's y points down);
        // triggers report their pull in z, from 0 to 1.
        switch (e.gaxis.axis) {
        case SDL_GAMEPAD_AXIS_LEFTX:
        case SDL_GAMEPAD_AXIS_LEFTY:
            client_input_->gamepad_axis(i, 1016, axis(pad, SDL_GAMEPAD_AXIS_LEFTX), -axis(pad, SDL_GAMEPAD_AXIS_LEFTY), 0);
            break;
        case SDL_GAMEPAD_AXIS_RIGHTX:
        case SDL_GAMEPAD_AXIS_RIGHTY:
            client_input_->gamepad_axis(i, 1017, axis(pad, SDL_GAMEPAD_AXIS_RIGHTX), -axis(pad, SDL_GAMEPAD_AXIS_RIGHTY), 0);
            break;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
            client_input_->gamepad_axis(i, 1007, 0, 0, axis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));  // ButtonL2
            break;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
            client_input_->gamepad_axis(i, 1006, 0, 0, axis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));  // ButtonR2
            break;
        default: break;
        }
        return;
    }
    default: return;
    }
}

void Editor::connect_play_gamepads() {
    for (int i = 0; i < input::kMaxGamepads; ++i)
        if (gamepads_[i]) client_input_->gamepad_connected(i, true);
}

}  // namespace goblocks::editor
