// BrickColor: a colour from the fixed named palette (engine/core/brickcolor).
// Parts store it as a number; scripts make one by number, name, palette
// index or nearest colour.
#include <lua.h>
#include <lualib.h>

#include <chrono>
#include <string>
#include <string_view>

#include "../luau_util.hpp"
#include "engine/core/brickcolor.hpp"
#include "types.hpp"

namespace goblocks::script {
namespace {

constexpr int32_t kDefault = kDefaultBrickColor;  // what bad input falls back to

const BrickColorInfo& info(BrickColor b) {
    const BrickColorInfo* i = find_brick_color(b.number);
    return i ? *i : *find_brick_color(kDefault);
}

int32_t by_name(std::string_view name) {
    for (const BrickColorInfo& e : brick_colors())
        if (name == e.name) return e.number;
    return kDefault;
}

int32_t closest(Color3 c) { return nearest_brick_color(c).number; }

Color3 color_of(const BrickColorInfo& e) { return {e.r / 255.f, e.g / 255.f, e.b / 255.f}; }

int index(lua_State* L) {
    const BrickColorInfo& e = info(check_brickcolor(L, 1));
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Number") { lua_pushinteger(L, e.number); return 1; }
    if (k == "Name") { lua_pushstring(L, e.name); return 1; }
    if (k == "Color") { push_color3(L, color_of(e)); return 1; }
    if (k == "r") { lua_pushnumber(L, e.r / 255.0); return 1; }
    if (k == "g") { lua_pushnumber(L, e.g / 255.0); return 1; }
    if (k == "b") { lua_pushnumber(L, e.b / 255.0); return 1; }
    member_error(L, k, "BrickColor");
}
int tostring(lua_State* L) { lua_pushstring(L, info(check_brickcolor(L, 1)).name); return 1; }
int eq(lua_State* L) { lua_pushboolean(L, check_brickcolor(L, 1).number == check_brickcolor(L, 2).number); return 1; }

int c_new(lua_State* L) {
    int32_t n = kDefault;
    if (lua_gettop(L) >= 3) {
        n = closest({check_float(L, 1), check_float(L, 2), check_float(L, 3)});
    } else if (lua_userdatatag(L, 1) == kTagColor3) {
        n = closest(check_color3(L, 1));
    } else if (lua_type(L, 1) == LUA_TNUMBER) {
        auto want = int32_t(lua_tointeger(L, 1));
        n = find_brick_color(want) ? want : kDefault;
    } else if (lua_type(L, 1) == LUA_TSTRING) {
        n = by_name(lua_tostring(L, 1));
    } else if (!lua_isnoneornil(L, 1)) {
        luaL_typeerrorL(L, 1, "number, string or Color3");
    }
    push_brickcolor(L, {n});
    return 1;
}
int c_palette(lua_State* L) {
    auto i = int32_t(luaL_checkinteger(L, 1));
    // Colours outside the palette are stored with index -1; never match them.
    if (i < 0 || i > 127) luaL_error(L, "BrickColor.palette: index %d is outside 0 to 127", i);
    for (const BrickColorInfo& e : brick_colors())
        if (e.palette == i) {
            push_brickcolor(L, {e.number});
            return 1;
        }
    luaL_error(L, "BrickColor.palette: index %d is outside 0 to 127", i);
}
int c_random(lua_State* L) {
    // Not seeded from Random or math.random on purpose: BrickColor.random
    // has no seed in the reference engine either.
    static uint64_t state = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) | 1;
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    lua_settop(L, 0);
    lua_pushinteger(L, int(state % 128));
    return c_palette(L);
}

template <int32_t N>
int c_named(lua_State* L) {
    push_brickcolor(L, {N});
    return 1;
}

}  // namespace

void push_brickcolor(lua_State* L, BrickColor b) { push_udata(L, kTagBrickColor, b); }
BrickColor check_brickcolor(lua_State* L, int idx) { return check_udata<BrickColor>(L, idx, kTagBrickColor, "BrickColor"); }

void register_brickcolor(lua_State* L) {
    static const luaL_Reg meta[] = {{"__index", index}, {"__tostring", tostring}, {"__eq", eq}, {nullptr, nullptr}};
    define_type(L, kTagBrickColor, "BrickColor", meta);
    static const luaL_Reg ctors[] = {
        {"new", c_new}, {"palette", c_palette}, {"random", c_random},
        {"White", c_named<1>}, {"Gray", c_named<194>}, {"DarkGray", c_named<199>}, {"Black", c_named<26>},
        {"Red", c_named<21>}, {"Yellow", c_named<24>}, {"Green", c_named<28>}, {"Blue", c_named<23>},
        {nullptr, nullptr}};
    push_library(L, ctors);
    set_global_table(L, "BrickColor");
}

}  // namespace goblocks::script
