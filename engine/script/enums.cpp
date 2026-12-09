// The Enum global: Enum.Material.Plastic and friends, built from the enum
// database (api/enums.gbapi). Every enum item exists exactly once per VM, so
// scripts can compare items with == and use them as table keys.
#include <lua.h>
#include <lualib.h>

#include <cstring>
#include <string>
#include <string_view>

#include "bindings.hpp"
#include "luau_util.hpp"

namespace goblocks::script {
namespace {

struct EnumUd { const api::EnumInfo* info; };
struct EnumItemUd { EnumValue value; const char* name; const api::EnumInfo* info; };

// Registry keys for the caches: item info pointer -> item userdata, and
// enum name -> enum userdata.
const char* const kItemCache = "goblocks.enumitems";
const char* const kEnumCache = "goblocks.enums";

void push_enum(lua_State* L, const api::EnumInfo& e) {
    lua_getfield(L, LUA_REGISTRYINDEX, kEnumCache);
    lua_getfield(L, -1, e.name);
    lua_remove(L, -2);
}

void push_item(lua_State* L, const api::EnumItemInfo& item) {
    lua_getfield(L, LUA_REGISTRYINDEX, kItemCache);
    lua_pushlightuserdata(L, const_cast<api::EnumItemInfo*>(&item));
    lua_rawget(L, -2);
    lua_remove(L, -2);
}

// ---- EnumItem
int item_index(lua_State* L) {
    auto& it = check_udata<EnumItemUd>(L, 1, kTagEnumItem, "EnumItem");
    std::string_view k = luaL_checkstring(L, 2);
    if (k == "Name") { lua_pushstring(L, it.name); return 1; }
    if (k == "Value") { lua_pushinteger(L, it.value.value); return 1; }
    if (k == "EnumType") { push_enum(L, *it.info); return 1; }
    if (push_method(L, 1, k)) return 1;
    member_error(L, k, "EnumItem");
}
int item_tostring(lua_State* L) {
    auto& it = check_udata<EnumItemUd>(L, 1, kTagEnumItem, "EnumItem");
    std::string s = std::string("Enum.") + it.info->name + "." + it.name;
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int item_is_a(lua_State* L) {
    auto& it = check_udata<EnumItemUd>(L, 1, kTagEnumItem, "EnumItem");
    lua_pushboolean(L, std::strcmp(it.info->name, luaL_checkstring(L, 2)) == 0);
    return 1;
}

// ---- Enum (one enum type)
int enum_index(lua_State* L) {
    auto& e = check_udata<EnumUd>(L, 1, kTagEnum, "Enum");
    std::string_view k = luaL_checkstring(L, 2);
    for (uint16_t i = 0; i < e.info->count; ++i)
        if (k == e.info->items[i].name) {
            push_item(L, e.info->items[i]);
            return 1;
        }
    if (push_method(L, 1, k)) return 1;
    luaL_error(L, "%.*s is not a valid member of \"Enum.%s\"", int(k.size()), k.data(), e.info->name);
}
int enum_tostring(lua_State* L) {
    lua_pushstring(L, check_udata<EnumUd>(L, 1, kTagEnum, "Enum").info->name);
    return 1;
}
int enum_get_items(lua_State* L) {
    auto& e = check_udata<EnumUd>(L, 1, kTagEnum, "Enum");
    lua_createtable(L, e.info->count, 0);
    for (uint16_t i = 0; i < e.info->count; ++i) {
        push_item(L, e.info->items[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}
int enum_from_name(lua_State* L) {
    auto& e = check_udata<EnumUd>(L, 1, kTagEnum, "Enum");
    std::string_view k = luaL_checkstring(L, 2);
    for (uint16_t i = 0; i < e.info->count; ++i)
        if (k == e.info->items[i].name) { push_item(L, e.info->items[i]); return 1; }
    lua_pushnil(L);
    return 1;
}
int enum_from_value(lua_State* L) {
    auto& e = check_udata<EnumUd>(L, 1, kTagEnum, "Enum");
    auto v = int32_t(luaL_checkinteger(L, 2));
    for (uint16_t i = 0; i < e.info->count; ++i)
        if (v == e.info->items[i].value) { push_item(L, e.info->items[i]); return 1; }
    lua_pushnil(L);
    return 1;
}

// ---- Enums (the Enum global)
int enums_index(lua_State* L) {
    std::string_view k = luaL_checkstring(L, 2);
    if (const api::EnumInfo* e = Reflection::get().find_enum(k)) {
        push_enum(L, *e);
        return 1;
    }
    if (push_method(L, 1, k)) return 1;
    luaL_error(L, "%.*s is not a valid member of \"Enum\"", int(k.size()), k.data());
}
int enums_tostring(lua_State* L) { lua_pushstring(L, "Enums"); return 1; }
int enums_get_enums(lua_State* L) {
    lua_createtable(L, int(Reflection::get().enums().size()), 0);
    int i = 0;
    for (const auto& e : Reflection::get().enums()) {
        push_enum(L, e);
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

}  // namespace

void push_enum_item(lua_State* L, const char* enum_name, int32_t value) {
    if (const api::EnumInfo* e = Reflection::get().find_enum(enum_name ? enum_name : ""))
        for (uint16_t i = 0; i < e->count; ++i)
            if (e->items[i].value == value) {
                push_item(L, e->items[i]);
                return;
            }
    lua_pushinteger(L, value);  // an unknown value from a file: still readable
}

const EnumValue* to_enum_item(lua_State* L, int idx) {
    auto* it = to_udata<EnumItemUd>(L, idx, kTagEnumItem);
    return it ? &it->value : nullptr;
}

bool resolve_enum(lua_State* L, int idx, const api::EnumInfo& e, EnumValue& out) {
    if (auto* it = to_udata<EnumItemUd>(L, idx, kTagEnumItem)) {
        if (it->info != &e) return false;
        out = it->value;
        return true;
    }
    int type = lua_type(L, idx);
    for (uint16_t i = 0; i < e.count; ++i) {
        bool match = type == LUA_TNUMBER ? lua_tonumber(L, idx) == e.items[i].value
                   : type == LUA_TSTRING ? std::strcmp(lua_tostring(L, idx), e.items[i].name) == 0
                                         : false;
        if (match) {
            out = EnumValue{e.name, e.items[i].value};
            return true;
        }
    }
    return false;
}

void register_enums(lua_State* L) {
    static const luaL_Reg item_meta[] = {{"__index", item_index}, {"__tostring", item_tostring}, {nullptr, nullptr}};
    static const luaL_Reg item_methods[] = {{"IsA", item_is_a}, {nullptr, nullptr}};
    define_type(L, kTagEnumItem, "EnumItem", item_meta, item_methods);
    static const luaL_Reg enum_meta[] = {{"__index", enum_index}, {"__tostring", enum_tostring}, {nullptr, nullptr}};
    static const luaL_Reg enum_methods[] = {{"GetEnumItems", enum_get_items}, {"FromName", enum_from_name},
                                            {"FromValue", enum_from_value}, {nullptr, nullptr}};
    define_type(L, kTagEnum, "Enum", enum_meta, enum_methods);
    static const luaL_Reg enums_meta[] = {{"__index", enums_index}, {"__tostring", enums_tostring}, {nullptr, nullptr}};
    static const luaL_Reg enums_methods[] = {{"GetEnums", enums_get_enums}, {nullptr, nullptr}};
    define_type(L, kTagEnums, "Enums", enums_meta, enums_methods);

    // Make every enum and item once, up front, and keep them in the registry
    // so identity (==) holds for the life of the VM.
    lua_newtable(L);  // enum cache
    lua_newtable(L);  // item cache
    for (const auto& e : Reflection::get().enums()) {
        push_udata(L, kTagEnum, EnumUd{&e});
        lua_setfield(L, -3, e.name);
        for (uint16_t i = 0; i < e.count; ++i) {
            lua_pushlightuserdata(L, const_cast<api::EnumItemInfo*>(&e.items[i]));
            push_udata(L, kTagEnumItem, EnumItemUd{EnumValue{e.name, e.items[i].value}, e.items[i].name, &e});
            lua_rawset(L, -3);
        }
    }
    lua_setfield(L, LUA_REGISTRYINDEX, kItemCache);
    lua_setfield(L, LUA_REGISTRYINDEX, kEnumCache);

    push_udata(L, kTagEnums, char{0});
    lua_setglobal(L, "Enum");
}

}  // namespace goblocks::script
