// CFrame: a position and rotation. The rotation is stored as a 3x3 matrix
// whose columns are the right, up and back directions; LookVector is -back.
#include <lua.h>
#include <lualib.h>

#include <cmath>
#include <string>
#include <string_view>

#include "../luau_util.hpp"
#include "math.hpp"
#include "types.hpp"

namespace goblocks::script {

using namespace math;

void push_cframe(lua_State* L, const CFrame& c) { push_udata(L, kTagCFrame, c); }
const CFrame& check_cframe(lua_State* L, int idx) { return check_udata<CFrame>(L, idx, kTagCFrame, "CFrame"); }

namespace {

CFrame make(Vector3 pos, const Mat3& rot = Mat3{1, 0, 0, 0, 1, 0, 0, 0, 1}) {
    CFrame c;
    c.pos = pos;
    c.rot = rot;
    return c;
}

Mat3 look_rotation(Vector3 look, Vector3 up) {
    look = unit(look);
    if (length(look) == 0) return Mat3{1, 0, 0, 0, 1, 0, 0, 0, 1};
    Vector3 right = cross(look, up);
    // Looking straight along `up` leaves right undefined; any perpendicular
    // axis is a valid answer, so pick one from the Z axis.
    if (length(right) < 1e-6f) right = cross(look, Vector3{0, 0, 1});
    right = unit(right);
    Vector3 new_up = cross(right, look);
    return from_columns(right, new_up, scale(look, -1));
}

int index(lua_State* L) {
    const CFrame& c = check_cframe(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Position" || k == "p") { push_vector3(L, c.pos); return 1; }
    if (k == "X" || k == "x") { lua_pushnumber(L, c.pos.x); return 1; }
    if (k == "Y" || k == "y") { lua_pushnumber(L, c.pos.y); return 1; }
    if (k == "Z" || k == "z") { lua_pushnumber(L, c.pos.z); return 1; }
    if (k == "LookVector" || k == "lookVector") { push_vector3(L, scale(column(c.rot, 2), -1)); return 1; }
    if (k == "RightVector" || k == "rightVector" || k == "XVector") { push_vector3(L, column(c.rot, 0)); return 1; }
    if (k == "UpVector" || k == "upVector" || k == "YVector") { push_vector3(L, column(c.rot, 1)); return 1; }
    if (k == "ZVector") { push_vector3(L, column(c.rot, 2)); return 1; }
    if (k == "Rotation") { push_cframe(L, make({}, c.rot)); return 1; }
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "CFrame");
}

int tostring(lua_State* L) {
    const CFrame& c = check_cframe(L, 1);
    std::string s = fmt_float(c.pos.x) + ", " + fmt_float(c.pos.y) + ", " + fmt_float(c.pos.z);
    for (float r : c.rot) s += ", " + fmt_float(r);
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

int eq(lua_State* L) {
    const CFrame& a = check_cframe(L, 1);
    const CFrame& b = check_cframe(L, 2);
    lua_pushboolean(L, a.pos.x == b.pos.x && a.pos.y == b.pos.y && a.pos.z == b.pos.z && a.rot == b.rot);
    return 1;
}

int mul(lua_State* L) {
    const CFrame& a = check_cframe(L, 1);
    if (is_vector3(L, 2)) {
        push_vector3(L, add(a.pos, math::mul(a.rot, check_vector3(L, 2))));
        return 1;
    }
    push_cframe(L, compose(a, check_cframe(L, 2)));
    return 1;
}
int add_(lua_State* L) {
    CFrame c = check_cframe(L, 1);
    c.pos = add(c.pos, check_vector3(L, 2));
    push_cframe(L, c);
    return 1;
}
int sub_(lua_State* L) {
    CFrame c = check_cframe(L, 1);
    c.pos = sub(c.pos, check_vector3(L, 2));
    push_cframe(L, c);
    return 1;
}

int m_inverse(lua_State* L) { push_cframe(L, inverse(check_cframe(L, 1))); return 1; }
int m_lerp(lua_State* L) { push_cframe(L, lerp(check_cframe(L, 1), check_cframe(L, 2), check_float(L, 3))); return 1; }
int m_orthonormalize(lua_State* L) {
    CFrame c = check_cframe(L, 1);
    c.rot = orthonormalize(c.rot);
    push_cframe(L, c);
    return 1;
}

// The *Space methods take any number of arguments and return one result each.
int m_to_world_space(lua_State* L) {
    CFrame c = check_cframe(L, 1);
    int n = lua_gettop(L);
    if (n < 2) { push_cframe(L, c); return 1; }
    for (int i = 2; i <= n; ++i) push_cframe(L, compose(c, check_cframe(L, i)));
    return n - 1;
}
int m_to_object_space(lua_State* L) {
    CFrame inv = inverse(check_cframe(L, 1));
    int n = lua_gettop(L);
    if (n < 2) { push_cframe(L, inv); return 1; }
    for (int i = 2; i <= n; ++i) push_cframe(L, compose(inv, check_cframe(L, i)));
    return n - 1;
}
int m_point_to_world_space(lua_State* L) {
    CFrame c = check_cframe(L, 1);
    int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) push_vector3(L, add(c.pos, math::mul(c.rot, check_vector3(L, i))));
    return n - 1;
}
int m_point_to_object_space(lua_State* L) {
    CFrame inv = inverse(check_cframe(L, 1));
    int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) push_vector3(L, add(inv.pos, math::mul(inv.rot, check_vector3(L, i))));
    return n - 1;
}
int m_vector_to_world_space(lua_State* L) {
    CFrame c = check_cframe(L, 1);
    int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) push_vector3(L, math::mul(c.rot, check_vector3(L, i)));
    return n - 1;
}
int m_vector_to_object_space(lua_State* L) {
    Mat3 t = transpose(check_cframe(L, 1).rot);
    int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) push_vector3(L, math::mul(t, check_vector3(L, i)));
    return n - 1;
}
int m_get_components(lua_State* L) {
    const CFrame& c = check_cframe(L, 1);
    lua_pushnumber(L, c.pos.x);
    lua_pushnumber(L, c.pos.y);
    lua_pushnumber(L, c.pos.z);
    for (float r : c.rot) lua_pushnumber(L, r);
    return 12;
}
// R = Rx(a) * Ry(b) * Rz(c)
int m_to_euler_xyz(lua_State* L) {
    const Mat3& m = check_cframe(L, 1).rot;
    lua_pushnumber(L, std::atan2(-m[5], m[8]));
    lua_pushnumber(L, std::asin(std::fmax(-1.f, std::fmin(1.f, m[2]))));
    lua_pushnumber(L, std::atan2(-m[1], m[0]));
    return 3;
}
// R = Ry(y) * Rx(x) * Rz(z); returns x, y, z
int m_to_euler_yxz(lua_State* L) {
    const Mat3& m = check_cframe(L, 1).rot;
    lua_pushnumber(L, std::asin(std::fmax(-1.f, std::fmin(1.f, -m[5]))));
    lua_pushnumber(L, std::atan2(m[2], m[8]));
    lua_pushnumber(L, std::atan2(m[3], m[4]));
    return 3;
}
int m_to_axis_angle(lua_State* L) {
    float x, y, z, w;
    to_quaternion(check_cframe(L, 1).rot, x, y, z, w);
    if (w < 0) { x = -x; y = -y; z = -z; w = -w; }
    float angle = 2 * std::acos(std::fmin(1.f, w));
    float s = std::sqrt(std::fmax(0.f, 1 - w * w));
    push_vector3(L, s < 1e-6f ? Vector3{1, 0, 0} : Vector3{x / s, y / s, z / s});
    lua_pushnumber(L, angle);
    return 2;
}
int m_fuzzy_eq(lua_State* L) {
    const CFrame& a = check_cframe(L, 1);
    const CFrame& b = check_cframe(L, 2);
    float eps = opt_float(L, 3, 1e-5f);
    bool same = length(sub(a.pos, b.pos)) <= eps;
    for (int i = 0; i < 9 && same; ++i) same = std::fabs(a.rot[i] - b.rot[i]) <= eps;
    lua_pushboolean(L, same);
    return 1;
}

int c_new(lua_State* L) {
    int n = lua_gettop(L);
    if (n == 0) { push_cframe(L, make({})); return 1; }
    if (n == 1) { push_cframe(L, make(check_vector3(L, 1))); return 1; }
    if (n == 2) {  // position looking at a point (older form of lookAt)
        Vector3 pos = check_vector3(L, 1);
        push_cframe(L, make(pos, look_rotation(sub(check_vector3(L, 2), pos), {0, 1, 0})));
        return 1;
    }
    Vector3 pos{check_float(L, 1), check_float(L, 2), check_float(L, 3)};
    if (n == 3) { push_cframe(L, make(pos)); return 1; }
    if (n == 7) {
        push_cframe(L, make(pos, from_quaternion(check_float(L, 4), check_float(L, 5), check_float(L, 6), check_float(L, 7))));
        return 1;
    }
    if (n == 12) {
        Mat3 r;
        for (int i = 0; i < 9; ++i) r[size_t(i)] = check_float(L, 4 + i);
        push_cframe(L, make(pos, r));
        return 1;
    }
    luaL_error(L, "Invalid number of arguments: %d", n);
}
int c_look_at(lua_State* L) {
    Vector3 at = check_vector3(L, 1), target = check_vector3(L, 2);
    Vector3 up = lua_isnoneornil(L, 3) ? Vector3{0, 1, 0} : check_vector3(L, 3);
    push_cframe(L, make(at, look_rotation(sub(target, at), up)));
    return 1;
}
int c_look_along(lua_State* L) {
    Vector3 at = check_vector3(L, 1), dir = check_vector3(L, 2);
    Vector3 up = lua_isnoneornil(L, 3) ? Vector3{0, 1, 0} : check_vector3(L, 3);
    push_cframe(L, make(at, look_rotation(dir, up)));
    return 1;
}
int c_from_euler_xyz(lua_State* L) {
    push_cframe(L, make({}, math::mul(rot_x(check_float(L, 1)), math::mul(rot_y(check_float(L, 2)), rot_z(check_float(L, 3))))));
    return 1;
}
int c_from_euler_yxz(lua_State* L) {
    push_cframe(L, make({}, math::mul(rot_y(check_float(L, 2)), math::mul(rot_x(check_float(L, 1)), rot_z(check_float(L, 3))))));
    return 1;
}
int c_from_axis_angle(lua_State* L) {
    push_cframe(L, make({}, from_axis_angle(check_vector3(L, 1), check_float(L, 2))));
    return 1;
}
int c_from_matrix(lua_State* L) {
    Vector3 pos = check_vector3(L, 1), x = check_vector3(L, 2), y = check_vector3(L, 3);
    Vector3 z = lua_isnoneornil(L, 4) ? unit(cross(x, y)) : check_vector3(L, 4);
    push_cframe(L, make(pos, from_columns(x, y, z)));
    return 1;
}
int c_from_rotation_between(lua_State* L) {
    Vector3 a = unit(check_vector3(L, 1)), b = unit(check_vector3(L, 2));
    Vector3 axis = cross(a, b);
    float angle = std::atan2(length(axis), dot(a, b));
    if (length(axis) < 1e-6f) {
        // Parallel or opposite: any perpendicular axis works for the half turn.
        axis = cross(a, Vector3{1, 0, 0});
        if (length(axis) < 1e-6f) axis = cross(a, Vector3{0, 1, 0});
    }
    push_cframe(L, make({}, from_axis_angle(axis, angle)));
    return 1;
}

}  // namespace

void register_cframe(lua_State* L) {
    static const luaL_Reg meta[] = {{"__index", index}, {"__tostring", tostring}, {"__eq", eq},
                                    {"__mul", mul}, {"__add", add_}, {"__sub", sub_}, {nullptr, nullptr}};
    static const luaL_Reg methods[] = {
        {"Inverse", m_inverse}, {"inverse", m_inverse}, {"Lerp", m_lerp}, {"lerp", m_lerp},
        {"Orthonormalize", m_orthonormalize},
        {"ToWorldSpace", m_to_world_space}, {"toWorldSpace", m_to_world_space},
        {"ToObjectSpace", m_to_object_space}, {"toObjectSpace", m_to_object_space},
        {"PointToWorldSpace", m_point_to_world_space}, {"pointToWorldSpace", m_point_to_world_space},
        {"PointToObjectSpace", m_point_to_object_space}, {"pointToObjectSpace", m_point_to_object_space},
        {"VectorToWorldSpace", m_vector_to_world_space}, {"vectorToWorldSpace", m_vector_to_world_space},
        {"VectorToObjectSpace", m_vector_to_object_space}, {"vectorToObjectSpace", m_vector_to_object_space},
        {"GetComponents", m_get_components}, {"components", m_get_components},
        {"ToEulerAnglesXYZ", m_to_euler_xyz}, {"toEulerAnglesXYZ", m_to_euler_xyz},
        {"ToEulerAnglesYXZ", m_to_euler_yxz}, {"toEulerAnglesYXZ", m_to_euler_yxz},
        {"ToOrientation", m_to_euler_yxz}, {"ToEulerAngles", m_to_euler_xyz},
        {"ToAxisAngle", m_to_axis_angle}, {"toAxisAngle", m_to_axis_angle},
        {"FuzzyEq", m_fuzzy_eq}, {nullptr, nullptr}};
    define_type(L, kTagCFrame, "CFrame", meta, methods);

    static const luaL_Reg ctors[] = {
        {"new", c_new}, {"lookAt", c_look_at}, {"lookAlong", c_look_along},
        {"fromEulerAnglesXYZ", c_from_euler_xyz}, {"Angles", c_from_euler_xyz},
        {"fromEulerAnglesYXZ", c_from_euler_yxz}, {"fromOrientation", c_from_euler_yxz},
        {"fromAxisAngle", c_from_axis_angle}, {"fromMatrix", c_from_matrix},
        {"fromRotationBetweenVectors", c_from_rotation_between}, {nullptr, nullptr}};
    push_library(L, ctors);
    push_cframe(L, make({}));
    lua_setfield(L, -2, "identity");
    set_global_table(L, "CFrame");
}

}  // namespace goblocks::script
