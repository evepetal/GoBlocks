// RBXScriptSignal for any engine event. Instance events (Changed,
// ChildAdded...) use this, and so can any other module that owns a
// goblocks::Signal and wants scripts to connect to it (plugin toolbar
// buttons, selection, RunService):
//
//     // obj owns `clicked`, a Signal<>; obj_ptr keeps obj alive.
//     push_signal(L, "Click", obj->clicked, obj_ptr);
//
// Each argument the C++ signal fires with is converted by a push_arg
// overload below; add one for a new argument type. A script handler runs in
// its own thread (like task.spawn) and is disconnected when its VM goes
// away, so the signal may outlive the VM safely.
#pragma once

#include <lua.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>

#include "bindings.hpp"
#include "engine/core/signal.hpp"

namespace goblocks::script {

// Pushes one event's arguments onto a handler thread; returns how many.
using ArgPusher = std::function<int(lua_State*)>;
// What a connected script handler looks like from C++.
using EventHandler = std::function<void(const ArgPusher&)>;
// Connects a handler to the underlying C++ signal.
using ConnectFn = std::function<Connection(EventHandler)>;

// The general form: `connect` attaches a handler to whatever event this is.
// `keep_alive` is held by the signal value for as long as a script holds it,
// so the object owning the C++ signal cannot be freed underneath it.
void push_signal(lua_State* L, std::string name, ConnectFn connect, std::shared_ptr<void> keep_alive);

// ---- argument conversion

inline void push_arg(lua_State* L, const std::string& s) { lua_pushlstring(L, s.data(), s.size()); }
inline void push_arg(lua_State* L, bool b) { lua_pushboolean(L, b); }
inline void push_arg(lua_State* L, double d) { lua_pushnumber(L, d); }
inline void push_arg(lua_State* L, int64_t i) { lua_pushnumber(L, double(i)); }
inline void push_arg(lua_State* L, int i) { lua_pushnumber(L, i); }
inline void push_arg(lua_State* L, const InstanceRef& r) { push_instance(L, r.get()); }
inline void push_arg(lua_State* L, const Value& v) { push_value(L, v); }

// How an argument is stored until the handler thread runs: instances as
// weak references (one may be freed in between), strings by value.
template <class T>
auto stored_arg(T&& v) {
    using D = std::decay_t<T>;
    if constexpr (std::is_same_v<D, Instance*>) return InstanceRef(v);
    else if constexpr (std::is_same_v<D, std::shared_ptr<Instance>>) return InstanceRef(v);
    else if constexpr (std::is_convertible_v<D, std::string_view> && !std::is_same_v<D, std::string>)
        return std::string(std::string_view(v));
    else return D(std::forward<T>(v));
}

// The convenient form for a goblocks::Signal whose argument types all have
// a push_arg overload.
template <class... Args>
void push_signal(lua_State* L, std::string name, Signal<Args...>& signal, std::shared_ptr<void> keep_alive) {
    ConnectFn connect = [&signal](EventHandler handler) {
        return signal.connect([handler](Args... args) {
            auto stored = std::make_tuple(stored_arg(args)...);
            handler([stored](lua_State* L) {
                std::apply([L](const auto&... a) { (push_arg(L, a), ...); }, stored);
                return int(sizeof...(Args));
            });
        });
    };
    push_signal(L, std::move(name), std::move(connect), std::move(keep_alive));
}

}  // namespace goblocks::script
