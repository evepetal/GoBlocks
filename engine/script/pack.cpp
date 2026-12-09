// Packing Luau values for remotes and data stores. See pack.hpp.
#include "pack.hpp"

#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <vector>

#include "bindings.hpp"
#include "engine/codec/json.hpp"
#include "tags.hpp"

namespace goblocks::script {
namespace {

using codec::Packed;
using codec::PackedTable;

// The name typeof gives, for error messages.
const char* type_name(lua_State* L, int idx) {
    return lua_type(L, idx) == LUA_TVECTOR ? "Vector3" : luaL_typename(L, idx);
}

struct Packer {
    lua_State* L;
    PackRules rules;
    std::vector<const void*> path;  // tables being packed right now, to find cycles

    // What the value at idx becomes; nullopt means "drop it" (a remote
    // argument that cannot travel arrives as nil).
    std::optional<Packed> value(int idx, int depth) {
        Packed p;
        switch (lua_type(L, idx)) {
            case LUA_TNIL: p.data = Nil{}; return p;
            case LUA_TBOOLEAN: p.data = bool(lua_toboolean(L, idx)); return p;
            case LUA_TNUMBER: p.data = double(lua_tonumber(L, idx)); return p;
            case LUA_TSTRING: {
                size_t n = 0;
                const char* s = lua_tolstring(L, idx, &n);
                p.data = std::string(s, n);
                return p;
            }
            case LUA_TTABLE: p.data = table(idx, depth); return p;
            default: break;
        }
        // Datatypes and instances: to_value knows every one the engine has.
        Value v = to_value(L, idx);
        if (rules == PackRules::DataStore)
            luaL_error(L, "Can't store %s in DataStore.", type_name(L, idx));
        if (std::holds_alternative<Nil>(v)) return std::nullopt;
        p.data = std::move(v);
        return p;
    }

    // The string a non-string key becomes in a dictionary, or nullopt to
    // drop the field.
    std::optional<std::string> key_text(int idx) {
        switch (lua_type(L, idx)) {
            case LUA_TSTRING: {
                size_t n = 0;
                const char* s = lua_tolstring(L, idx, &n);
                return std::string(s, n);
            }
            case LUA_TNUMBER: {
                // Observed: 2 -> "2", -1 -> "-1", 1.5 -> "1".
                double d = std::trunc(lua_tonumber(L, idx));
                if (!std::isfinite(d)) return std::nullopt;  // unverified: inf and nan keys
                char buf[32];
                std::snprintf(buf, sizeof buf, "%.0f", d);
                return std::string(buf);
            }
            case LUA_TBOOLEAN: luaL_error(L, "Invalid table key type used");
            default: break;
        }
        if (rules == PackRules::DataStore)
            luaL_error(L, "Can't store a table with %s keys in DataStore.", type_name(L, idx));
        if (lua_istable(L, idx)) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "<Table> (table: %p)", lua_topointer(L, idx));
            return std::string(buf);
        }
        if (Instance* inst = to_instance(L, idx)) return "<Instance> (" + inst->name() + ")";
        return std::nullopt;  // unverified: other key types; dropped
    }

    PackedTable table(int idx, int depth) {
        if (depth >= codec::kMaxDepth) luaL_error(L, "tables are nested too deeply");
        const void* self = lua_topointer(L, idx);
        if (std::find(path.begin(), path.end(), self) != path.end()) luaL_error(L, "tables cannot be cyclic");
        path.push_back(self);
        luaL_checkstack(L, 4, "packing a table");

        PackedTable t;
        lua_rawgeti(L, idx, 1);
        bool is_array = !lua_isnil(L, -1);
        lua_pop(L, 1);
        if (is_array) {
            // The leading run t[1..n]. Other keys are dropped, but a
            // boolean key is still an error, as observed.
            for (int i = 1;; ++i) {
                lua_rawgeti(L, idx, i);
                if (lua_isnil(L, -1)) {
                    lua_pop(L, 1);
                    break;
                }
                std::optional<Packed> v = value(lua_gettop(L), depth + 1);
                t.array.push_back(v ? std::move(*v) : Packed{});
                lua_pop(L, 1);
            }
            lua_pushnil(L);
            while (lua_next(L, idx)) {
                lua_pop(L, 1);
                if (lua_isboolean(L, -1)) luaL_error(L, "Invalid table key type used");
            }
        } else {
            lua_pushnil(L);
            while (lua_next(L, idx)) {
                std::optional<std::string> key = key_text(lua_gettop(L) - 1);
                std::optional<Packed> v = value(lua_gettop(L), depth + 1);
                if (key && v) t.fields.emplace_back(std::move(*key), std::move(*v));
                lua_pop(L, 1);
            }
            // Sorted, so the same table always packs the same way. Two keys
            // that became the same text (1 and 1.5) keep the first in order.
            std::stable_sort(t.fields.begin(), t.fields.end(),
                             [](const auto& a, const auto& b) { return a.first < b.first; });
            t.fields.erase(std::unique(t.fields.begin(), t.fields.end(),
                                       [](const auto& a, const auto& b) { return a.first == b.first; }),
                           t.fields.end());
        }
        path.pop_back();
        return t;
    }
};

}  // namespace

codec::Packed pack(lua_State* L, int idx, PackRules rules) {
    Packer packer{L, rules, {}};
    std::optional<Packed> p = packer.value(lua_absindex(L, idx), 0);
    return p ? std::move(*p) : Packed{};
}

void push_packed(lua_State* L, const codec::Packed& p) {
    luaL_checkstack(L, 3, "unpacking a value");
    if (std::holds_alternative<Nil>(p.data)) {
        lua_pushnil(L);
    } else if (auto* b = std::get_if<bool>(&p.data)) {
        lua_pushboolean(L, *b);
    } else if (auto* d = std::get_if<double>(&p.data)) {
        lua_pushnumber(L, *d);
    } else if (auto* s = std::get_if<std::string>(&p.data)) {
        lua_pushlstring(L, s->data(), s->size());
    } else if (auto* v = std::get_if<Value>(&p.data)) {
        push_value(L, *v);
    } else {
        const PackedTable& t = std::get<PackedTable>(p.data);
        lua_createtable(L, int(t.array.size()), int(t.fields.size()));
        for (size_t i = 0; i < t.array.size(); ++i) {
            push_packed(L, t.array[i]);
            lua_rawseti(L, -2, int(i + 1));
        }
        for (const auto& [key, value] : t.fields) {
            lua_pushlstring(L, key.data(), key.size());
            push_packed(L, value);
            lua_rawset(L, -3);
        }
    }
}

}  // namespace goblocks::script
