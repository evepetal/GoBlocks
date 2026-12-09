// Vector2: a 2D vector value (GUI positions and sizes, Rect corners).
#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <cmath>
#include <string_view>

#include "../luau_util.hpp"
#include "types.hpp"

namespace goblocks::script {

void push_vector2(lua_State* L, const Vector2& v) { push_udata(L, kTagVector2, v); }
Vector2 check_vector2(lua_State* L, int idx) { return check_udata<Vector2>(L, idx, kTagVector2, "Vector2"); }

namespace {

float len(Vector2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }
Vector2 unit(Vector2 v) {
    float l = len(v);
    return l > 0 ? Vector2{v.x / l, v.y / l} : Vector2{};
}

// Arithmetic accepts a Vector2 or a number on either side, as scripts expect
// (v * 2, 2 * v, v / v).
Vector2 operand(lua_State* L, int idx) {
    if (lua_isnumber(L, idx)) {
        float n = float(lua_tonumber(L, idx));
        return {n, n};
    }
    return check_vector2(L, idx);
}

int index(lua_State* L) {
    Vector2 v = check_vector2(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "X" || k == "x") { lua_pushnumber(L, v.x); return 1; }
    if (k == "Y" || k == "y") { lua_pushnumber(L, v.y); return 1; }
    if (k == "Magnitude") { lua_pushnumber(L, len(v)); return 1; }
    if (k == "Unit") { push_vector2(L, unit(v)); return 1; }
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "Vector2");
}

int tostring(lua_State* L) {
    Vector2 v = check_vector2(L, 1);
    std::string s = fmt_float(v.x) + ", " + fmt_float(v.y);
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int eq(lua_State* L) {
    Vector2 a = check_vector2(L, 1), b = check_vector2(L, 2);
    lua_pushboolean(L, a.x == b.x && a.y == b.y);
    return 1;
}
int add(lua_State* L) { Vector2 a = operand(L, 1), b = operand(L, 2); push_vector2(L, {a.x + b.x, a.y + b.y}); return 1; }
int sub(lua_State* L) { Vector2 a = operand(L, 1), b = operand(L, 2); push_vector2(L, {a.x - b.x, a.y - b.y}); return 1; }
int mul(lua_State* L) { Vector2 a = operand(L, 1), b = operand(L, 2); push_vector2(L, {a.x * b.x, a.y * b.y}); return 1; }
int div(lua_State* L) { Vector2 a = operand(L, 1), b = operand(L, 2); push_vector2(L, {a.x / b.x, a.y / b.y}); return 1; }
int idiv(lua_State* L) {
    Vector2 a = operand(L, 1), b = operand(L, 2);
    push_vector2(L, {std::floor(a.x / b.x), std::floor(a.y / b.y)});
    return 1;
}
int unm(lua_State* L) { Vector2 a = check_vector2(L, 1); push_vector2(L, {-a.x, -a.y}); return 1; }

int m_lerp(lua_State* L) {
    Vector2 a = check_vector2(L, 1), b = check_vector2(L, 2);
    float t = check_float(L, 3);
    push_vector2(L, {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
    return 1;
}
int m_dot(lua_State* L) { Vector2 a = check_vector2(L, 1), b = check_vector2(L, 2); lua_pushnumber(L, a.x * b.x + a.y * b.y); return 1; }
int m_cross(lua_State* L) { Vector2 a = check_vector2(L, 1), b = check_vector2(L, 2); lua_pushnumber(L, a.x * b.y - a.y * b.x); return 1; }
int m_angle(lua_State* L) {
    Vector2 a = check_vector2(L, 1), b = check_vector2(L, 2);
    float angle = std::atan2(a.x * b.y - a.y * b.x, a.x * b.x + a.y * b.y);
    lua_pushnumber(L, lua_toboolean(L, 3) ? angle : std::fabs(angle));
    return 1;
}
int m_fuzzy_eq(lua_State* L) {
    Vector2 a = check_vector2(L, 1), b = check_vector2(L, 2);
    lua_pushboolean(L, len({a.x - b.x, a.y - b.y}) <= opt_float(L, 3, 1e-5f));
    return 1;
}
template <float (*F)(float)>
int m_each(lua_State* L) { Vector2 a = check_vector2(L, 1); push_vector2(L, {F(a.x), F(a.y)}); return 1; }
float fabs_(float x) { return std::fabs(x); }
float ceil_(float x) { return std::ceil(x); }
float floor_(float x) { return std::floor(x); }
float sign_(float x) { return x > 0 ? 1.f : x < 0 ? -1.f : 0.f; }
int m_min(lua_State* L) {
    Vector2 r = check_vector2(L, 1);
    for (int i = 2, n = lua_gettop(L); i <= n; ++i) {
        Vector2 o = check_vector2(L, i);
        r = {std::min(r.x, o.x), std::min(r.y, o.y)};
    }
    push_vector2(L, r);
    return 1;
}
int m_max(lua_State* L) {
    Vector2 r = check_vector2(L, 1);
    for (int i = 2, n = lua_gettop(L); i <= n; ++i) {
        Vector2 o = check_vector2(L, i);
        r = {std::max(r.x, o.x), std::max(r.y, o.y)};
    }
    push_vector2(L, r);
    return 1;
}

int c_new(lua_State* L) { push_vector2(L, {opt_float(L, 1, 0), opt_float(L, 2, 0)}); return 1; }

}  // namespace

void register_vector2(lua_State* L) {
    static const luaL_Reg meta[] = {
        {"__index", index}, {"__tostring", tostring}, {"__eq", eq}, {"__add", add}, {"__sub", sub},
        {"__mul", mul}, {"__div", div}, {"__idiv", idiv}, {"__unm", unm}, {nullptr, nullptr}};
    static const luaL_Reg methods[] = {
        {"Lerp", m_lerp}, {"Dot", m_dot}, {"Cross", m_cross}, {"Angle", m_angle},
        {"FuzzyEq", m_fuzzy_eq}, {"Abs", m_each<fabs_>}, {"Ceil", m_each<ceil_>},
        {"Floor", m_each<floor_>}, {"Sign", m_each<sign_>}, {"Min", m_min}, {"Max", m_max},
        {nullptr, nullptr}};
    define_type(L, kTagVector2, "Vector2", meta, methods);

    static const luaL_Reg ctors[] = {{"new", c_new}, {nullptr, nullptr}};
    push_library(L, ctors);
    struct { const char* name; Vector2 v; } consts[] = {
        {"zero", {0, 0}}, {"one", {1, 1}}, {"xAxis", {1, 0}}, {"yAxis", {0, 1}}};
    for (auto& c : consts) {
        push_vector2(L, c.v);
        lua_setfield(L, -2, c.name);
    }
    set_global_table(L, "Vector2");
}

}  // namespace goblocks::script
