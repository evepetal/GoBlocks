// Events in Luau: RBXScriptSignal (part.Changed, workspace.ChildAdded...)
// and RBXScriptConnection. A signal value names one event of one instance;
// the C++ Signal lives on the instance (engine/core/signal.hpp).
//
// Each Luau handler runs in a new thread, as if by task.spawn, so a handler
// that waits or errors does not affect whatever fired the event. Handlers
// hold a weak token of their VM: when play stops and the VM is destroyed,
// instances live on, and their signals must not call into a dead VM.
#include <lua.h>
#include <lualib.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "bindings.hpp"
#include "luau_util.hpp"
#include "script_vm.hpp"
#include "signals.hpp"

namespace goblocks::script {
namespace {

struct SignalUd {
    std::string name;
    ConnectFn connect;
    std::shared_ptr<void> keep_alive;
};

struct ConnectionUd {
    Connection conn;
    std::shared_ptr<int> fn_ref;  // shared with the handler; -1 once released
};

SignalUd& check_signal(lua_State* L, int i) { return check_udata<SignalUd>(L, i, kTagSignal, "RBXScriptSignal"); }
ConnectionUd& check_connection(lua_State* L, int i) {
    return check_udata<ConnectionUd>(L, i, kTagConnection, "RBXScriptConnection");
}

// How deeply handlers may fire events that run handlers. Each level nests a
// resume on the native stack, so a handler that sets the property it is
// watching would otherwise recurse until the process crashes.
constexpr int kMaxEventDepth = 64;

// Counts one level of handler nesting for the lifetime of the object.
// Throws PropertyError past the limit: the resume running the code that
// fired the event turns it into an ordinary script error.
class EventDepth {
public:
    explicit EventDepth(ScriptVM& vm) : vm_(vm) {
        if (vm_.event_depth() >= kMaxEventDepth)
            throw PropertyError{"Maximum event re-entrancy depth (" + std::to_string(kMaxEventDepth) +
                                ") exceeded: an event handler keeps firing its own event"};
        vm_.set_event_depth(vm_.event_depth() + 1);
    }
    ~EventDepth() { vm_.set_event_depth(vm_.event_depth() - 1); }
    EventDepth(const EventDepth&) = delete;
    EventDepth& operator=(const EventDepth&) = delete;

private:
    ScriptVM& vm_;
};

// Runs the function in `fn_ref` in a fresh thread with the given arguments.
// The thread belongs to the script run that connected the handler.
void call_handler(ScriptVM& vm, int fn_ref, const ArgPusher& args, ScriptVM::RunId run) {
    EventDepth depth(vm);
    lua_State* M = vm.state();
    lua_State* co = lua_newthread(M);
    lua_setthreaddata(co, reinterpret_cast<void*>(static_cast<std::uintptr_t>(run)));
    lua_getref(M, fn_ref);
    lua_xmove(M, co, 1);
    int n = args(co);
    vm.scheduler().resume(co, nullptr, n);
    lua_pop(M, 1);
}

// signal:Connect(fn) and signal:Once(fn).
int connect_common(lua_State* L, bool once) {
    SignalUd& s = check_signal(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    ScriptVM& vm = ScriptVM::from(L);
    auto fn_ref = std::make_shared<int>(lua_ref(L, 2));
    auto self = std::make_shared<Connection>();
    std::weak_ptr<int> alive = vm.alive_token();
    ScriptVM* vmp = &vm;
    ScriptVM::RunId run = ScriptVM::run_of(L);
    Connection conn = guarded(L, [&] {
        return s.connect([=](const ArgPusher& args) {
            if (alive.expired() || *fn_ref < 0) return;
            int ref = *fn_ref;
            if (once) {
                self->disconnect();
                *fn_ref = -1;
            }
            call_handler(*vmp, ref, args, run);
            if (once) lua_unref(vmp->state(), ref);
        });
    });
    *self = conn;
    vm.track(L, conn);
    push_udata(L, kTagConnection, ConnectionUd{conn, fn_ref});
    return 1;
}
int s_connect(lua_State* L) { return connect_common(L, false); }
int s_once(lua_State* L) { return connect_common(L, true); }

// signal:Wait() suspends the calling thread until the event fires and
// returns what the event passed.
int s_wait(lua_State* L) {
    SignalUd& s = check_signal(L, 1);
    if (!lua_isyieldable(L)) luaL_error(L, "attempt to yield across metamethod/C-call boundary");
    ScriptVM& vm = ScriptVM::from(L);
    lua_pushthread(L);
    int thread_ref = lua_ref(L, -1);
    lua_pop(L, 1);
    auto self = std::make_shared<Connection>();
    std::weak_ptr<int> alive = vm.alive_token();
    ScriptVM* vmp = &vm;
    auto done = std::make_shared<bool>(false);
    Connection conn = guarded(L, [&] {
        return s.connect([=](const ArgPusher& args) {
            if (alive.expired() || *done) return;
            *done = true;
            self->disconnect();
            lua_State* M = vmp->state();
            lua_getref(M, thread_ref);
            lua_State* waiter = lua_tothread(M, -1);
            lua_pop(M, 1);
            // The waiting thread may have been cancelled or closed meanwhile.
            if (lua_costatus(M, waiter) == LUA_COSUS) {
                EventDepth depth(*vmp);
                int n = args(waiter);
                vmp->scheduler().resume(waiter, nullptr, n);
            }
            lua_unref(M, thread_ref);
        });
    });
    *self = conn;
    vm.track(L, conn);
    return lua_yield(L, 0);
}

int s_index(lua_State* L) {
    check_signal(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "RBXScriptSignal");
}
int s_tostring(lua_State* L) {
    SignalUd& s = check_signal(L, 1);
    std::string text = "Signal " + s.name;
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

int c_disconnect(lua_State* L) {
    ConnectionUd& c = check_connection(L, 1);
    c.conn.disconnect();
    if (*c.fn_ref >= 0) {
        lua_unref(L, *c.fn_ref);
        *c.fn_ref = -1;
    }
    return 0;
}
int c_index(lua_State* L) {
    ConnectionUd& c = check_connection(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Connected") { lua_pushboolean(L, c.conn.connected()); return 1; }
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "RBXScriptConnection");
}
int c_tostring(lua_State* L) {
    lua_pushstring(L, "Connection");
    return 1;
}

}  // namespace

void push_signal(lua_State* L, std::string name, ConnectFn connect, std::shared_ptr<void> keep_alive) {
    push_udata(L, kTagSignal, SignalUd{std::move(name), std::move(connect), std::move(keep_alive)});
}

bool push_instance_event(lua_State* L, const std::shared_ptr<Instance>& inst, std::string_view key) {
    if (key == "Changed" && inst->is_a("ValueBase")) {
        // ValueBase.Changed passes the new value, not a property name.
        std::weak_ptr<Instance> weak = inst;
        Signal<>& value_changed = inst->property_changed_signal("Value");
        push_signal(L, "Changed", [&value_changed, weak](EventHandler handler) {
            return value_changed.connect([handler, weak] {
                auto i = weak.lock();
                if (!i) return;
                Value v = i->get("Value", Access::Engine);
                handler([v](lua_State* L) { push_value(L, v); return 1; });
            });
        }, inst);
    } else if (key == "Changed") {
        push_signal(L, "Changed", inst->changed(), inst);
    } else if (key == "ChildAdded") {
        push_signal(L, "ChildAdded", inst->child_added(), inst);
    } else if (key == "ChildRemoved") {
        push_signal(L, "ChildRemoved", inst->child_removed(), inst);
    } else if (key == "DescendantAdded") {
        push_signal(L, "DescendantAdded", inst->descendant_added(), inst);
    } else if (key == "DescendantRemoving") {
        push_signal(L, "DescendantRemoving", inst->descendant_removing(), inst);
    } else if (key == "AttributeChanged") {
        push_signal(L, "AttributeChanged", inst->attribute_changed(), inst);
    } else {
        // Events other modules added for this class or an ancestor.
        auto& events = ScriptVM::from(L).class_events();
        for (const api::ClassInfo* c = &inst->class_info(); c; c = Reflection::get().parent_of(*c)) {
            auto cls = events.find(std::string_view(c->name));
            if (cls == events.end()) continue;
            auto ev = cls->second.find(key);
            if (ev == cls->second.end()) continue;
            ev->second(L, inst);
            return true;
        }
        return false;
    }
    return true;
}

void add_class_event(lua_State* L, std::string class_name, std::string event_name, EventPusher push) {
    ScriptVM::from(L).class_events()[std::move(class_name)][std::move(event_name)] = std::move(push);
}

void push_property_signal(lua_State* L, const std::shared_ptr<Instance>& inst, std::string_view prop) {
    // Throws (as a Luau error) for an unknown property, at the call.
    Signal<>& s = guarded(L, [&]() -> Signal<>& { return inst->property_changed_signal(prop); });
    push_signal(L, std::string(prop), s, inst);
}

void push_attribute_signal(lua_State* L, const std::shared_ptr<Instance>& inst, std::string_view name) {
    Signal<>& s = guarded(L, [&]() -> Signal<>& { return inst->attribute_changed_signal(name); });
    push_signal(L, std::string(name), s, inst);
}

void register_signals(lua_State* L) {
    static const luaL_Reg smeta[] = {{"__index", s_index}, {"__tostring", s_tostring}, {nullptr, nullptr}};
    static const luaL_Reg smethods[] = {{"Connect", s_connect}, {"connect", s_connect},
                                        {"ConnectParallel", s_connect}, {"Once", s_once},
                                        {"Wait", s_wait}, {"wait", s_wait}, {nullptr, nullptr}};
    define_type(L, kTagSignal, "RBXScriptSignal", smeta, smethods);
    register_dtor<SignalUd>(L, kTagSignal);

    static const luaL_Reg cmeta[] = {{"__index", c_index}, {"__tostring", c_tostring}, {nullptr, nullptr}};
    static const luaL_Reg cmethods[] = {{"Disconnect", c_disconnect}, {"disconnect", c_disconnect}, {nullptr, nullptr}};
    define_type(L, kTagConnection, "RBXScriptConnection", cmeta, cmethods);
    register_dtor<ConnectionUd>(L, kTagConnection);
}

}  // namespace goblocks::script
