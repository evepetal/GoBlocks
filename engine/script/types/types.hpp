// Data types scripts construct and pass around: Vector3, CFrame, Color3 and
// the rest. The ones that are also property types reuse the structs in
// engine/core/value.hpp; the script-only ones are declared here.
//
// Vector3 is Luau's native vector value (fast arithmetic, no allocation);
// every other type is tagged userdata (see tags.hpp).
#pragma once

#include <cstdint>
#include <vector>

#include "engine/core/value.hpp"

struct lua_State;

namespace goblocks::script {

struct NumberRange { float min = 0, max = 0; };
struct NumberSequenceKeypoint { float time = 0, value = 0, envelope = 0; };
struct NumberSequence { std::vector<NumberSequenceKeypoint> keys; };
struct ColorSequenceKeypoint { float time = 0; Color3 value; };
struct ColorSequence { std::vector<ColorSequenceKeypoint> keys; };
struct Ray { Vector3 origin, direction; };
struct Region3 { Vector3 min, max; };
struct Vector3int16 { int16_t x = 0, y = 0, z = 0; };
struct Vector2int16 { int16_t x = 0, y = 0; };
struct Axes { uint8_t mask = 0; };  // bits 0-2: X Y Z; bits 3-8: faces as in Faces

// push_* copies the value onto the stack; check_* reads argument idx or
// raises "expected X" ; to_* returns nullptr when idx is another type.
void push_vector3(lua_State* L, const Vector3& v);
Vector3 check_vector3(lua_State* L, int idx);
bool is_vector3(lua_State* L, int idx);

void push_vector2(lua_State* L, const Vector2& v);
Vector2 check_vector2(lua_State* L, int idx);

void push_color3(lua_State* L, const Color3& c);
Color3 check_color3(lua_State* L, int idx);

void push_cframe(lua_State* L, const CFrame& c);
const CFrame& check_cframe(lua_State* L, int idx);

void push_udim(lua_State* L, const UDim& u);
UDim check_udim(lua_State* L, int idx);
void push_udim2(lua_State* L, const UDim2& u);
UDim2 check_udim2(lua_State* L, int idx);
void push_rect(lua_State* L, const Rect& r);
Rect check_rect(lua_State* L, int idx);

void push_brickcolor(lua_State* L, BrickColor b);
BrickColor check_brickcolor(lua_State* L, int idx);
void push_faces(lua_State* L, Faces f);
Faces check_faces(lua_State* L, int idx);
void push_physical_properties(lua_State* L, const PhysicalProperties& p);
PhysicalProperties check_physical_properties(lua_State* L, int idx);

// Registration, one per file in types/.
void register_vector3(lua_State* L);
void register_vector2(lua_State* L);
void register_color3(lua_State* L);
void register_cframe(lua_State* L);
void register_udim(lua_State* L);       // UDim, UDim2, Rect
void register_brickcolor(lua_State* L);
void register_misc_types(lua_State* L);  // Faces, Axes, PhysicalProperties,
                                         // NumberRange, Ray, Region3, int16 vectors
void register_sequences(lua_State* L);   // Number/ColorSequence and keypoints
void register_random(lua_State* L);      // Random

}  // namespace goblocks::script
