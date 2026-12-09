#include "luau_util.hpp"

#include <cstdio>
#include <cstdlib>

namespace goblocks::script {

void define_type(lua_State* L, int tag, const char* name, const luaL_Reg* meta,
                 const luaL_Reg* methods) {
    lua_createtable(L, 0, 8);
    lua_pushstring(L, name);
    lua_setfield(L, -2, "__type");  // typeof() and error messages use this
    lua_pushstring(L, "The metatable is locked");
    lua_setfield(L, -2, "__metatable");
    for (const luaL_Reg* r = meta; r && r->name; ++r) {
        lua_pushcfunction(L, r->func, r->name);
        lua_setfield(L, -2, r->name);
    }
    lua_getfield(L, -1, "__newindex");
    bool has_newindex = !lua_isnil(L, -1);
    lua_pop(L, 1);
    if (!has_newindex) {
        // Data types are values: v.X = 1 is an error, as in the reference engine.
        lua_pushcfunction(L, [](lua_State* L) -> int {
            luaL_error(L, "%s cannot be assigned to", luaL_checkstring(L, 2));
        }, "__newindex");
        lua_setfield(L, -2, "__newindex");
    }
    if (methods) {
        lua_createtable(L, 0, 8);
        for (const luaL_Reg* r = methods; r->name; ++r) {
            lua_pushcfunction(L, r->func, r->name);
            lua_setfield(L, -2, r->name);
        }
        lua_setreadonly(L, -1, true);
        lua_setfield(L, -2, "__methods");
    }
    lua_setreadonly(L, -1, true);
    lua_setuserdatametatable(L, tag);
}

void push_library(lua_State* L, const luaL_Reg* funcs) {
    lua_createtable(L, 0, 8);
    for (const luaL_Reg* r = funcs; r && r->name; ++r) {
        lua_pushcfunction(L, r->func, r->name);
        lua_setfield(L, -2, r->name);
    }
}

void set_global_table(lua_State* L, const char* name) {
    lua_setreadonly(L, -1, true);
    lua_setglobal(L, name);
}

bool push_method(lua_State* L, int idx, std::string_view key) {
    if (!lua_getmetatable(L, idx)) return false;
    lua_rawgetfield(L, -1, "__methods");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 2);
        return false;
    }
    lua_pushlstring(L, key.data(), key.size());
    lua_rawget(L, -2);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 3);
        return false;
    }
    lua_replace(L, -3);  // keep only the method
    lua_pop(L, 1);
    return true;
}

void member_error(lua_State* L, std::string_view key, std::string_view type) {
    luaL_error(L, "%.*s is not a valid member of %.*s", int(key.size()), key.data(),
               int(type.size()), type.data());
}

std::string fmt_float(double v) {
    char buf[32];
    float f = static_cast<float>(v);
    if (static_cast<double>(f) == v || v != v) {
        // Shortest text that reads back as the same float: 0.1f shows "0.1".
        for (int prec = 1; prec <= 9; ++prec) {
            std::snprintf(buf, sizeof buf, "%.*g", prec, double(f));
            if (std::strtof(buf, nullptr) == f) return buf;
        }
    }
    for (int prec = 1; prec <= 17; ++prec) {
        std::snprintf(buf, sizeof buf, "%.*g", prec, v);
        if (std::strtod(buf, nullptr) == v) return buf;
    }
    return buf;
}

}  // namespace goblocks::script
