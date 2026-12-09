// Lighting's methods: the clock in minutes and where the sun and moon are.
// The maths is in engine/core/lighting.hpp, shared with the renderer, so a
// script's GetSunDirection always matches the light it sees.
#include <lua.h>
#include <lualib.h>

#include "bindings.hpp"
#include "engine/core/lighting.hpp"
#include "luau_util.hpp"

namespace goblocks::script {

namespace {

double number(const Instance& lighting, const char* prop) { return std::get<double>(lighting.get(prop)); }

int m_get_minutes_after_midnight(lua_State* L) {
    lua_pushnumber(L, number(check_instance(L, 1), "ClockTime") * 60);
    return 1;
}

int m_set_minutes_after_midnight(lua_State* L) {
    Instance& lighting = check_instance(L, 1);
    const double minutes = luaL_checknumber(L, 2);
    guarded(L, [&] { lighting.set("ClockTime", Value{minutes / 60}, Access::Script); });
    return 0;
}

int m_get_sun_direction(lua_State* L) {
    const Instance& l = check_instance(L, 1);
    push_value(L, Value{sun_direction(number(l, "ClockTime"), number(l, "GeographicLatitude"))});
    return 1;
}

int m_get_moon_direction(lua_State* L) {
    const Instance& l = check_instance(L, 1);
    push_value(L, Value{moon_direction(number(l, "ClockTime"), number(l, "GeographicLatitude"))});
    return 1;
}

int m_get_moon_phase(lua_State* L) {
    check_instance(L, 1);
    lua_pushnumber(L, 0.75);  // Studio returned 0.75 at every time probed
    return 1;
}

const luaL_Reg kLightingMethods[] = {{"GetMinutesAfterMidnight", m_get_minutes_after_midnight},
                                     {"SetMinutesAfterMidnight", m_set_minutes_after_midnight},
                                     {"GetSunDirection", m_get_sun_direction},
                                     {"GetMoonDirection", m_get_moon_direction},
                                     {"GetMoonPhase", m_get_moon_phase},
                                     {nullptr, nullptr}};

}  // namespace

void register_lighting_api(lua_State* L) { add_class_methods(L, "Lighting", kLightingMethods); }

}  // namespace goblocks::script
