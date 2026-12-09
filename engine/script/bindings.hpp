// The surface between Luau and the engine: registering everything scripts
// can see, and converting engine values to Luau values and back. Each
// register_* function lives in the file named after it.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "engine/core/instance.hpp"

struct lua_State;
struct luaL_Reg;

namespace goblocks::script {

// ---- registration (called once per VM, before the sandbox is applied) ----
void register_types(lua_State* L);         // types/*.cpp: Vector3, CFrame, Color3...
void register_enums(lua_State* L);         // enums.cpp: the Enum global
void register_instance_api(lua_State* L);  // instance_api.cpp: Instance and its methods
void register_globals(lua_State* L);       // globals.cpp: print, task, require...
void register_signals(lua_State* L);       // signals.cpp: RBXScriptSignal and Connection
void register_datastore_api(lua_State* L); // datastore_api.cpp: DataStoreService methods
void register_remote_api(lua_State* L);    // remotes.cpp: RemoteEvent methods and events
void register_sound_api(lua_State* L);     // sound_api.cpp: Sound methods and events
void register_lighting_api(lua_State* L);  // lighting_api.cpp: the clock, sun and moon
void register_material_api(lua_State* L);  // material_api.cpp: MaterialService variants and overrides
void register_humanoid_api(lua_State* L);  // humanoid_api.cpp: Humanoid states and Player characters
void register_run_service(lua_State* L);   // run_service.cpp: RunService methods and events
void register_touch_events(lua_State* L);  // touch_events.cpp: BasePart.Touched, TouchEnded (never firing)
void register_collision_groups(lua_State* L);  // collision_groups_api.cpp: Workspace/PhysicsService group methods
void register_collection_service(lua_State* L);  // collection_service.cpp: CollectionService
void register_animation_api(lua_State* L); // animation_api.cpp: Animator and AnimationTrack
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

// ---- events ----
// Pushes the event `key` of inst (Changed, ChildAdded...) and returns true,
// or returns false and pushes nothing when inst has no such event.
bool push_instance_event(lua_State* L, const std::shared_ptr<Instance>& inst, std::string_view key);
// GetPropertyChangedSignal / GetAttributeChangedSignal.
void push_property_signal(lua_State* L, const std::shared_ptr<Instance>& inst, std::string_view prop);
void push_attribute_signal(lua_State* L, const std::shared_ptr<Instance>& inst, std::string_view name);

// ---- extending Instance from other modules (plugins, services) ----

// Adds methods scripts can call on instances of `class_name` and its
// subclasses (looked up after properties, before children). Call before
// the VM runs scripts.
void add_class_methods(lua_State* L, const char* class_name, const luaL_Reg* methods);

// Adds an event scripts reach as inst.<event_name> on `class_name` and its
// subclasses. `push` must push an RBXScriptSignal (see signals.hpp).
using EventPusher = std::function<void(lua_State*, const std::shared_ptr<Instance>&)>;
void add_class_event(lua_State* L, std::string class_name, std::string event_name, EventPusher push);

// Adds a callback member scripts set as inst.<name> = function ... end on
// `class_name` and its subclasses (RemoteFunction.OnServerInvoke). Reading
// it is an error, as in the reference engine. `on_set` runs after each set,
// with the instance. push_callback pushes the function set for inst (or
// nil) and returns whether one is set.
using CallbackSet = std::function<void(lua_State*, const std::shared_ptr<Instance>&)>;
void add_class_callback(lua_State* L, std::string class_name, std::string name, CallbackSet on_set);
bool push_callback(lua_State* L, const Instance& inst, std::string_view name);

// Like add_class_methods for one method that yields and is resumed later:
// `cont` runs on resume with the values the thread was resumed with on
// top of the stack, and returns the method's results (lua_pushcclosurek).
void add_class_method_k(lua_State* L, const char* class_name, const char* name, int (*fn)(lua_State*),
                        int (*cont)(lua_State*, int));

// ---- enums ----
void push_enum_item(lua_State* L, const char* enum_name, int32_t value);
// The enum item at idx, if it is one.
const EnumValue* to_enum_item(lua_State* L, int idx);
// Resolves an EnumItem, its number or its name to a value of enum `e`.
// Returns false if it names no item of that enum.
bool resolve_enum(lua_State* L, int idx, const api::EnumInfo& e, EnumValue& out);

}  // namespace goblocks::script
