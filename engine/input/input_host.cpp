// InputHost: what is held, the InputObjects, firing input to scripts, and
// the UserInputService methods and events. ContextActionService is in
// context_actions.cpp. Behaviour follows the Creator Hub pages for
// UserInputService and InputObject.
#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <iterator>
#include <new>

#include "engine/core/reflection.hpp"
#include "engine/script/bindings.hpp"
#include "engine/script/luau_util.hpp"
#include "engine/script/script_vm.hpp"
#include "engine/script/signals.hpp"
#include "host_registry.hpp"
#include "input_actions.hpp"

namespace goblocks::input {

namespace {

constexpr const char* kHostKey = "GoBlocks.InputHost";

// The registry keeps the host alive for as long as the VM lives, so a
// binding can never reach a freed host.
struct HostBox {
    std::shared_ptr<InputHost> host;
};

// An enum value whose name pointer is the reflection table's own.
EnumValue enum_value(const char* enum_name, int32_t value) {
    const api::EnumInfo* e = Reflection::get().find_enum(enum_name);
    return EnumValue{e ? e->name : enum_name, value};
}

int32_t enum_of(const Instance& obj, const char* prop) {
    Value v = obj.get(prop, Access::Engine);
    const EnumValue* e = std::get_if<EnumValue>(&v);
    return e ? e->value : -1;
}

// Finds or makes a service of `game`, as game:GetService does.
std::shared_ptr<Instance> service(Instance& game, const char* class_name) {
    for (const auto& c : game.children())
        if (c->class_name() == class_name) return c;
    auto s = Instance::create(class_name, Access::Engine);
    s->set_parent(&game);
    return s;
}

// Enum.UserInputType.GamepadN for pad index n.
int32_t pad_type(int pad) { return input_type::Gamepad1 + pad; }
// The pad index of a Gamepad1..8 enum argument, or -1.
int check_pad(lua_State* L, int idx) {
    const api::EnumInfo* e = Reflection::get().find_enum("UserInputType");
    EnumValue v;
    if (!e || !script::resolve_enum(L, idx, *e, v)) luaL_typeerrorL(L, idx, "Enum.UserInputType");
    int pad = v.value - input_type::Gamepad1;
    return pad >= 0 && pad < kMaxGamepads ? pad : -1;
}
int32_t check_key_code(lua_State* L, int idx) {
    const api::EnumInfo* e = Reflection::get().find_enum("KeyCode");
    EnumValue v;
    if (!e || !script::resolve_enum(L, idx, *e, v)) luaL_typeerrorL(L, idx, "Enum.KeyCode");
    return v.value;
}

void push_objects(lua_State* L, const std::vector<std::shared_ptr<Instance>>& list) {
    lua_createtable(L, int(list.size()), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        script::push_instance(L, list[i].get());
        lua_rawseti(L, -2, int(i + 1));
    }
}

// ---- UserInputService methods (index 1 is the service) ----

int m_is_key_down(lua_State* L) {
    lua_pushboolean(L, host_of(L).key_down(check_key_code(L, 2)));
    return 1;
}
int m_get_keys_pressed(lua_State* L) {
    // The InputObjects of the held keys, not their KeyCodes.
    push_objects(L, host_of(L).held_key_objects());
    return 1;
}
int m_is_mouse_button_pressed(lua_State* L) {
    const api::EnumInfo* e = Reflection::get().find_enum("UserInputType");
    EnumValue v;
    if (!e || !script::resolve_enum(L, 2, *e, v)) luaL_typeerrorL(L, 2, "Enum.UserInputType");
    lua_pushboolean(L, host_of(L).mouse_down(v.value - input_type::MouseButton1 + 1));
    return 1;
}
int m_get_mouse_buttons_pressed(lua_State* L) {
    InputHost& h = host_of(L);
    lua_createtable(L, 3, 0);
    int n = 0;
    for (int b = 1; b <= 3; ++b) {
        if (!h.mouse_down(b)) continue;
        script::push_enum_item(L, "UserInputType", input_type::MouseButton1 + b - 1);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}
int m_get_mouse_location(lua_State* L) {
    Vec2 p = host_of(L).mouse_location();
    script::push_value(L, Value(Vector2{p.x, p.y}));
    return 1;
}
int m_get_mouse_delta(lua_State* L) {
    Vec2 d = host_of(L).mouse_delta();
    script::push_value(L, Value(Vector2{d.x, d.y}));
    return 1;
}
int m_get_connected_gamepads(lua_State* L) {
    InputHost& h = host_of(L);
    lua_createtable(L, 0, 0);
    int n = 0;
    for (int pad = 0; pad < kMaxGamepads; ++pad) {
        if (!h.gamepad_connected(pad)) continue;
        script::push_enum_item(L, "UserInputType", pad_type(pad));
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}
int m_get_gamepad_connected(lua_State* L) {
    lua_pushboolean(L, host_of(L).gamepad_connected(check_pad(L, 2)));
    return 1;
}
int m_get_gamepad_state(lua_State* L) {
    push_objects(L, host_of(L).gamepad_state(check_pad(L, 2)));
    return 1;
}
int m_is_gamepad_button_down(lua_State* L) {
    int pad = check_pad(L, 2);
    lua_pushboolean(L, host_of(L).gamepad_button_down(pad, check_key_code(L, 3)));
    return 1;
}
// Every button the reference engine lists for a standard gamepad; GoBlocks
// reports these for every connected pad.
int m_get_supported_gamepad_key_codes(lua_State* L) {
    check_pad(L, 2);
    static const int32_t kCodes[] = {1000, 1001, 1002, 1003, 1004, 1005, 1006, 1007, 1008, 1009, 1010,
                                     1011, 1012, 1013, 1014, 1015, 1016, 1017};  // ButtonX .. Thumbstick2
    lua_createtable(L, int(std::size(kCodes)), 0);
    for (size_t i = 0; i < std::size(kCodes); ++i) {
        script::push_enum_item(L, "KeyCode", kCodes[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}
int m_gamepad_supports(lua_State* L) {
    int pad = check_pad(L, 2);
    int32_t code = check_key_code(L, 3);
    lua_pushboolean(L, host_of(L).gamepad_connected(pad) && code >= 1000 && code <= 1017);
    return 1;
}
// The pads that may drive GUI navigation: GoBlocks lets any connected pad.
int m_get_navigation_gamepads(lua_State* L) { return m_get_connected_gamepads(L); }
int m_get_focused_text_box(lua_State* L) {
    lua_pushnil(L);  // no TextBox focus yet
    return 1;
}

const luaL_Reg kServiceMethods[] = {
    {"IsKeyDown", m_is_key_down},
    {"GetKeysPressed", m_get_keys_pressed},
    {"IsMouseButtonPressed", m_is_mouse_button_pressed},
    {"GetMouseButtonsPressed", m_get_mouse_buttons_pressed},
    {"GetMouseLocation", m_get_mouse_location},
    {"GetMouseDelta", m_get_mouse_delta},
    {"GetConnectedGamepads", m_get_connected_gamepads},
    {"GetGamepadConnected", m_get_gamepad_connected},
    {"GetGamepadState", m_get_gamepad_state},
    {"IsGamepadButtonDown", m_is_gamepad_button_down},
    {"GetSupportedGamepadKeyCodes", m_get_supported_gamepad_key_codes},
    {"GamepadSupports", m_gamepad_supports},
    {"GetNavigationGamepads", m_get_navigation_gamepads},
    {"GetFocusedTextBox", m_get_focused_text_box},
    {nullptr, nullptr}};

// Adds an event of the UserInputService class that pushes one of the
// host's signals.
template <class Sig>
void add_event(lua_State* L, const char* name, Sig InputHost::* member) {
    script::add_class_event(L, "UserInputService", name, [name, member](lua_State* L, const std::shared_ptr<Instance>&) {
        InputHost& h = host_of(L);
        // The registry box owns the host; the signal value only needs it to
        // outlive the connection, which the box already guarantees.
        script::push_signal(L, name, h.*member, nullptr);
    });
}

}  // namespace

InputHost& host_of(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kHostKey);
    auto* box = static_cast<HostBox*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    if (!box || !box->host) luaL_error(L, "input is not available in this VM");
    return *box->host;
}

std::shared_ptr<InputHost> InputHost::install(script::ScriptVM& vm) {
    std::shared_ptr<InputHost> host(new InputHost(vm));
    lua_State* L = vm.state();
    void* p = lua_newuserdatadtor(L, sizeof(HostBox), [](lua_State*, void* b) { static_cast<HostBox*>(b)->~HostBox(); });
    new (p) HostBox{host};
    lua_setfield(L, LUA_REGISTRYINDEX, kHostKey);

    script::add_class_methods(L, "UserInputService", kServiceMethods);
    add_event(L, "InputBegan", &InputHost::input_began);
    add_event(L, "InputChanged", &InputHost::input_changed);
    add_event(L, "InputEnded", &InputHost::input_ended);
    add_event(L, "GamepadConnected", &InputHost::gamepad_added);
    add_event(L, "GamepadDisconnected", &InputHost::gamepad_removed);
    register_context_actions(L);
    register_input_actions(L);
    return host;
}

InputHost::InputHost(script::ScriptVM& vm)
    : vm_(&vm), vm_alive_(vm.alive_token()), action_system_(std::make_unique<ActionSystem>()) {
    uis_ = service(*vm.game(), "UserInputService");
    cas_ = service(*vm.game(), "ContextActionService");
}

InputHost::~InputHost() = default;

script::ScriptVM* InputHost::vm() const { return vm_alive_.expired() ? nullptr : vm_; }

std::shared_ptr<Instance> InputHost::object(int32_t type, int32_t key_code) {
    auto& slot = objects_[{type, key_code}];
    if (!slot) {
        slot = Instance::create("InputObject", Access::Engine);
        slot->set("UserInputType", enum_value("UserInputType", type), Access::Engine);
        slot->set("KeyCode", enum_value("KeyCode", key_code), Access::Engine);
    }
    return slot;
}

bool InputHost::matches(const Action& a, const Instance& obj) const {
    const int32_t code = enum_of(obj, "KeyCode"), type = enum_of(obj, "UserInputType");
    for (const auto& [is_key, value] : a.inputs)
        if (is_key ? (value == code && code != 0) : value == type) return true;
    return false;
}

void InputHost::fire(const std::shared_ptr<Instance>& obj, int32_t state) {
    obj->set("UserInputState", enum_value("UserInputState", state), Access::Engine);
    // Actions first, highest priority down and the latest bind first within
    // a priority; the first one that does not pass sinks the input.
    bool sunk = false;
    if (vm()) {
        std::vector<Action> order;
        for (const Action& a : actions_)
            if (matches(a, *obj)) order.push_back(a);
        std::sort(order.begin(), order.end(), [](const Action& x, const Action& y) {
            return x.priority != y.priority ? x.priority > y.priority : x.order > y.order;
        });
        for (const Action& a : order)
            if (!call_action(a, state, obj)) {
                sunk = true;
                break;
            }
    }
    // Then the Input Action System, which keeps a raw value per KeyCode.
    feed_action_system(*obj, state);
    // gameProcessedEvent is true when an action sank the input (the
    // InputBegan page: "also true for input events connected via
    // ContextActionService").
    if (state == input_state::Begin) input_began.fire(obj, sunk);
    else if (state == input_state::Change) input_changed.fire(obj, sunk);
    else input_ended.fire(obj, sunk);
}

void InputHost::feed_action_system(const Instance& obj, int32_t state) {
    const int32_t type = enum_of(obj, "UserInputType"), code = enum_of(obj, "KeyCode");
    const bool held = state == input_state::Begin || state == input_state::Change;
    const Vector3 pos = std::get<Vector3>(obj.get("Position", Access::Engine));
    if (type == input_type::MouseMovement) {
        action_system_->set_input(1033, {pos.x, pos.y, 0});  // KeyCode.MousePosition
    } else if (type >= input_type::MouseButton1 && type <= input_type::MouseButton3) {
        action_system_->set_input(1026 + type, {held ? 1.0f : 0.0f, 0, 0});  // MouseLeftButton...
    } else if (code == 1016 || code == 1017) {  // Thumbstick1, Thumbstick2
        action_system_->set_input(code, {pos.x, pos.y, 0});
    } else if ((code == 1006 || code == 1007) && state == input_state::Change) {  // trigger amounts
        action_system_->set_input(code, {pos.z, 0, 0});
    } else if (code != 0) {
        action_system_->set_input(code, {held ? 1.0f : 0.0f, 0, 0});
    }
    if (script::ScriptVM* v = vm()) action_system_->update(*v->game());
}

void InputHost::key(int32_t key_code, bool down) {
    if (down == key_down(key_code)) return;  // key repeat, or a release we never saw begin
    if (down) keys_.insert(key_code);
    else keys_.erase(key_code);
    auto obj = object(input_type::Keyboard, key_code);
    obj->set("Position", Vector3{mouse_.x, mouse_.y, 0}, Access::Engine);
    obj->set("Delta", Vector3{}, Access::Engine);
    fire(obj, down ? input_state::Begin : input_state::End);
}

void InputHost::mouse_button(int button, bool down, float x, float y) {
    if (button < 1 || button > 3 || buttons_[button - 1] == down) return;
    buttons_[button - 1] = down;
    mouse_move(x, y);
    // Mouse objects carry KeyCode Unknown (0, "None"), as in the reference engine.
    auto obj = object(input_type::MouseButton1 + button - 1, 0);
    obj->set("Position", Vector3{x, y, 0}, Access::Engine);
    obj->set("Delta", Vector3{}, Access::Engine);
    fire(obj, down ? input_state::Begin : input_state::End);
}

void InputHost::mouse_move(float x, float y) {
    Vec2 delta = mouse_known_ ? Vec2{x - mouse_.x, y - mouse_.y} : Vec2{};
    mouse_known_ = true;
    mouse_ = {x, y};
    mouse_delta_ = delta;
    if (delta.x == 0 && delta.y == 0) return;
    auto obj = object(input_type::MouseMovement, 0);
    obj->set("Position", Vector3{x, y, 0}, Access::Engine);
    obj->set("Delta", Vector3{delta.x, delta.y, 0}, Access::Engine);
    fire(obj, input_state::Change);
}

void InputHost::wheel(float x, float y, float amount) {
    if (amount == 0) return;
    mouse_move(x, y);
    // The wheel's turn is Position.Z (the InputObject page).
    auto obj = object(input_type::MouseWheel, 0);
    obj->set("Position", Vector3{x, y, amount}, Access::Engine);
    obj->set("Delta", Vector3{0, 0, amount}, Access::Engine);
    fire(obj, input_state::Change);
}

void InputHost::gamepad_connected(int pad, bool connected) {
    if (pad < 0 || pad >= kMaxGamepads || pads_[pad].connected == connected) return;
    if (!connected) {
        // Let go of everything the pad held first, so nothing stays down.
        for (auto& [code, obj] : pads_[pad].objects)
            if (enum_of(*obj, "UserInputState") == input_state::Begin) fire(obj, input_state::End);
        pads_[pad].objects.clear();
    }
    pads_[pad].connected = connected;
    bool any = false;
    for (const Pad& p : pads_) any = any || p.connected;
    uis_->set("GamepadEnabled", any, Access::Engine);
    (connected ? gamepad_added : gamepad_removed).fire(Value(enum_value("UserInputType", pad_type(pad))));
}

void InputHost::gamepad_button(int pad, int32_t key_code, bool down) {
    if (!gamepad_connected(pad) || gamepad_button_down(pad, key_code) == down) return;
    auto& obj = pads_[pad].objects[key_code];
    if (!obj) obj = object(pad_type(pad), key_code);
    fire(obj, down ? input_state::Begin : input_state::End);
}

void InputHost::gamepad_axis(int pad, int32_t key_code, float x, float y, float z) {
    if (!gamepad_connected(pad)) return;
    auto& obj = pads_[pad].objects[key_code];
    if (!obj) obj = object(pad_type(pad), key_code);
    Value old = obj->get("Position", Access::Engine);
    Vector3 before = std::get<Vector3>(old);
    if (before.x == x && before.y == y && before.z == z) return;
    obj->set("Position", Vector3{x, y, z}, Access::Engine);
    obj->set("Delta", Vector3{x - before.x, y - before.y, z - before.z}, Access::Engine);
    fire(obj, input_state::Change);
}

std::vector<std::shared_ptr<Instance>> InputHost::held_key_objects() {
    std::vector<std::shared_ptr<Instance>> out;
    for (int32_t code : keys_) out.push_back(object(input_type::Keyboard, code));
    return out;
}

bool InputHost::gamepad_button_down(int pad, int32_t key_code) const {
    if (!gamepad_connected(pad)) return false;
    auto it = pads_[pad].objects.find(key_code);
    return it != pads_[pad].objects.end() && enum_of(*it->second, "UserInputState") == input_state::Begin;
}

std::vector<std::shared_ptr<Instance>> InputHost::gamepad_state(int pad) const {
    std::vector<std::shared_ptr<Instance>> out;
    if (!gamepad_connected(pad)) return out;
    for (const auto& [code, obj] : pads_[pad].objects) out.push_back(obj);
    return out;
}

void InputHost::release_all() {
    // Copies: ending an input fires scripts, which may report more input.
    for (int32_t code : std::set<int32_t>(keys_)) key(code, false);
    for (int b = 1; b <= 3; ++b) mouse_button(b, false, mouse_.x, mouse_.y);
    for (int pad = 0; pad < kMaxGamepads; ++pad) {
        if (!pads_[pad].connected) continue;
        auto objects = pads_[pad].objects;
        for (auto& [code, obj] : objects) {
            if (enum_of(*obj, "UserInputState") == input_state::Begin) gamepad_button(pad, code, false);
            else if (code == 1016 || code == 1017 || code == 1006 || code == 1007)  // sticks and triggers
                gamepad_axis(pad, code, 0, 0, 0);
        }
    }
}

}  // namespace goblocks::input
