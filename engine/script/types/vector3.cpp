// Vector3: Luau's native vector value with the reference engine's members.
// Arithmetic (+ - * / unary -) and .X/.Y/.Z are handled by the VM itself;
// this file adds the named members and constructors.
#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <cmath>
#include <string_view>

#include "../bindings.hpp"
#include "../luau_util.hpp"
#include "math.hpp"
#include "types.hpp"

namespace goblocks::script {

bool is_vector3(lua_State* L, int idx) { return lua_type(L, idx) == LUA_TVECTOR; }

void push_vector3(lua_State* L, const Vector3& v) { lua_pushvector(L, v.x, v.y, v.z); }

Vector3 check_vector3(lua_State* L, int idx) {
    const float* v = lua_tovector(L, idx);
    if (!v) luaL_typeerrorL(L, idx, "Vector3");
    return {v[0], v[1], v[2]};
}

namespace {

using namespace math;

Vector3 apply(Vector3 v, float (*f)(float)) { return {f(v.x), f(v.y), f(v.z)}; }
float sign(float x) { return x > 0 ? 1.f : x < 0 ? -1.f : 0.f; }

int index(lua_State* L) {
    Vector3 v = check_vector3(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Magnitude") { lua_pushnumber(L, length(v)); return 1; }
    if (k == "Unit") { push_vector3(L, unit(v)); return 1; }
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "Vector3");
}

int tostring(lua_State* L) {
    Vector3 v = check_vector3(L, 1);
    std::string s = fmt_float(v.x) + ", " + fmt_float(v.y) + ", " + fmt_float(v.z);
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

int m_lerp(lua_State* L) {
    push_vector3(L, lerp(check_vector3(L, 1), check_vector3(L, 2), check_float(L, 3)));
    return 1;
}
int m_dot(lua_State* L) { lua_pushnumber(L, dot(check_vector3(L, 1), check_vector3(L, 2))); return 1; }
int m_cross(lua_State* L) { push_vector3(L, cross(check_vector3(L, 1), check_vector3(L, 2))); return 1; }
int m_fuzzy_eq(lua_State* L) {
    Vector3 a = check_vector3(L, 1), b = check_vector3(L, 2);
    float eps = opt_float(L, 3, 1e-5f);
    lua_pushboolean(L, length(sub(a, b)) <= eps);
    return 1;
}
int m_abs(lua_State* L) { push_vector3(L, apply(check_vector3(L, 1), std::fabs)); return 1; }
int m_ceil(lua_State* L) { push_vector3(L, apply(check_vector3(L, 1), std::ceil)); return 1; }
int m_floor(lua_State* L) { push_vector3(L, apply(check_vector3(L, 1), std::floor)); return 1; }
int m_sign(lua_State* L) { push_vector3(L, apply(check_vector3(L, 1), sign)); return 1; }
int m_min(lua_State* L) {
    Vector3 r = check_vector3(L, 1);
    for (int i = 2, n = lua_gettop(L); i <= n; ++i) {
        Vector3 o = check_vector3(L, i);
        r = {std::min(r.x, o.x), std::min(r.y, o.y), std::min(r.z, o.z)};
    }
    push_vector3(L, r);
    return 1;
}
int m_max(lua_State* L) {
    Vector3 r = check_vector3(L, 1);
    for (int i = 2, n = lua_gettop(L); i <= n; ++i) {
        Vector3 o = check_vector3(L, i);
        r = {std::max(r.x, o.x), std::max(r.y, o.y), std::max(r.z, o.z)};
    }
    push_vector3(L, r);
    return 1;
}
int m_angle(lua_State* L) {
    Vector3 a = check_vector3(L, 1), b = check_vector3(L, 2);
    float angle = std::atan2(length(cross(a, b)), dot(a, b));
    if (lua_gettop(L) >= 3 && dot(cross(a, b), check_vector3(L, 3)) < 0) angle = -angle;
    lua_pushnumber(L, angle);
    return 1;
}

int c_new(lua_State* L) {
    push_vector3(L, {opt_float(L, 1, 0), opt_float(L, 2, 0), opt_float(L, 3, 0)});
    return 1;
}

// NormalId: Right, Top, Back, Left, Bottom, Front = 0..5
Vector3 normal_vector(int32_t n) {
    static const Vector3 normals[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {-1, 0, 0}, {0, -1, 0}, {0, 0, -1}};
    return (n >= 0 && n < 6) ? normals[n] : Vector3{};
}

int c_from_normal_id(lua_State* L) {
    EnumValue e;
    const api::EnumInfo* info = Reflection::get().find_enum("NormalId");
    if (!info || !resolve_enum(L, 1, *info, e)) luaL_typeerrorL(L, 1, "Enum.NormalId");
    push_vector3(L, normal_vector(e.value));
    return 1;
}

int c_from_axis(lua_State* L) {
    // Enum.Axis: X, Y, Z = 0..2. The enum is small enough to accept numbers
    // and names here without a database entry.
    int axis = -1;
    if (const EnumValue* e = to_enum_item(L, 1)) axis = e->value;
    else if (lua_isnumber(L, 1)) axis = int(lua_tointeger(L, 1));
    else if (const char* s = lua_tostring(L, 1)) axis = s[0] == 'X' ? 0 : s[0] == 'Y' ? 1 : s[0] == 'Z' ? 2 : -1;
    if (axis < 0 || axis > 2) luaL_typeerrorL(L, 1, "Enum.Axis");
    push_vector3(L, {axis == 0 ? 1.f : 0.f, axis == 1 ? 1.f : 0.f, axis == 2 ? 1.f : 0.f});
    return 1;
}

}  // namespace

void register_vector3(lua_State* L) {
    // Vectors share one metatable for the whole VM. It replaces the one the
    // vector library installs, keeping the vector library itself available.
    static const luaL_Reg methods[] = {
        {"Lerp", m_lerp}, {"Dot", m_dot}, {"Cross", m_cross}, {"FuzzyEq", m_fuzzy_eq},
        {"Abs", m_abs}, {"Ceil", m_ceil}, {"Floor", m_floor}, {"Sign", m_sign},
        {"Min", m_min}, {"Max", m_max}, {"Angle", m_angle}, {nullptr, nullptr}};
    lua_createtable(L, 0, 6);
    lua_pushstring(L, "Vector3");
    lua_setfield(L, -2, "__type");
    lua_pushcfunction(L, index, "__index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, tostring, "__tostring");
    lua_setfield(L, -2, "__tostring");
    lua_pushstring(L, "The metatable is locked");
    lua_setfield(L, -2, "__metatable");
    lua_createtable(L, 0, 12);
    for (const luaL_Reg* r = methods; r->name; ++r) {
        lua_pushcfunction(L, r->func, r->name);
        lua_setfield(L, -2, r->name);
    }
    lua_setreadonly(L, -1, true);
    lua_setfield(L, -2, "__methods");
    lua_setreadonly(L, -1, true);
    lua_pushvector(L, 0, 0, 0);
    lua_insert(L, -2);
    lua_setmetatable(L, -2);
    lua_pop(L, 1);

    static const luaL_Reg ctors[] = {
        {"new", c_new}, {"fromNormalId", c_from_normal_id}, {"fromAxis", c_from_axis}, {nullptr, nullptr}};
    push_library(L, ctors);
    struct { const char* name; Vector3 v; } consts[] = {
        {"zero", {0, 0, 0}}, {"one", {1, 1, 1}}, {"xAxis", {1, 0, 0}}, {"yAxis", {0, 1, 0}}, {"zAxis", {0, 0, 1}}};
    for (auto& c : consts) {
        push_vector3(L, c.v);
        lua_setfield(L, -2, c.name);
    }
    set_global_table(L, "Vector3");
}

}  // namespace goblocks::script
