// The surface between Luau and the engine: registering everything scripts
// can see, and converting engine values to Luau values and back. Each
// register_* function lives in the file named after it.
#pragma once

#include <memory>

#include "engine/core/instance.hpp"

struct lua_State;

namespace goblocks::script {

// ---- registration (called once per VM, before the sandbox is applied) ----
void register_types(lua_State* L);         // types/*.cpp: Vector3, CFrame, Color3...
void register_enums(lua_State* L);         // enums.cpp: the Enum global
void register_instance_api(lua_State* L);  // instance_api.cpp: Instance and its methods
void register_globals(lua_State* L);       // globals.cpp: print, task, require...
// Instance methods written in Luau (WaitForChild). Needs task and warn, so
// register_globals calls it last.
void register_luau_methods(lua_State* L);

// ---- values ----

// Pushes any property value. Instance references push the instance (or nil).
void push_value(lua_State* L, const Value& v);

// Reads the Luau value at idx as a value for property p, applying the same
// conversions the reference engine does (numbers for enums, strings for
// enums, nil for an empty reference). Raises a Luau error when it does not fit.
Value to_property_value(lua_State* L, int idx, const api::PropInfo& p);

// Reads any Luau value that has an engine Value form (attributes and
// ValueBase use this). Returns Nil for values with no such form.
Value to_value(lua_State* L, int idx);

// ---- instances ----
void push_instance(lua_State* L, Instance* inst);  // nil for nullptr
Instance* to_instance(lua_State* L, int idx);      // nullptr if not an Instance
Instance& check_instance(lua_State* L, int idx);   // raises an argument error

// ---- enums ----
void push_enum_item(lua_State* L, const char* enum_name, int32_t value);
// The enum item at idx, if it is one.
const EnumValue* to_enum_item(lua_State* L, int idx);
// Resolves an EnumItem, its number or its name to a value of enum `e`.
// Returns false if it names no item of that enum.
bool resolve_enum(lua_State* L, int idx, const api::EnumInfo& e, EnumValue& out);

}  // namespace goblocks::script
