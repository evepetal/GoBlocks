// NumberSequence and ColorSequence (values that change over 0..1, used by
// particles and beams) and their keypoints.
#include <lua.h>
#include <lualib.h>

#include <string>
#include <string_view>

#include "../luau_util.hpp"
#include "types.hpp"

namespace goblocks::script {
namespace {

NumberSequenceKeypoint& check_nkey(lua_State* L, int i) {
    return check_udata<NumberSequenceKeypoint>(L, i, kTagNumberSequenceKeypoint, "NumberSequenceKeypoint");
}
ColorSequenceKeypoint& check_ckey(lua_State* L, int i) {
    return check_udata<ColorSequenceKeypoint>(L, i, kTagColorSequenceKeypoint, "ColorSequenceKeypoint");
}
NumberSequence& check_nseq(lua_State* L, int i) { return check_udata<NumberSequence>(L, i, kTagNumberSequence, "NumberSequence"); }
ColorSequence& check_cseq(lua_State* L, int i) { return check_udata<ColorSequence>(L, i, kTagColorSequence, "ColorSequence"); }

// Keypoints must run from time 0 to time 1 in order, as the reference
// engine requires; anything else is rejected when the sequence is made.
template <class Key>
void check_times(lua_State* L, const std::vector<Key>& keys) {
    if (keys.size() < 2) luaL_error(L, "Sequence needs at least 2 keypoints");
    if (keys.front().time != 0 || keys.back().time != 1)
        luaL_error(L, "Sequence keypoints must start at time 0 and end at time 1");
    for (size_t i = 1; i < keys.size(); ++i)
        if (keys[i].time < keys[i - 1].time) luaL_error(L, "Sequence keypoints must be in time order");
}

// ---- NumberSequenceKeypoint
int nk_index(lua_State* L) {
    auto& k = check_nkey(L, 1);
    std::string_view f = luaL_checkstring(L, 2);
    if (f == "Time") { lua_pushnumber(L, k.time); return 1; }
    if (f == "Value") { lua_pushnumber(L, k.value); return 1; }
    if (f == "Envelope") { lua_pushnumber(L, k.envelope); return 1; }
    member_error(L, f, "NumberSequenceKeypoint");
}
int nk_eq(lua_State* L) {
    auto &a = check_nkey(L, 1), &b = check_nkey(L, 2);
    lua_pushboolean(L, a.time == b.time && a.value == b.value && a.envelope == b.envelope);
    return 1;
}
int nk_tostring(lua_State* L) {
    auto& k = check_nkey(L, 1);
    std::string s = fmt_float(k.time) + " " + fmt_float(k.value) + " " + fmt_float(k.envelope);
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int nk_new(lua_State* L) {
    push_udata(L, kTagNumberSequenceKeypoint,
               NumberSequenceKeypoint{check_float(L, 1), check_float(L, 2), opt_float(L, 3, 0)});
    return 1;
}

// ---- NumberSequence
int ns_index(lua_State* L) {
    auto& s = check_nseq(L, 1);
    std::string_view f = luaL_checkstring(L, 2);
    if (f == "Keypoints") {
        lua_createtable(L, int(s.keys.size()), 0);
        for (size_t i = 0; i < s.keys.size(); ++i) {
            push_udata(L, kTagNumberSequenceKeypoint, s.keys[i]);
            lua_rawseti(L, -2, int(i + 1));
        }
        return 1;
    }
    member_error(L, f, "NumberSequence");
}
int ns_eq(lua_State* L) {
    auto &a = check_nseq(L, 1), &b = check_nseq(L, 2);
    bool same = a.keys.size() == b.keys.size();
    for (size_t i = 0; same && i < a.keys.size(); ++i)
        same = a.keys[i].time == b.keys[i].time && a.keys[i].value == b.keys[i].value &&
               a.keys[i].envelope == b.keys[i].envelope;
    lua_pushboolean(L, same);
    return 1;
}
int ns_tostring(lua_State* L) {
    std::string out;
    for (auto& k : check_nseq(L, 1).keys) out += fmt_float(k.time) + " " + fmt_float(k.value) + " " + fmt_float(k.envelope) + " ";
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}
int ns_new(lua_State* L) {
    NumberSequence s;
    if (lua_istable(L, 1)) {
        for (int i = 1, n = lua_objlen(L, 1); i <= n; ++i) {
            lua_rawgeti(L, 1, i);
            s.keys.push_back(check_nkey(L, -1));
            lua_pop(L, 1);
        }
        check_times(L, s.keys);
    } else {
        float a = check_float(L, 1);
        float b = opt_float(L, 2, a);
        s.keys = {{0, a, 0}, {1, b, 0}};
    }
    push_udata(L, kTagNumberSequence, std::move(s));
    return 1;
}

// ---- ColorSequenceKeypoint
int ck_index(lua_State* L) {
    auto& k = check_ckey(L, 1);
    std::string_view f = luaL_checkstring(L, 2);
    if (f == "Time") { lua_pushnumber(L, k.time); return 1; }
    if (f == "Value") { push_color3(L, k.value); return 1; }
    member_error(L, f, "ColorSequenceKeypoint");
}
int ck_eq(lua_State* L) {
    auto &a = check_ckey(L, 1), &b = check_ckey(L, 2);
    lua_pushboolean(L, a.time == b.time && a.value.r == b.value.r && a.value.g == b.value.g && a.value.b == b.value.b);
    return 1;
}
int ck_new(lua_State* L) {
    push_udata(L, kTagColorSequenceKeypoint, ColorSequenceKeypoint{check_float(L, 1), check_color3(L, 2)});
    return 1;
}

// ---- ColorSequence
int cs_index(lua_State* L) {
    auto& s = check_cseq(L, 1);
    std::string_view f = luaL_checkstring(L, 2);
    if (f == "Keypoints") {
        lua_createtable(L, int(s.keys.size()), 0);
        for (size_t i = 0; i < s.keys.size(); ++i) {
            push_udata(L, kTagColorSequenceKeypoint, s.keys[i]);
            lua_rawseti(L, -2, int(i + 1));
        }
        return 1;
    }
    member_error(L, f, "ColorSequence");
}
int cs_eq(lua_State* L) {
    auto &a = check_cseq(L, 1), &b = check_cseq(L, 2);
    bool same = a.keys.size() == b.keys.size();
    for (size_t i = 0; same && i < a.keys.size(); ++i)
        same = a.keys[i].time == b.keys[i].time && a.keys[i].value.r == b.keys[i].value.r &&
               a.keys[i].value.g == b.keys[i].value.g && a.keys[i].value.b == b.keys[i].value.b;
    lua_pushboolean(L, same);
    return 1;
}
int cs_new(lua_State* L) {
    ColorSequence s;
    if (lua_istable(L, 1)) {
        for (int i = 1, n = lua_objlen(L, 1); i <= n; ++i) {
            lua_rawgeti(L, 1, i);
            s.keys.push_back(check_ckey(L, -1));
            lua_pop(L, 1);
        }
        check_times(L, s.keys);
    } else {
        Color3 a = check_color3(L, 1);
        Color3 b = lua_isnoneornil(L, 2) ? a : check_color3(L, 2);
        s.keys = {{0, a}, {1, b}};
    }
    push_udata(L, kTagColorSequence, std::move(s));
    return 1;
}

void library(lua_State* L, const char* name, lua_CFunction ctor) {
    const luaL_Reg ctors[] = {{"new", ctor}, {nullptr, nullptr}};
    push_library(L, ctors);
    set_global_table(L, name);
}

}  // namespace

void register_sequences(lua_State* L) {
    static const luaL_Reg nk[] = {{"__index", nk_index}, {"__eq", nk_eq}, {"__tostring", nk_tostring}, {nullptr, nullptr}};
    define_type(L, kTagNumberSequenceKeypoint, "NumberSequenceKeypoint", nk);
    library(L, "NumberSequenceKeypoint", nk_new);

    static const luaL_Reg ns[] = {{"__index", ns_index}, {"__eq", ns_eq}, {"__tostring", ns_tostring}, {nullptr, nullptr}};
    define_type(L, kTagNumberSequence, "NumberSequence", ns);
    register_dtor<NumberSequence>(L, kTagNumberSequence);
    library(L, "NumberSequence", ns_new);

    static const luaL_Reg ck[] = {{"__index", ck_index}, {"__eq", ck_eq}, {nullptr, nullptr}};
    define_type(L, kTagColorSequenceKeypoint, "ColorSequenceKeypoint", ck);
    library(L, "ColorSequenceKeypoint", ck_new);

    static const luaL_Reg cs[] = {{"__index", cs_index}, {"__eq", cs_eq}, {nullptr, nullptr}};
    define_type(L, kTagColorSequence, "ColorSequence", cs);
    register_dtor<ColorSequence>(L, kTagColorSequence);
    library(L, "ColorSequence", cs_new);
}

}  // namespace goblocks::script
