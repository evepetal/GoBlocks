// Collision group methods. They live on Workspace and, for older scripts,
// on PhysicsService; both edit the table kept in Workspace's hidden
// CollisionGroups string (engine/core/collision_groups.hpp), and physics
// picks the change up from there.
#include <lua.h>
#include <lualib.h>

#include <string>

#include "bindings.hpp"
#include "engine/core/collision_groups.hpp"
#include "luau_util.hpp"

namespace goblocks::script {

namespace {

// Workspace itself, or the Workspace beside PhysicsService in the place.
Instance& workspace_of(lua_State* L) {
    Instance& self = check_instance(L, 1);
    if (self.is_a("Workspace")) return self;
    if (Instance* game = self.parent())
        for (const auto& c : game->children())
            if (c->is_a("Workspace")) return *c;
    luaL_error(L, "PhysicsService is not in a place with a Workspace");
}

CollisionGroups read_groups(Instance& ws) {
    Value v = ws.get("CollisionGroups", Access::Engine);
    auto* text = std::get_if<std::string>(&v);
    return CollisionGroups::parse(text ? *text : "");
}

// Applies one edit and stores the result; the edit's errors become Luau
// errors and leave the table as it was.
template <class F>
void edit(lua_State* L, F&& change) {
    Instance& ws = workspace_of(L);
    guarded(L, [&] {
        CollisionGroups groups = read_groups(ws);
        change(groups);
        ws.set("CollisionGroups", groups.format(), Access::Engine);
    });
}

int m_register(lua_State* L) {
    std::string name = luaL_checkstring(L, 2);
    edit(L, [&](CollisionGroups& g) { g.add(name); });
    return 0;
}

int m_unregister(lua_State* L) {
    std::string name = luaL_checkstring(L, 2);
    edit(L, [&](CollisionGroups& g) { g.remove(name); });
    return 0;
}

int m_rename(lua_State* L) {
    std::string from = luaL_checkstring(L, 2), to = luaL_checkstring(L, 3);
    edit(L, [&](CollisionGroups& g) { g.rename(from, to); });
    return 0;
}

int m_set_collidable(lua_State* L) {
    std::string a = luaL_checkstring(L, 2), b = luaL_checkstring(L, 3);
    luaL_checktype(L, 4, LUA_TBOOLEAN);
    bool collide = lua_toboolean(L, 4);
    edit(L, [&](CollisionGroups& g) { g.set_collidable(a, b, collide); });
    return 0;
}

int m_are_collidable(lua_State* L) {
    std::string a = luaL_checkstring(L, 2), b = luaL_checkstring(L, 3);
    CollisionGroups groups = read_groups(workspace_of(L));
    lua_pushboolean(L, guarded(L, [&] { return groups.are_collidable(a, b); }));
    return 1;
}

int m_is_registered(lua_State* L) {
    std::string name = luaL_checkstring(L, 2);
    lua_pushboolean(L, read_groups(workspace_of(L)).find(name) != nullptr);
    return 1;
}

// An array of {id = , mask = , name = } tables, by id.
int m_get_registered(lua_State* L) {
    CollisionGroups groups = read_groups(workspace_of(L));
    lua_createtable(L, static_cast<int>(groups.groups().size()), 0);
    int i = 1;
    for (const CollisionGroup& g : groups.groups()) {
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, g.id);
        lua_setfield(L, -2, "id");
        lua_pushnumber(L, g.mask);
        lua_setfield(L, -2, "mask");
        lua_pushlstring(L, g.name.data(), g.name.size());
        lua_setfield(L, -2, "name");
        lua_rawseti(L, -2, i++);
    }
    return 1;
}

int m_get_max(lua_State* L) {
    lua_pushinteger(L, CollisionGroups::kMax);
    return 1;
}

const luaL_Reg kMethods[] = {{"RegisterCollisionGroup", m_register},
                             {"UnregisterCollisionGroup", m_unregister},
                             {"RenameCollisionGroup", m_rename},
                             {"CollisionGroupSetCollidable", m_set_collidable},
                             {"CollisionGroupsAreCollidable", m_are_collidable},
                             {"IsCollisionGroupRegistered", m_is_registered},
                             {"GetRegisteredCollisionGroups", m_get_registered},
                             {"GetMaxCollisionGroups", m_get_max},
                             {nullptr, nullptr}};

}  // namespace

void register_collision_groups(lua_State* L) {
    add_class_methods(L, "Workspace", kMethods);
    add_class_methods(L, "PhysicsService", kMethods);
}

}  // namespace goblocks::script
