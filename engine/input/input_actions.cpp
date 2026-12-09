// The Input Action System: InputContext, InputAction and InputBinding
// (docs/design/0017-input-action-system.md). Follows the Creator Hub pages
// for those classes and the InputActionType and InputBindingType enums.
//
// Each input the host reports sets a raw value per Enum.KeyCode; then every
// InputAction under an enabled InputContext is recomputed from its
// InputBindings, highest context Priority first, and the actions whose
// state changed fire Pressed, Released and StateChanged.
#include "input_actions.hpp"

#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <cmath>
#include <functional>

#include "engine/script/bindings.hpp"
#include "engine/script/script_vm.hpp"
#include "engine/script/signals.hpp"
#include "host_registry.hpp"

namespace goblocks::input {

namespace {

// Enum.InputActionType numbers.
namespace action_type {
constexpr int32_t Bool = 0, Direction1D = 1, Direction2D = 2, Direction3D = 3, ViewportPosition = 4, CFrame = 5;
}
constexpr int32_t kScriptable = 1;  // Enum.InputBindingType.Scriptable

// Enum.KeyCode numbers of the analog inputs, which get the dead zone and
// response curve.
constexpr int32_t kButtonR2 = 1006, kButtonL2 = 1007, kThumbstick1 = 1016, kThumbstick2 = 1017;
constexpr int32_t kMousePosition = 1033;
bool is_analog(int32_t code) {
    return code == kButtonR2 || code == kButtonL2 || code == kThumbstick1 || code == kThumbstick2;
}
// InputBinding.Deadzone's default; GoBlocks cannot hold a NumberRange yet.
constexpr float kDeadzoneMin = 0.1f, kDeadzoneMax = 1.0f;

int32_t enum_prop(const Instance& obj, const char* prop) {
    Value v = obj.get(prop, Access::Engine);
    const EnumValue* e = std::get_if<EnumValue>(&v);
    return e ? e->value : 0;
}
double num_prop(const Instance& obj, const char* prop) {
    Value v = obj.get(prop, Access::Engine);
    if (const double* d = std::get_if<double>(&v)) return *d;
    if (const int64_t* i = std::get_if<int64_t>(&v)) return double(*i);
    return 0;
}
bool bool_prop(const Instance& obj, const char* prop) {
    Value v = obj.get(prop, Access::Engine);
    const bool* b = std::get_if<bool>(&v);
    return b && *b;
}

float length(Vector3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
Vector3 scaled(Vector3 v, float s) { return {v.x * s, v.y * s, v.z * s}; }

// Every InputContext in the tree under `root`.
void find_contexts(Instance& root, std::vector<std::shared_ptr<Instance>>& out) {
    for (const auto& c : root.children()) {
        if (c->is_a("InputContext")) out.push_back(c);
        find_contexts(*c, out);
    }
}

}  // namespace

Value default_state(int32_t type) {
    switch (type) {
    case action_type::Bool: return false;
    case action_type::Direction1D: return 0.0;
    case action_type::Direction2D:
    case action_type::ViewportPosition: return Vector2{};
    case action_type::Direction3D: return Vector3{};
    case action_type::CFrame: return CFrame{};
    default: return Nil{};
    }
}

void ActionSystem::set_input(int32_t code, Vector3 value) {
    if (value.x == 0 && value.y == 0 && value.z == 0) raw_.erase(code);
    else raw_[code] = value;
}

Vector3 ActionSystem::raw(int32_t code, const std::set<int32_t>& masked) const {
    if (code == 0 || masked.count(code)) return {};
    auto it = raw_.find(code);
    return it == raw_.end() ? Vector3{} : it->second;
}

std::shared_ptr<ActionSystem::ActionState> ActionSystem::state_of(const std::shared_ptr<Instance>& action) {
    auto& [weak, st] = actions_[action.get()];
    // A new instance at a freed one's address starts fresh.
    if (!st || weak.lock() != action) {
        weak = action;
        st = std::make_shared<ActionState>();
    }
    return st;
}

Value ActionSystem::current(const std::shared_ptr<Instance>& action) {
    const Value& v = state_of(action)->state;
    return std::holds_alternative<Nil>(v) ? default_state(enum_prop(*action, "Type")) : v;
}

Value ActionSystem::binding_value(const Instance& b, int32_t type, const std::set<int32_t>& masked,
                                  BindingState& bs) const {
    Value none = default_state(type);
    if (enum_prop(b, "Type") == kScriptable) return none;  // only Fire drives it
    // Both modifiers, when set, must be held.
    for (const char* mod : {"PrimaryModifier", "SecondaryModifier"}) {
        int32_t code = enum_prop(b, mod);
        if (code != 0 && raw(code, masked).x < 0.5f) {
            bs.pressed = false;
            return none;
        }
    }
    const int32_t key = enum_prop(b, "KeyCode");
    Vector3 v;
    if (key != 0) {
        v = raw(key, masked);
        if (is_analog(key)) {
            float m = length(v);
            float out = m < kDeadzoneMin ? 0 : std::min(1.0f, (m - kDeadzoneMin) / (kDeadzoneMax - kDeadzoneMin));
            out = std::pow(out, float(std::max(1.0, num_prop(b, "ResponseCurve"))));
            v = m > 0 ? scaled(v, out / m) : Vector3{};
        }
    } else {
        // Direction keys. Forward is -Z, the way a camera looks.
        auto x = [&](const char* p) { return raw(enum_prop(b, p), masked).x; };
        v = {x("Right") - x("Left"), x("Up") - x("Down"), x("Backward") - x("Forward")};
    }
    const bool clamp = bool_prop(b, "ClampMagnitudeToOne");
    switch (type) {
    case action_type::Bool: {
        // Hysteresis: press at PressedThreshold, let go below ReleasedThreshold.
        float amount = length(v);
        bs.pressed = bs.pressed ? amount > num_prop(b, "ReleasedThreshold") : amount >= num_prop(b, "PressedThreshold");
        return bs.pressed;
    }
    case action_type::Direction1D:
        // A key or trigger reads its amount; Up and Down keys give +1 and -1.
        return double(key != 0 ? v.x : v.y) * num_prop(b, "Scale");
    case action_type::Direction2D: {
        if (clamp && length({v.x, v.y, 0}) > 1) v = scaled(v, 1 / length({v.x, v.y, 0}));
        Value s = b.get("Vector2Scale", Access::Engine);
        Vector2 k = std::holds_alternative<Vector2>(s) ? std::get<Vector2>(s) : Vector2{1, 1};
        return Vector2{v.x * k.x, v.y * k.y};
    }
    case action_type::Direction3D: {
        if (clamp && length(v) > 1) v = scaled(v, 1 / length(v));
        Value s = b.get("Vector3Scale", Access::Engine);
        Vector3 k = std::holds_alternative<Vector3>(s) ? std::get<Vector3>(s) : Vector3{1, 1, 1};
        return Vector3{v.x * k.x, v.y * k.y, v.z * k.z};
    }
    case action_type::ViewportPosition:
        return key == kMousePosition ? Value(Vector2{v.x, v.y}) : none;
    default:
        return none;  // CFrame: VR only, which GoBlocks has not got
    }
}

void ActionSystem::refresh_bindings(Instance& action, ActionState& st, const std::set<int32_t>& masked) {
    const int32_t type = enum_prop(action, "Type");
    const Value none = default_state(type);
    std::map<const Instance*, BindingState> next;
    // InputAction:Fire's entry stays; bindings that left the action drop out.
    if (auto it = st.bindings.find(nullptr); it != st.bindings.end()) next[nullptr] = it->second;
    for (const auto& c : action.children()) {
        if (!c->is_a("InputBinding")) continue;
        BindingState bs;
        bs.computed = none;
        if (auto old = st.bindings.find(c.get()); old != st.bindings.end()) bs = old->second;
        Value v = binding_value(*c, type, masked, bs);
        if (!values_equal(v, bs.computed)) {
            bs.computed = v;
            bs.fired.reset();  // real input takes over from Fire
            if (!values_equal(v, none)) bs.since = ++clock_;
        }
        next[c.get()] = bs;
    }
    st.bindings = std::move(next);
}

void ActionSystem::resolve(Instance& action, const std::shared_ptr<ActionState>& sp, bool enabled,
                           std::vector<Change>& changes) {
    ActionState& st = *sp;
    const Value none = default_state(enum_prop(action, "Type"));
    Value result = none;
    const Instance* chosen = nullptr;
    uint64_t best = 0;
    if (enabled) {
        // The binding that most recently left its default and still holds a
        // value wins.
        for (const auto& [b, bs] : st.bindings) {
            const Value& v = bs.fired ? *bs.fired : bs.computed;
            if (values_equal(v, none) || bs.since < best) continue;
            best = bs.since;
            result = v;
            chosen = b;
        }
    }
    if (chosen) {
        Value pref = InstanceRef(const_cast<Instance*>(chosen));
        if (!values_equal(action.get("PreferredBinding", Access::Engine), pref))
            action.set("PreferredBinding", pref, Access::Engine);
    }
    Value before = std::holds_alternative<Nil>(st.state) ? none : st.state;
    st.state = result;
    if (!values_equal(before, result))
        changes.push_back({sp, before, result, values_equal(before, none), values_equal(result, none)});
}

void ActionSystem::fire_changes(const std::vector<Change>& changes) {
    // Scripts run from here, after every action is settled.
    for (const Change& c : changes) {
        if (c.is_default_before && !c.is_default_after) c.st->pressed.fire();
        if (!c.is_default_before && c.is_default_after) c.st->released.fire();
        c.st->state_changed.fire(c.after);
    }
}

void ActionSystem::update(Instance& game) {
    // shortcut: walks the whole tree on every input, mouse moves included;
    // keep a list of InputContexts once places with many instances feel it.
    std::vector<std::shared_ptr<Instance>> contexts;
    find_contexts(game, contexts);
    std::stable_sort(contexts.begin(), contexts.end(), [](const auto& a, const auto& b) {
        return num_prop(*a, "Priority") > num_prop(*b, "Priority");
    });
    std::vector<Change> changes;
    std::set<int32_t> masked, sunk_here;
    for (size_t i = 0; i < contexts.size(); ++i) {
        Instance& ctx = *contexts[i];
        const bool ctx_on = bool_prop(ctx, "Enabled");
        for (const auto& a : ctx.children()) {
            if (!a->is_a("InputAction")) continue;
            auto st = state_of(a);
            const bool on = ctx_on && bool_prop(*a, "Enabled");
            if (on) refresh_bindings(*a, *st, masked);
            resolve(*a, st, on, changes);
            // A sinking context hides its bound inputs from lower priorities.
            if (on && bool_prop(ctx, "Sink"))
                for (const auto& b : a->children())
                    if (b->is_a("InputBinding"))
                        for (const char* p : {"KeyCode", "Up", "Down", "Left", "Right", "Forward", "Backward"})
                            if (int32_t code = enum_prop(*b, p)) sunk_here.insert(code);
        }
        // Contexts of equal priority all see the same inputs.
        bool last_of_priority = i + 1 == contexts.size() ||
                                num_prop(*contexts[i + 1], "Priority") != num_prop(ctx, "Priority");
        if (last_of_priority) masked.insert(sunk_here.begin(), sunk_here.end());
    }
    for (auto it = actions_.begin(); it != actions_.end();)
        it = it->second.first.expired() ? actions_.erase(it) : std::next(it);
    fire_changes(changes);
}

void ActionSystem::fire(const std::shared_ptr<Instance>& action, const Instance* binding, Value value) {
    auto st = state_of(action);
    BindingState& bs = st->bindings[binding];
    const Value none = default_state(enum_prop(*action, "Type"));
    if (!values_equal(value, none)) bs.since = ++clock_;
    bs.fired = std::move(value);
    std::vector<Change> changes;
    resolve(*action, st, bool_prop(*action, "Enabled"), changes);
    fire_changes(changes);
}

// ---- Luau methods and events ----

namespace {

// Reads a Fire argument as the action type's value, or raises an error.
Value check_state(lua_State* L, int idx, int32_t type) {
    switch (type) {
    case action_type::Bool: return bool(lua_toboolean(L, idx));
    case action_type::Direction1D: return double(luaL_checknumber(L, idx));
    default: break;
    }
    Value v = script::to_value(L, idx);
    Value want = default_state(type);
    if (v.index() != want.index()) luaL_argerrorL(L, idx, "the value does not fit the action's Type");
    return v;
}

std::shared_ptr<Instance> self(lua_State* L) { return script::check_instance(L, 1).shared_from_this(); }

int m_get_state(lua_State* L) {
    script::push_value(L, host_of(L).action_system().current(self(L)));
    return 1;
}
int m_action_fire(lua_State* L) {
    auto action = self(L);
    host_of(L).action_system().fire(action, nullptr, check_state(L, 2, enum_prop(*action, "Type")));
    return 0;
}
int m_binding_fire(lua_State* L) {
    auto binding = self(L);
    Instance* parent = binding->parent();
    if (!parent || !parent->is_a("InputAction")) return 0;  // drives nothing
    auto action = parent->shared_from_this();
    host_of(L).action_system().fire(action, binding.get(), check_state(L, 2, enum_prop(*action, "Type")));
    return 0;
}
int m_recalibrate(lua_State*) { return 0; }  // for motion sensors, which GoBlocks does not read

const luaL_Reg kActionMethods[] = {{"GetState", m_get_state}, {"Fire", m_action_fire}, {nullptr, nullptr}};
const luaL_Reg kBindingMethods[] = {{"Fire", m_binding_fire}, {"Recalibrate", m_recalibrate}, {nullptr, nullptr}};

template <class Sig>
void add_event(lua_State* L, const char* name, Sig ActionSystem::ActionState::* member) {
    script::add_class_event(L, "InputAction", name, [name, member](lua_State* L, const std::shared_ptr<Instance>& inst) {
        auto st = host_of(L).action_system().state_of(inst);
        script::push_signal(L, name, (*st).*member, st);  // the signal value keeps the state alive
    });
}

}  // namespace

void register_input_actions(lua_State* L) {
    script::add_class_methods(L, "InputAction", kActionMethods);
    script::add_class_methods(L, "InputBinding", kBindingMethods);
    add_event(L, "Pressed", &ActionSystem::ActionState::pressed);
    add_event(L, "Released", &ActionSystem::ActionState::released);
    add_event(L, "StateChanged", &ActionSystem::ActionState::state_changed);
}

}  // namespace goblocks::input
