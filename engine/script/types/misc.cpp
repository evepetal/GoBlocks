// The small value types: Faces, Axes, PhysicalProperties,
// NumberRange, Ray, Region3, Vector3int16 and Vector2int16.
#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>

#include "../bindings.hpp"
#include "../luau_util.hpp"
#include "math.hpp"
#include "types.hpp"

namespace goblocks::script {

using namespace math;

void push_faces(lua_State* L, Faces f) { push_udata(L, kTagFaces, f); }
Faces check_faces(lua_State* L, int idx) { return check_udata<Faces>(L, idx, kTagFaces, "Faces"); }
void push_physical_properties(lua_State* L, const PhysicalProperties& p) { push_udata(L, kTagPhysicalProperties, p); }
PhysicalProperties check_physical_properties(lua_State* L, int idx) {
    return check_udata<PhysicalProperties>(L, idx, kTagPhysicalProperties, "PhysicalProperties");
}

namespace {

void push_text(lua_State* L, const std::string& s) { lua_pushlstring(L, s.data(), s.size()); }

// NormalId order: Right, Top, Back, Left, Bottom, Front (0..5).
const char* const kFaceNames[] = {"Right", "Top", "Back", "Left", "Bottom", "Front"};

int face_bit(std::string_view k) {
    for (int i = 0; i < 6; ++i)
        if (k == kFaceNames[i]) return i;
    return -1;
}

// Faces.new / Axes.new take Enum.NormalId items, their numbers or names.
int normal_id_arg(lua_State* L, int idx) {
    const api::EnumInfo* info = Reflection::get().find_enum("NormalId");
    EnumValue e;
    if (info && resolve_enum(L, idx, *info, e)) return e.value;
    return -1;
}

// ---- Faces
int f_index(lua_State* L) {
    Faces f = check_faces(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    int bit = face_bit(k);
    if (bit >= 0) { lua_pushboolean(L, (f.mask >> bit) & 1); return 1; }
    member_error(L, k, "Faces");
}
int f_tostring(lua_State* L) {
    Faces f = check_faces(L, 1);
    std::string s;
    for (int i = 0; i < 6; ++i)
        if ((f.mask >> i) & 1) s += (s.empty() ? "" : ", ") + std::string(kFaceNames[i]);
    push_text(L, s);
    return 1;
}
int f_eq(lua_State* L) { lua_pushboolean(L, check_faces(L, 1).mask == check_faces(L, 2).mask); return 1; }
int f_new(lua_State* L) {
    Faces f;
    for (int i = 1, n = lua_gettop(L); i <= n; ++i) {
        int id = normal_id_arg(L, i);
        if (id < 0) luaL_typeerrorL(L, i, "Enum.NormalId");
        f.mask |= uint8_t(1u << id);
    }
    push_faces(L, f);
    return 1;
}

// ---- Axes: bits 0-2 are X, Y, Z; bits 3-8 are the six faces. A face sets
// its axis too, as the reference engine does.
int a_index(lua_State* L) {
    Axes a = check_udata<Axes>(L, 1, kTagAxes, "Axes");
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "X") { lua_pushboolean(L, a.mask & 1); return 1; }
    if (k == "Y") { lua_pushboolean(L, (a.mask >> 1) & 1); return 1; }
    if (k == "Z") { lua_pushboolean(L, (a.mask >> 2) & 1); return 1; }
    int bit = face_bit(k);
    if (bit >= 0) { lua_pushboolean(L, (a.mask >> (3 + bit)) & 1); return 1; }
    member_error(L, k, "Axes");
}
int a_eq(lua_State* L) {
    lua_pushboolean(L, check_udata<Axes>(L, 1, kTagAxes, "Axes").mask == check_udata<Axes>(L, 2, kTagAxes, "Axes").mask);
    return 1;
}
int a_new(lua_State* L) {
    Axes a;
    for (int i = 1, n = lua_gettop(L); i <= n; ++i) {
        const char* s = lua_isstring(L, i) && !lua_isnumber(L, i) ? lua_tostring(L, i) : nullptr;
        if (s && (s[0] == 'X' || s[0] == 'Y' || s[0] == 'Z') && s[1] == 0) {
            a.mask |= uint8_t(1u << (s[0] - 'X'));
            continue;
        }
        int id = normal_id_arg(L, i);
        if (id < 0) luaL_typeerrorL(L, i, "Enum.NormalId or Enum.Axis");
        a.mask |= uint8_t(1u << (3 + id)) | uint8_t(1u << (id % 3));
    }
    push_udata(L, kTagAxes, a);
    return 1;
}

// ---- PhysicalProperties
int pp_index(lua_State* L) {
    PhysicalProperties p = check_physical_properties(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Density") { lua_pushnumber(L, p.density); return 1; }
    if (k == "Friction") { lua_pushnumber(L, p.friction); return 1; }
    if (k == "Elasticity") { lua_pushnumber(L, p.elasticity); return 1; }
    if (k == "FrictionWeight") { lua_pushnumber(L, p.friction_weight); return 1; }
    if (k == "ElasticityWeight") { lua_pushnumber(L, p.elasticity_weight); return 1; }
    member_error(L, k, "PhysicalProperties");
}
int pp_tostring(lua_State* L) {
    PhysicalProperties p = check_physical_properties(L, 1);
    push_text(L, fmt_float(p.density) + ", " + fmt_float(p.friction) + ", " + fmt_float(p.elasticity) + ", " +
                     fmt_float(p.friction_weight) + ", " + fmt_float(p.elasticity_weight));
    return 1;
}
int pp_eq(lua_State* L) {
    PhysicalProperties a = check_physical_properties(L, 1), b = check_physical_properties(L, 2);
    lua_pushboolean(L, a.density == b.density && a.friction == b.friction && a.elasticity == b.elasticity &&
                           a.friction_weight == b.friction_weight && a.elasticity_weight == b.elasticity_weight);
    return 1;
}
int pp_new(lua_State* L) {
    if (!lua_isnumber(L, 1))
        luaL_error(L, "PhysicalProperties.new(Material) is not supported yet; pass density, friction and elasticity");
    PhysicalProperties p;
    p.density = check_float(L, 1);
    p.friction = check_float(L, 2);
    p.elasticity = check_float(L, 3);
    p.friction_weight = opt_float(L, 4, 1);
    p.elasticity_weight = opt_float(L, 5, 1);
    push_physical_properties(L, p);
    return 1;
}

// ---- NumberRange
int nr_index(lua_State* L) {
    auto& r = check_udata<NumberRange>(L, 1, kTagNumberRange, "NumberRange");
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Min") { lua_pushnumber(L, r.min); return 1; }
    if (k == "Max") { lua_pushnumber(L, r.max); return 1; }
    member_error(L, k, "NumberRange");
}
int nr_tostring(lua_State* L) {
    auto& r = check_udata<NumberRange>(L, 1, kTagNumberRange, "NumberRange");
    push_text(L, fmt_float(r.min) + " " + fmt_float(r.max) + " ");
    return 1;
}
int nr_eq(lua_State* L) {
    auto& a = check_udata<NumberRange>(L, 1, kTagNumberRange, "NumberRange");
    auto& b = check_udata<NumberRange>(L, 2, kTagNumberRange, "NumberRange");
    lua_pushboolean(L, a.min == b.min && a.max == b.max);
    return 1;
}
int nr_new(lua_State* L) {
    float lo = check_float(L, 1);
    float hi = opt_float(L, 2, lo);
    if (hi < lo) luaL_error(L, "NumberRange: invalid range");
    push_udata(L, kTagNumberRange, NumberRange{lo, hi});
    return 1;
}

// ---- Ray
Ray& check_ray(lua_State* L, int idx) { return check_udata<Ray>(L, idx, kTagRay, "Ray"); }
Vector3 closest_point(const Ray& r, Vector3 p) {
    Vector3 d = unit(r.direction);
    float t = std::max(0.f, dot(sub(p, r.origin), d));
    return add(r.origin, scale(d, t));
}
int ray_index(lua_State* L) {
    Ray& r = check_ray(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Origin") { push_vector3(L, r.origin); return 1; }
    if (k == "Direction") { push_vector3(L, r.direction); return 1; }
    if (k == "Unit") { push_udata(L, kTagRay, Ray{r.origin, unit(r.direction)}); return 1; }
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "Ray");
}
int ray_tostring(lua_State* L) {
    Ray& r = check_ray(L, 1);
    push_text(L, "{" + fmt_float(r.origin.x) + ", " + fmt_float(r.origin.y) + ", " + fmt_float(r.origin.z) + "}, {" +
                     fmt_float(r.direction.x) + ", " + fmt_float(r.direction.y) + ", " + fmt_float(r.direction.z) + "}");
    return 1;
}
int ray_eq(lua_State* L) {
    Ray &a = check_ray(L, 1), &b = check_ray(L, 2);
    lua_pushboolean(L, std::memcmp(&a, &b, sizeof(Ray)) == 0);
    return 1;
}
int ray_closest(lua_State* L) { push_vector3(L, closest_point(check_ray(L, 1), check_vector3(L, 2))); return 1; }
int ray_distance(lua_State* L) {
    Vector3 p = check_vector3(L, 2);
    lua_pushnumber(L, length(sub(p, closest_point(check_ray(L, 1), p))));
    return 1;
}
int ray_new(lua_State* L) {
    Ray r{lua_isnoneornil(L, 1) ? Vector3{} : check_vector3(L, 1), lua_isnoneornil(L, 2) ? Vector3{} : check_vector3(L, 2)};
    push_udata(L, kTagRay, r);
    return 1;
}

// ---- Region3
int reg_index(lua_State* L) {
    auto& r = check_udata<Region3>(L, 1, kTagRegion3, "Region3");
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "CFrame") {
        CFrame c;
        c.pos = scale(add(r.min, r.max), 0.5f);
        push_cframe(L, c);
        return 1;
    }
    if (k == "Size") { push_vector3(L, sub(r.max, r.min)); return 1; }
    member_error(L, k, "Region3");
}
int reg_new(lua_State* L) {
    Vector3 a = check_vector3(L, 1), b = check_vector3(L, 2);
    push_udata(L, kTagRegion3, Region3{{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)},
                                       {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}});
    return 1;
}

// ---- Vector3int16 / Vector2int16
int16_t clamp16(lua_State* L, int idx) {
    double d = luaL_optnumber(L, idx, 0);
    return int16_t(std::clamp(d, -32768.0, 32767.0));
}
int v3i_index(lua_State* L) {
    auto& v = check_udata<Vector3int16>(L, 1, kTagVector3int16, "Vector3int16");
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "X") { lua_pushinteger(L, v.x); return 1; }
    if (k == "Y") { lua_pushinteger(L, v.y); return 1; }
    if (k == "Z") { lua_pushinteger(L, v.z); return 1; }
    member_error(L, k, "Vector3int16");
}
int v3i_tostring(lua_State* L) {
    auto& v = check_udata<Vector3int16>(L, 1, kTagVector3int16, "Vector3int16");
    push_text(L, std::to_string(v.x) + ", " + std::to_string(v.y) + ", " + std::to_string(v.z));
    return 1;
}
int v3i_eq(lua_State* L) {
    auto& a = check_udata<Vector3int16>(L, 1, kTagVector3int16, "Vector3int16");
    auto& b = check_udata<Vector3int16>(L, 2, kTagVector3int16, "Vector3int16");
    lua_pushboolean(L, a.x == b.x && a.y == b.y && a.z == b.z);
    return 1;
}
int v3i_new(lua_State* L) { push_udata(L, kTagVector3int16, Vector3int16{clamp16(L, 1), clamp16(L, 2), clamp16(L, 3)}); return 1; }
int v2i_index(lua_State* L) {
    auto& v = check_udata<Vector2int16>(L, 1, kTagVector2int16, "Vector2int16");
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "X") { lua_pushinteger(L, v.x); return 1; }
    if (k == "Y") { lua_pushinteger(L, v.y); return 1; }
    member_error(L, k, "Vector2int16");
}
int v2i_tostring(lua_State* L) {
    auto& v = check_udata<Vector2int16>(L, 1, kTagVector2int16, "Vector2int16");
    push_text(L, std::to_string(v.x) + ", " + std::to_string(v.y));
    return 1;
}
int v2i_eq(lua_State* L) {
    auto& a = check_udata<Vector2int16>(L, 1, kTagVector2int16, "Vector2int16");
    auto& b = check_udata<Vector2int16>(L, 2, kTagVector2int16, "Vector2int16");
    lua_pushboolean(L, a.x == b.x && a.y == b.y);
    return 1;
}
int v2i_new(lua_State* L) { push_udata(L, kTagVector2int16, Vector2int16{clamp16(L, 1), clamp16(L, 2)}); return 1; }

void library(lua_State* L, const char* name, lua_CFunction ctor) {
    const luaL_Reg ctors[] = {{"new", ctor}, {nullptr, nullptr}};
    push_library(L, ctors);
    set_global_table(L, name);
}

}  // namespace

void register_misc_types(lua_State* L) {
    static const luaL_Reg f[] = {{"__index", f_index}, {"__tostring", f_tostring}, {"__eq", f_eq}, {nullptr, nullptr}};
    define_type(L, kTagFaces, "Faces", f);
    library(L, "Faces", f_new);

    static const luaL_Reg a[] = {{"__index", a_index}, {"__eq", a_eq}, {nullptr, nullptr}};
    define_type(L, kTagAxes, "Axes", a);
    library(L, "Axes", a_new);

    static const luaL_Reg pp[] = {{"__index", pp_index}, {"__tostring", pp_tostring}, {"__eq", pp_eq}, {nullptr, nullptr}};
    define_type(L, kTagPhysicalProperties, "PhysicalProperties", pp);
    library(L, "PhysicalProperties", pp_new);

    static const luaL_Reg nr[] = {{"__index", nr_index}, {"__tostring", nr_tostring}, {"__eq", nr_eq}, {nullptr, nullptr}};
    define_type(L, kTagNumberRange, "NumberRange", nr);
    library(L, "NumberRange", nr_new);

    static const luaL_Reg ray[] = {{"__index", ray_index}, {"__tostring", ray_tostring}, {"__eq", ray_eq}, {nullptr, nullptr}};
    static const luaL_Reg ray_methods[] = {{"ClosestPoint", ray_closest}, {"Distance", ray_distance}, {nullptr, nullptr}};
    define_type(L, kTagRay, "Ray", ray, ray_methods);
    library(L, "Ray", ray_new);

    static const luaL_Reg reg[] = {{"__index", reg_index}, {nullptr, nullptr}};
    define_type(L, kTagRegion3, "Region3", reg);
    library(L, "Region3", reg_new);

    static const luaL_Reg v3i[] = {{"__index", v3i_index}, {"__tostring", v3i_tostring}, {"__eq", v3i_eq}, {nullptr, nullptr}};
    define_type(L, kTagVector3int16, "Vector3int16", v3i);
    library(L, "Vector3int16", v3i_new);

    static const luaL_Reg v2i[] = {{"__index", v2i_index}, {"__tostring", v2i_tostring}, {"__eq", v2i_eq}, {nullptr, nullptr}};
    define_type(L, kTagVector2int16, "Vector2int16", v2i);
    library(L, "Vector2int16", v2i_new);
}

}  // namespace goblocks::script
