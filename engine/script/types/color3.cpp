// Color3: an RGB colour with channels from 0 to 1.
#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

#include "../luau_util.hpp"
#include "types.hpp"

namespace goblocks::script {

void push_color3(lua_State* L, const Color3& c) { push_udata(L, kTagColor3, c); }
Color3 check_color3(lua_State* L, int idx) { return check_udata<Color3>(L, idx, kTagColor3, "Color3"); }

namespace {

void to_hsv(Color3 c, float& h, float& s, float& v) {
    float mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b});
    float d = mx - mn;
    v = mx;
    s = mx > 0 ? d / mx : 0;
    if (d == 0) h = 0;
    else if (mx == c.r) h = std::fmod((c.g - c.b) / d + 6, 6.f) / 6;
    else if (mx == c.g) h = ((c.b - c.r) / d + 2) / 6;
    else h = ((c.r - c.g) / d + 4) / 6;
}

Color3 from_hsv(float h, float s, float v) {
    h = h - std::floor(h);
    float i = std::floor(h * 6), f = h * 6 - i;
    float p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
    switch (int(i) % 6) {
        case 0: return {v, t, p};
        case 1: return {q, v, p};
        case 2: return {p, v, t};
        case 3: return {p, q, v};
        case 4: return {t, p, v};
        default: return {v, p, q};
    }
}

int byte_of(float x) { return int(std::lround(std::clamp(x, 0.f, 1.f) * 255)); }

int index(lua_State* L) {
    Color3 c = check_color3(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "R" || k == "r") { lua_pushnumber(L, c.r); return 1; }
    if (k == "G" || k == "g") { lua_pushnumber(L, c.g); return 1; }
    if (k == "B" || k == "b") { lua_pushnumber(L, c.b); return 1; }
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "Color3");
}
int tostring(lua_State* L) {
    Color3 c = check_color3(L, 1);
    std::string s = fmt_float(c.r) + ", " + fmt_float(c.g) + ", " + fmt_float(c.b);
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int eq(lua_State* L) {
    Color3 a = check_color3(L, 1), b = check_color3(L, 2);
    lua_pushboolean(L, a.r == b.r && a.g == b.g && a.b == b.b);
    return 1;
}

int m_lerp(lua_State* L) {
    Color3 a = check_color3(L, 1), b = check_color3(L, 2);
    float t = check_float(L, 3);
    push_color3(L, {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t});
    return 1;
}
int m_to_hsv(lua_State* L) {
    float h, s, v;
    to_hsv(check_color3(L, 1), h, s, v);
    lua_pushnumber(L, h);
    lua_pushnumber(L, s);
    lua_pushnumber(L, v);
    return 3;
}
int m_to_hex(lua_State* L) {
    Color3 c = check_color3(L, 1);
    char buf[8];
    std::snprintf(buf, sizeof buf, "%02x%02x%02x", byte_of(c.r), byte_of(c.g), byte_of(c.b));
    lua_pushstring(L, buf);
    return 1;
}

int c_new(lua_State* L) { push_color3(L, {opt_float(L, 1, 0), opt_float(L, 2, 0), opt_float(L, 3, 0)}); return 1; }
int c_from_rgb(lua_State* L) {
    push_color3(L, {opt_float(L, 1, 0) / 255, opt_float(L, 2, 0) / 255, opt_float(L, 3, 0) / 255});
    return 1;
}
int c_from_hsv(lua_State* L) { push_color3(L, from_hsv(check_float(L, 1), check_float(L, 2), check_float(L, 3))); return 1; }
int c_to_hsv(lua_State* L) { return m_to_hsv(L); }
int c_from_hex(lua_State* L) {
    std::string_view s = luaL_checkstring(L, 1);
    if (!s.empty() && s[0] == '#') s.remove_prefix(1);
    auto hex = [&](size_t i) -> int {
        char ch = s[i];
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    int rgb[3] = {0, 0, 0};
    bool ok = s.size() == 6 || s.size() == 3;
    for (size_t i = 0; ok && i < 3; ++i) {
        int hi, lo;
        if (s.size() == 6) { hi = hex(i * 2); lo = hex(i * 2 + 1); }
        else { hi = lo = hex(i); }
        ok = hi >= 0 && lo >= 0;
        rgb[i] = hi * 16 + lo;
    }
    if (!ok) luaL_error(L, "Unable to convert characters to hex value");
    push_color3(L, {rgb[0] / 255.f, rgb[1] / 255.f, rgb[2] / 255.f});
    return 1;
}

}  // namespace

void register_color3(lua_State* L) {
    static const luaL_Reg meta[] = {{"__index", index}, {"__tostring", tostring}, {"__eq", eq}, {nullptr, nullptr}};
    static const luaL_Reg methods[] = {{"Lerp", m_lerp}, {"ToHSV", m_to_hsv}, {"ToHex", m_to_hex}, {nullptr, nullptr}};
    define_type(L, kTagColor3, "Color3", meta, methods);
    static const luaL_Reg ctors[] = {{"new", c_new}, {"fromRGB", c_from_rgb}, {"fromHSV", c_from_hsv},
                                     {"toHSV", c_to_hsv}, {"fromHex", c_from_hex}, {nullptr, nullptr}};
    push_library(L, ctors);
    set_global_table(L, "Color3");
}

}  // namespace goblocks::script
