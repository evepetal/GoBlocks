// Humanoid states and Player characters as scripts see them (design note
// 0033). engine/characters keeps the state in engine-only Humanoid
// properties (State, DisabledStates, RunSpeed); this file reads and writes
// them for the methods, and turns their changes into the script events.
// The numbers are Enum.HumanoidStateType's; this module cannot include
// engine/characters, so the few it needs are named here.
#include <lua.h>
#include <lualib.h>

#include <cmath>
#include <optional>

#include "luau_util.hpp"
#include "script_vm.hpp"
#include "signals.hpp"

namespace goblocks::script {

namespace {

constexpr const char* kStateEnum = "HumanoidStateType";
constexpr int32_t kDead = 15;

std::shared_ptr<Instance> check_humanoid(lua_State* L) {
    Instance& self = check_instance(L, 1);
    if (!self.is_a("Humanoid")) luaL_error(L, "Expected ':' not '.' calling member function");
    return self.shared_from_this();
}

int32_t check_state(lua_State* L, int idx) {
    const api::EnumInfo* e = Reflection::get().find_enum(kStateEnum);
    EnumValue out;
    if (!e || !resolve_enum(L, idx, *e, out)) luaL_argerror(L, idx, "expected a HumanoidStateType");
    return out.value;
}

int32_t state_of(const Instance& h) { return std::get<EnumValue>(h.get("State", Access::Engine)).value; }
int64_t disabled_of(const Instance& h) { return std::get<int64_t>(h.get("DisabledStates", Access::Engine)); }
bool enabled(const Instance& h, int32_t s) { return !(disabled_of(h) & (int64_t(1) << s)); }

// ---- methods

int m_get_state(lua_State* L) {
    auto h = check_humanoid(L);
    push_enum_item(L, kStateEnum, state_of(*h));
    return 1;
}

// Sets the state now if it is enabled. A dead humanoid stays dead. Play's
// next step handles what follows (ChangeState(Dead) breaks the joints).
int m_change_state(lua_State* L) {
    auto h = check_humanoid(L);
    int32_t s = check_state(L, 2);
    if (state_of(*h) == kDead || !enabled(*h, s)) return 0;
    guarded(L, [&] { h->set("State", EnumValue{kStateEnum, s}, Access::Engine); });
    return 0;
}

int m_set_state_enabled(lua_State* L) {
    auto h = check_humanoid(L);
    int32_t s = check_state(L, 2);
    bool on = luaL_checkboolean(L, 3);
    int64_t bit = int64_t(1) << s;
    int64_t mask = disabled_of(*h);
    guarded(L, [&] { h->set("DisabledStates", on ? (mask & ~bit) : (mask | bit), Access::Engine); });
    return 0;
}

int m_get_state_enabled(lua_State* L) {
    auto h = check_humanoid(L);
    lua_pushboolean(L, enabled(*h, check_state(L, 2)));
    return 1;
}

// Health goes down by amount. Unverified: a negative amount heals here.
// Not done: a ForceField in the character blocks it (no ForceField class yet).
int m_take_damage(lua_State* L) {
    auto h = check_humanoid(L);
    double amount = luaL_checknumber(L, 2);
    double health = std::get<double>(h->get("Health", Access::Engine));
    guarded(L, [&] { h->set("Health", health - amount, Access::Engine); });
    return 0;
}

int m_load_character(lua_State* L) {
    Instance& player = check_instance(L, 1);
    if (!player.is_a("Player")) luaL_error(L, "Expected ':' not '.' calling member function");
    auto& loader = ScriptVM::from(L).character_loader();
    if (!loader) luaL_error(L, "LoadCharacter can only be called by the server");
    guarded(L, [&] { loader(player); });
    return 0;
}

const luaL_Reg kHumanoidMethods[] = {
    {"GetState", m_get_state},
    {"ChangeState", m_change_state},
    {"SetStateEnabled", m_set_state_enabled},
    {"GetStateEnabled", m_get_state_enabled},
    {"TakeDamage", m_take_damage},
    {nullptr, nullptr}};

const luaL_Reg kPlayerMethods[] = {{"LoadCharacter", m_load_character}, {nullptr, nullptr}};

// ---- events

// An event made from one property's changes. Each connection remembers the
// last value it saw, so `fire` gets the old and the new value and decides
// what (if anything) the handler gets.
using Fire = std::function<void(const Value& old_value, const Value& new_value, const EventHandler& handler)>;

void push_property_event(lua_State* L, const std::shared_ptr<Instance>& inst, const char* event, const char* prop,
                         Fire fire) {
    std::weak_ptr<Instance> weak = inst;
    Signal<>& changed = inst->property_changed_signal(prop);
    ConnectFn connect = [&changed, weak, prop, fire](EventHandler handler) {
        auto last = std::make_shared<Value>();
        if (auto i = weak.lock()) *last = i->get(prop, Access::Engine);
        return changed.connect([weak, prop, fire, handler, last] {
            auto i = weak.lock();
            if (!i) return;
            Value now = i->get(prop, Access::Engine);
            Value old = std::exchange(*last, now);
            fire(old, now, handler);
        });
    };
    push_signal(L, event, std::move(connect), inst);
}

int32_t state_value(const Value& v) { return std::get<EnumValue>(v).value; }

void no_args(const EventHandler& handler) {
    handler([](lua_State*) { return 0; });
}

// Events that say a state was entered (true) or left (false). Climbing and
// Swimming pass a speed instead; nothing climbs or swims yet, so they pass 0
// on entering only.
struct StateEvent {
    const char* name;
    int32_t state;
    bool speed;
};
constexpr StateEvent kStateEvents[] = {
    {"Jumping", 3, false},        {"FreeFalling", 5, false}, {"PlatformStanding", 14, false},
    {"FallingDown", 0, false},    {"GettingUp", 2, false},   {"Ragdoll", 1, false},
    {"Climbing", 12, true},       {"Swimming", 4, true},
};

void add_humanoid_events(lua_State* L) {
    add_class_event(L, "Humanoid", "StateChanged", [](lua_State* L, const std::shared_ptr<Instance>& h) {
        push_property_event(L, h, "StateChanged", "State", [](const Value& o, const Value& n, const EventHandler& f) {
            int32_t a = state_value(o), b = state_value(n);
            if (a == b) return;
            f([a, b](lua_State* L) {
                push_enum_item(L, kStateEnum, a);
                push_enum_item(L, kStateEnum, b);
                return 2;
            });
        });
    });
    add_class_event(L, "Humanoid", "Died", [](lua_State* L, const std::shared_ptr<Instance>& h) {
        push_property_event(L, h, "Died", "State", [](const Value& o, const Value& n, const EventHandler& f) {
            if (state_value(n) == kDead && state_value(o) != kDead) no_args(f);
        });
    });
    for (const StateEvent& e : kStateEvents) {
        add_class_event(L, "Humanoid", e.name, [e](lua_State* L, const std::shared_ptr<Instance>& h) {
            push_property_event(L, h, e.name, "State", [e](const Value& o, const Value& n, const EventHandler& f) {
                bool was = state_value(o) == e.state, is = state_value(n) == e.state;
                if (was == is || (e.speed && !is)) return;
                if (e.speed) f([](lua_State* L) { lua_pushnumber(L, 0); return 1; });
                else f([is](lua_State* L) { lua_pushboolean(L, is); return 1; });
            });
        });
    }
    // Seated passes the seat too.
    add_class_event(L, "Humanoid", "Seated", [](lua_State* L, const std::shared_ptr<Instance>& h) {
        std::weak_ptr<Instance> weak = h;
        push_property_event(L, h, "Seated", "State", [weak](const Value& o, const Value& n, const EventHandler& f) {
            constexpr int32_t kSeated = 13;
            bool was = state_value(o) == kSeated, is = state_value(n) == kSeated;
            if (was == is) return;
            InstanceRef seat;
            if (auto i = weak.lock()) seat = std::get<InstanceRef>(i->get("SeatPart", Access::Engine));
            f([is, seat](lua_State* L) {
                lua_pushboolean(L, is);
                push_instance(L, seat.get());
                return 2;
            });
        });
    });
    // RunSpeed is -1 when not Running: Running fires on entering Running and
    // when the speed changes, never on leaving.
    add_class_event(L, "Humanoid", "Running", [](lua_State* L, const std::shared_ptr<Instance>& h) {
        push_property_event(L, h, "Running", "RunSpeed", [](const Value&, const Value& n, const EventHandler& f) {
            double speed = std::get<double>(n);
            if (speed < 0) return;
            f([speed](lua_State* L) { lua_pushnumber(L, speed); return 1; });
        });
    });
    add_class_event(L, "Humanoid", "HealthChanged", [](lua_State* L, const std::shared_ptr<Instance>& h) {
        push_property_event(L, h, "HealthChanged", "Health", [](const Value&, const Value& n, const EventHandler& f) {
            double health = std::get<double>(n);
            f([health](lua_State* L) { lua_pushnumber(L, health); return 1; });
        });
    });
    add_class_event(L, "Humanoid", "StateEnabledChanged", [](lua_State* L, const std::shared_ptr<Instance>& h) {
        push_property_event(L, h, "StateEnabledChanged", "DisabledStates",
                            [](const Value& o, const Value& n, const EventHandler& f) {
            int64_t changed = std::get<int64_t>(o) ^ std::get<int64_t>(n);
            for (int32_t s = 0; s < 63; ++s) {
                if (!(changed & (int64_t(1) << s))) continue;
                bool on = !(std::get<int64_t>(n) & (int64_t(1) << s));
                f([s, on](lua_State* L) {
                    push_enum_item(L, kStateEnum, s);
                    lua_pushboolean(L, on);
                    return 2;
                });
            }
        });
    });
}

// CharacterAdded fires when Player.Character becomes a model, with it;
// CharacterRemoving when it stops being one, with the old model (the
// respawn code clears Character before it removes the old body).
void add_player_events(lua_State* L) {
    add_class_event(L, "Player", "CharacterAdded", [](lua_State* L, const std::shared_ptr<Instance>& p) {
        push_property_event(L, p, "CharacterAdded", "Character", [](const Value&, const Value& n, const EventHandler& f) {
            InstanceRef c = std::get<InstanceRef>(n);
            if (c) f([c](lua_State* L) { push_instance(L, c.get()); return 1; });
        });
    });
    add_class_event(L, "Player", "CharacterRemoving", [](lua_State* L, const std::shared_ptr<Instance>& p) {
        push_property_event(L, p, "CharacterRemoving", "Character",
                            [](const Value& o, const Value& n, const EventHandler& f) {
            InstanceRef old = std::get<InstanceRef>(o);
            if (old && old.get() != std::get<InstanceRef>(n).get())
                f([old](lua_State* L) { push_instance(L, old.get()); return 1; });
        });
    });
}

}  // namespace

void register_humanoid_api(lua_State* L) {
    add_class_methods(L, "Humanoid", kHumanoidMethods);
    add_class_methods(L, "Player", kPlayerMethods);
    add_humanoid_events(L);
    add_player_events(L);
}

}  // namespace goblocks::script
