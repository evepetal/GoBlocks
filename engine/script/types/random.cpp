// Random: a seeded pseudo-random generator object. Each Random has its own
// state, so two generators made with the same seed give the same numbers.
// The generator is PCG32 (O'Neill, 2014), written here from its published
// description.
#include <lua.h>
#include <lualib.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "../luau_util.hpp"
#include "math.hpp"
#include "types.hpp"

namespace goblocks::script {
namespace {

struct Pcg32 {
    uint64_t state = 0, inc = 1;

    void seed(uint64_t s) {
        state = 0;
        inc = (s << 1u) | 1u;
        next();
        state += s;
        next();
    }
    uint32_t next() {
        uint64_t old = state;
        state = old * 6364136223846793005ULL + inc;
        auto xorshifted = uint32_t(((old >> 18u) ^ old) >> 27u);
        auto rot = uint32_t(old >> 59u);
        return (xorshifted >> rot) | (xorshifted << ((32 - rot) & 31));
    }
    // Uniform double in [0, 1) with 53 random bits.
    double unit() {
        uint64_t hi = next() >> 5, lo = next() >> 6;
        return double(hi * 67108864.0 + double(lo)) / 9007199254740992.0;
    }
};

Pcg32& check(lua_State* L, int i) { return check_udata<Pcg32>(L, i, kTagRandom, "Random"); }

int m_next_number(lua_State* L) {
    Pcg32& r = check(L, 1);
    double lo = luaL_optnumber(L, 2, 0), hi = luaL_optnumber(L, 3, 1);
    lua_pushnumber(L, lo + (hi - lo) * r.unit());
    return 1;
}
int m_next_integer(lua_State* L) {
    Pcg32& r = check(L, 1);
    auto lo = int64_t(luaL_checknumber(L, 2)), hi = int64_t(luaL_checknumber(L, 3));
    if (hi < lo) luaL_error(L, "invalid argument #2 to 'NextInteger' (max must be greater than or equal to min)");
    auto span = uint64_t(hi - lo) + 1;
    lua_pushnumber(L, double(lo + int64_t(r.unit() * double(span))));
    return 1;
}
int m_next_unit_vector(lua_State* L) {
    Pcg32& r = check(L, 1);
    // Uniform on the sphere: z uniform in [-1, 1], angle uniform.
    double z = 2 * r.unit() - 1, a = 2 * 3.14159265358979323846 * r.unit();
    double s = std::sqrt(1 - z * z);
    push_vector3(L, {float(s * std::cos(a)), float(s * std::sin(a)), float(z)});
    return 1;
}
int m_shuffle(lua_State* L) {
    Pcg32& r = check(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    int n = lua_objlen(L, 2);
    for (int i = n; i > 1; --i) {  // Fisher-Yates
        int j = 1 + int(r.unit() * i);
        lua_rawgeti(L, 2, i);
        lua_rawgeti(L, 2, j);
        lua_rawseti(L, 2, i);
        lua_rawseti(L, 2, j);
    }
    return 0;
}
int m_clone(lua_State* L) {
    push_udata(L, kTagRandom, check(L, 1));
    return 1;
}
int index(lua_State* L) {
    check(L, 1);
    std::string_view k = luaL_checkstring(L, 2);
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "Random");
}
int c_new(lua_State* L) {
    Pcg32 r;
    uint64_t seed = lua_isnoneornil(L, 1)
                        ? uint64_t(std::chrono::steady_clock::now().time_since_epoch().count())
                        : uint64_t(int64_t(luaL_checknumber(L, 1)));
    r.seed(seed);
    push_udata(L, kTagRandom, r);
    return 1;
}

}  // namespace

void register_random(lua_State* L) {
    static const luaL_Reg meta[] = {{"__index", index}, {nullptr, nullptr}};
    static const luaL_Reg methods[] = {{"NextNumber", m_next_number}, {"NextInteger", m_next_integer},
                                       {"NextUnitVector", m_next_unit_vector}, {"Shuffle", m_shuffle},
                                       {"Clone", m_clone}, {nullptr, nullptr}};
    define_type(L, kTagRandom, "Random", meta, methods);
    static const luaL_Reg ctors[] = {{"new", c_new}, {nullptr, nullptr}};
    push_library(L, ctors);
    set_global_table(L, "Random");
}

}  // namespace goblocks::script
