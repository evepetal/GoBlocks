// Small helpers shared by every binding file: typed userdata, defining a
// data type's metatable, formatting numbers, and turning C++ exceptions into
// Luau errors. Nothing here knows about any particular engine type.
#pragma once

#include <lua.h>
#include <lualib.h>

#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "engine/core/reflection.hpp"
#include "tags.hpp"

namespace goblocks::script {

// Pushes a copy of v as userdata carrying `tag` and that tag's metatable.
template <class T>
T* push_udata(lua_State* L, int tag, T v) {
    void* p = lua_newuserdatataggedwithmetatable(L, sizeof(T), tag);
    return new (p) T(std::move(v));
}

// The userdata at idx if it carries `tag`, else nullptr.
template <class T>
T* to_udata(lua_State* L, int idx, int tag) {
    return lua_userdatatag(L, idx) == tag ? static_cast<T*>(lua_touserdata(L, idx)) : nullptr;
}

// Like to_udata, but raises the usual "expected X, got Y" argument error.
template <class T>
T& check_udata(lua_State* L, int idx, int tag, const char* type_name) {
    if (T* p = to_udata<T>(L, idx, tag)) return *p;
    luaL_typeerrorL(L, idx, type_name);
}

// Types that own memory (std::vector, shared_ptr) need a destructor; plain
// structs do not, and Luau skips the call when none is registered.
template <class T>
void register_dtor(lua_State* L, int tag) {
    if constexpr (!std::is_trivially_destructible_v<T>)
        lua_setuserdatadtor(L, tag, [](lua_State*, void* p) { static_cast<T*>(p)->~T(); });
}

// Creates the metatable for a userdata tag. `meta` holds metamethods
// (__index, __eq, __add...); `methods` holds functions scripts call with
// a colon (v:Lerp(...)), found by push_method. The table is locked: scripts
// cannot read or replace it, and writes to fields raise an error unless the
// type supplies its own __newindex.
void define_type(lua_State* L, int tag, const char* name, const luaL_Reg* meta,
                 const luaL_Reg* methods = nullptr);

// Creates a global table of constructors such as Vector2.new. Values (like
// Vector2.zero) can be added by the caller before set_global_table runs.
void push_library(lua_State* L, const luaL_Reg* funcs);
void set_global_table(lua_State* L, const char* name);  // pops the table

// Looks up `key` among the methods given to define_type for the userdata at
// idx and pushes it. Returns false (pushing nothing) if there is none.
bool push_method(lua_State* L, int idx, std::string_view key);

// "X is not a valid member of Type", the error every __index raises last.
[[noreturn]] void member_error(lua_State* L, std::string_view key, std::string_view type);

// Formats a float the shortest way that reads back to the same float, as
// tostring() shows data type components.
std::string fmt_float(double v);

// Runs f and turns engine exceptions into Luau errors. Bindings call engine
// code that throws PropertyError; letting that unwind through the VM would
// skip Luau's own error handling. Only engine and standard library error
// types are caught: Luau raises its own errors as a std::exception
// subclass, and those must keep unwinding untouched.
template <class F>
auto guarded(lua_State* L, F&& f) -> decltype(f()) {
    std::string message;
    try {
        return f();
    } catch (const PropertyError& e) {
        message = e.message;
    } catch (const std::bad_alloc&) {
        message = "not enough memory";
    } catch (const std::runtime_error& e) {
        message = e.what();
    } catch (const std::logic_error& e) {
        message = e.what();
    }
    luaL_error(L, "%s", message.c_str());
}

// Number helpers that accept anything tonumber would.
inline float check_float(lua_State* L, int idx) { return static_cast<float>(luaL_checknumber(L, idx)); }
inline float opt_float(lua_State* L, int idx, float d) { return static_cast<float>(luaL_optnumber(L, idx, d)); }

}  // namespace goblocks::script
