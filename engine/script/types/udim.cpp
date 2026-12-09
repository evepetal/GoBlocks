// UDim, UDim2 and Rect: the GUI layout values.
#include <lua.h>
#include <lualib.h>

#include <string>
#include <string_view>

#include "../luau_util.hpp"
#include "types.hpp"

namespace goblocks::script {

void push_udim(lua_State* L, const UDim& u) { push_udata(L, kTagUDim, u); }
UDim check_udim(lua_State* L, int idx) { return check_udata<UDim>(L, idx, kTagUDim, "UDim"); }
void push_udim2(lua_State* L, const UDim2& u) { push_udata(L, kTagUDim2, u); }
UDim2 check_udim2(lua_State* L, int idx) { return check_udata<UDim2>(L, idx, kTagUDim2, "UDim2"); }
void push_rect(lua_State* L, const Rect& r) { push_udata(L, kTagRect, r); }
Rect check_rect(lua_State* L, int idx) { return check_udata<Rect>(L, idx, kTagRect, "Rect"); }

namespace {

int32_t opt_int(lua_State* L, int idx) { return int32_t(luaL_optnumber(L, idx, 0)); }
std::string udim_text(UDim u) { return fmt_float(u.scale) + ", " + std::to_string(u.offset); }
UDim add(UDim a, UDim b) { return {a.scale + b.scale, a.offset + b.offset}; }
UDim sub(UDim a, UDim b) { return {a.scale - b.scale, a.offset - b.offset}; }
bool same(UDim a, UDim b) { return a.scale == b.scale && a.offset == b.offset; }

// ---- UDim
int u_index(lua_State* L) {
    UDim u = check_udim(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Scale") { lua_pushnumber(L, u.scale); return 1; }
    if (k == "Offset") { lua_pushinteger(L, u.offset); return 1; }
    member_error(L, k, "UDim");
}
int u_tostring(lua_State* L) { std::string s = udim_text(check_udim(L, 1)); lua_pushlstring(L, s.data(), s.size()); return 1; }
int u_eq(lua_State* L) { lua_pushboolean(L, same(check_udim(L, 1), check_udim(L, 2))); return 1; }
int u_add(lua_State* L) { push_udim(L, add(check_udim(L, 1), check_udim(L, 2))); return 1; }
int u_sub(lua_State* L) { push_udim(L, sub(check_udim(L, 1), check_udim(L, 2))); return 1; }
int u_unm(lua_State* L) { UDim u = check_udim(L, 1); push_udim(L, {-u.scale, -u.offset}); return 1; }
int u_new(lua_State* L) { push_udim(L, {opt_float(L, 1, 0), opt_int(L, 2)}); return 1; }

// ---- UDim2
int u2_index(lua_State* L) {
    UDim2 u = check_udim2(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "X" || k == "Width") { push_udim(L, u.x); return 1; }
    if (k == "Y" || k == "Height") { push_udim(L, u.y); return 1; }
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "UDim2");
}
int u2_tostring(lua_State* L) {
    UDim2 u = check_udim2(L, 1);
    std::string s = "{" + udim_text(u.x) + "}, {" + udim_text(u.y) + "}";
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int u2_eq(lua_State* L) {
    UDim2 a = check_udim2(L, 1), b = check_udim2(L, 2);
    lua_pushboolean(L, same(a.x, b.x) && same(a.y, b.y));
    return 1;
}
int u2_add(lua_State* L) { UDim2 a = check_udim2(L, 1), b = check_udim2(L, 2); push_udim2(L, {add(a.x, b.x), add(a.y, b.y)}); return 1; }
int u2_sub(lua_State* L) { UDim2 a = check_udim2(L, 1), b = check_udim2(L, 2); push_udim2(L, {sub(a.x, b.x), sub(a.y, b.y)}); return 1; }
int u2_unm(lua_State* L) { UDim2 a = check_udim2(L, 1); push_udim2(L, {{-a.x.scale, -a.x.offset}, {-a.y.scale, -a.y.offset}}); return 1; }
int u2_lerp(lua_State* L) {
    UDim2 a = check_udim2(L, 1), b = check_udim2(L, 2);
    float t = check_float(L, 3);
    auto mix = [t](UDim p, UDim q) {
        return UDim{p.scale + (q.scale - p.scale) * t, int32_t(float(p.offset) + float(q.offset - p.offset) * t)};
    };
    push_udim2(L, {mix(a.x, b.x), mix(a.y, b.y)});
    return 1;
}
int u2_new(lua_State* L) {
    if (lua_userdatatag(L, 1) == kTagUDim) {
        push_udim2(L, {check_udim(L, 1), check_udim(L, 2)});
        return 1;
    }
    push_udim2(L, {{opt_float(L, 1, 0), opt_int(L, 2)}, {opt_float(L, 3, 0), opt_int(L, 4)}});
    return 1;
}
int u2_from_scale(lua_State* L) { push_udim2(L, {{opt_float(L, 1, 0), 0}, {opt_float(L, 2, 0), 0}}); return 1; }
int u2_from_offset(lua_State* L) { push_udim2(L, {{0, opt_int(L, 1)}, {0, opt_int(L, 2)}}); return 1; }

// ---- Rect
int r_index(lua_State* L) {
    Rect r = check_rect(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Min") { push_vector2(L, r.min); return 1; }
    if (k == "Max") { push_vector2(L, r.max); return 1; }
    if (k == "Width") { lua_pushnumber(L, r.max.x - r.min.x); return 1; }
    if (k == "Height") { lua_pushnumber(L, r.max.y - r.min.y); return 1; }
    member_error(L, k, "Rect");
}
int r_tostring(lua_State* L) {
    Rect r = check_rect(L, 1);
    std::string s = fmt_float(r.min.x) + ", " + fmt_float(r.min.y) + ", " + fmt_float(r.max.x) + ", " + fmt_float(r.max.y);
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int r_eq(lua_State* L) {
    Rect a = check_rect(L, 1), b = check_rect(L, 2);
    lua_pushboolean(L, a.min.x == b.min.x && a.min.y == b.min.y && a.max.x == b.max.x && a.max.y == b.max.y);
    return 1;
}
int r_new(lua_State* L) {
    if (lua_userdatatag(L, 1) == kTagVector2) {
        push_rect(L, {check_vector2(L, 1), check_vector2(L, 2)});
        return 1;
    }
    push_rect(L, {{opt_float(L, 1, 0), opt_float(L, 2, 0)}, {opt_float(L, 3, 0), opt_float(L, 4, 0)}});
    return 1;
}

}  // namespace

void register_udim(lua_State* L) {
    static const luaL_Reg umeta[] = {{"__index", u_index}, {"__tostring", u_tostring}, {"__eq", u_eq},
                                     {"__add", u_add}, {"__sub", u_sub}, {"__unm", u_unm}, {nullptr, nullptr}};
    define_type(L, kTagUDim, "UDim", umeta);
    static const luaL_Reg uctors[] = {{"new", u_new}, {nullptr, nullptr}};
    push_library(L, uctors);
    set_global_table(L, "UDim");

    static const luaL_Reg u2meta[] = {{"__index", u2_index}, {"__tostring", u2_tostring}, {"__eq", u2_eq},
                                      {"__add", u2_add}, {"__sub", u2_sub}, {"__unm", u2_unm}, {nullptr, nullptr}};
    static const luaL_Reg u2methods[] = {{"Lerp", u2_lerp}, {nullptr, nullptr}};
    define_type(L, kTagUDim2, "UDim2", u2meta, u2methods);
    static const luaL_Reg u2ctors[] = {{"new", u2_new}, {"fromScale", u2_from_scale},
                                       {"fromOffset", u2_from_offset}, {nullptr, nullptr}};
    push_library(L, u2ctors);
    set_global_table(L, "UDim2");

    static const luaL_Reg rmeta[] = {{"__index", r_index}, {"__tostring", r_tostring}, {"__eq", r_eq}, {nullptr, nullptr}};
    define_type(L, kTagRect, "Rect", rmeta);
    static const luaL_Reg rctors[] = {{"new", r_new}, {nullptr, nullptr}};
    push_library(L, rctors);
    set_global_table(L, "Rect");
}

}  // namespace goblocks::script
