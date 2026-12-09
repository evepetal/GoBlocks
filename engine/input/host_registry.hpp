// Private to engine/input: how the binding files find the InputHost of the
// VM a script runs in, and the ContextActionService registration.
#pragma once

#include "input.hpp"

struct lua_State;

namespace goblocks::input {

// The host install() made for L's VM. Raises a Luau error if there is none.
InputHost& host_of(lua_State* L);

// context_actions.cpp: ContextActionService methods.
void register_context_actions(lua_State* L);

// Registry table: action name -> the function BindAction was given. The
// functions live in the VM, so the host never holds Luau references.
constexpr const char* kActionFunctions = "GoBlocks.ContextActionFunctions";

}  // namespace goblocks::input
