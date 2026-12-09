// DataStoreService and DataStore as scripts see them, backed by the
// local files of engine/datastore (docs/design/0009-local-data-stores.md).
// The rules follow the Creator Hub pages for DataStoreService,
// GlobalDataStore and "Error codes and limits".
//
// Each method does its work at once (the files are local), then yields
// until the next step, because the reference engine's methods yield and
// scripts may rely on other threads running in between. Called where a
// thread cannot yield (inside an UpdateAsync callback), it returns at once.
#include <lua.h>
#include <lualib.h>

#include <string>

#include "bindings.hpp"
#include "engine/codec/json.hpp"
#include "engine/datastore/local_store.hpp"
#include "luau_util.hpp"
#include "pack.hpp"
#include "script_vm.hpp"

namespace goblocks::script {

namespace {

// Registry tables: "name\0scope" -> the DataStore instance (one per name
// and scope, as the reference engine returns), and the DataStore instance
// (light userdata) -> "name\0scope".
constexpr const char* kStoresByName = "GoBlocks.DataStores";
constexpr const char* kStoreAddresses = "GoBlocks.DataStoreAddresses";
// Set once the "writes are discarded" note has been printed.
constexpr const char* kOverlayNoted = "GoBlocks.DataStoreOverlayNoted";

// Data store names, scopes and keys: 1 to 50 bytes. The key messages are
// errors 101 and 102 from the Creator Hub; the name and scope wording is ours.
constexpr size_t kMaxName = 50;
// Error 105: the most JSON text one key may hold.
constexpr size_t kMaxValue = 4194304;

std::string check_name(lua_State* L, int idx, const char* what) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, idx, &len);
    if (len == 0) luaL_error(L, "%s can't be empty.", what);
    if (len > kMaxName) luaL_error(L, "%s exceeds the 50 character limit.", what);
    return std::string(s, len);
}

std::string check_key(lua_State* L, int idx) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, idx, &len);
    if (len == 0) luaL_error(L, "101: Key name can't be empty.");
    if (len > kMaxName) luaL_error(L, "102: Key name exceeds the 50 character limit.");
    return std::string(s, len);
}

datastore::LocalStore& files(lua_State* L) {
    datastore::LocalStore* store = ScriptVM::from(L).data_stores();
    if (!store) luaL_error(L, "DataStoreService only works in server scripts while a place is playing");
    return *store;
}

// The store and scope of the DataStore at index 1, with the key at index 2.
datastore::Address check_address(lua_State* L) {
    Instance& self = check_instance(L, 1);
    lua_getfield(L, LUA_REGISTRYINDEX, kStoreAddresses);
    lua_pushlightuserdata(L, &self);
    lua_rawget(L, -2);
    size_t len = 0;
    const char* s = lua_tolstring(L, -1, &len);
    if (!s) luaL_error(L, "%s is not a data store made by DataStoreService", self.name().c_str());
    std::string both(s, len);
    lua_pop(L, 2);
    size_t split = both.find('\0');
    return {both.substr(0, split), both.substr(split + 1), check_key(L, 2)};
}

// Pushes the value saved at a, or nil.
void push_saved(lua_State* L, const datastore::Address& a) {
    auto text = guarded(L, [&] { return files(L).read(a); });
    if (!text) {
        lua_pushnil(L);
        return;
    }
    codec::Packed value = guarded(L, [&] { return codec::from_json(*text); });
    push_packed(L, value);
}

// Saves the Luau value at idx under a and returns its JSON text.
std::string save(lua_State* L, const datastore::Address& a, int idx) {
    std::string json = guarded(L, [&] { return codec::to_json(pack(L, idx, PackRules::DataStore)); });
    if (json.size() > kMaxValue) luaL_error(L, "105: Serialized value exceeds 4MB limit.");
    guarded(L, [&] { files(L).write(a, json); });

    lua_getfield(L, LUA_REGISTRYINDEX, kOverlayNoted);
    bool noted = lua_toboolean(L, -1);
    lua_pop(L, 1);
    if (!noted) {
        lua_pushboolean(L, true);
        lua_setfield(L, LUA_REGISTRYINDEX, kOverlayNoted);
        ScriptVM::from(L).output(OutputKind::Info,
                                 "DataStore: values saved while playing are kept until Stop, then discarded.");
    }
    return json;
}

// Ends a method with the n values on top of the stack: they become its
// results after the thread has waited for the next step.
int finish(lua_State* L, int n) {
    if (!lua_isyieldable(L)) return n;
    // Yielding n values keeps them above the thread's base, where the
    // scheduler's resume (with n arguments) takes them as the results.
    ScriptVM::from(L).scheduler().delay(L, n, 0);
    return lua_yield(L, n);
}

// ---- DataStoreService

int m_get_data_store(lua_State* L) {
    check_instance(L, 1);
    std::string name = check_name(L, 2, "DataStore name");
    std::string scope = lua_isnoneornil(L, 3) ? "global" : check_name(L, 3, "DataStore scope");
    // Argument 4 (DataStoreOptions) is not supported yet: AllScopes needs
    // key listing, which comes with ListKeysAsync.
    std::string both = name + '\0' + scope;

    lua_getfield(L, LUA_REGISTRYINDEX, kStoresByName);
    lua_pushlstring(L, both.data(), both.size());
    lua_rawget(L, -2);
    if (!lua_isnil(L, -1)) return 1;
    lua_pop(L, 1);

    auto store = guarded(L, [&] {
        auto s = Instance::create("DataStore", Access::Engine);
        s->set("Name", name, Access::Engine);
        return s;
    });
    push_instance(L, store.get());
    lua_pushlstring(L, both.data(), both.size());
    lua_pushvalue(L, -2);
    lua_rawset(L, -4);  // the cache keeps the instance alive for the VM's life

    lua_getfield(L, LUA_REGISTRYINDEX, kStoreAddresses);
    lua_pushlightuserdata(L, store.get());
    lua_pushlstring(L, both.data(), both.size());
    lua_rawset(L, -3);
    lua_pop(L, 1);
    return 1;
}

// ---- GlobalDataStore. The second result of GetAsync, UpdateAsync and
// RemoveAsync (a DataStoreKeyInfo) is nil until versions are kept.

int m_get_async(lua_State* L) {
    datastore::Address a = check_address(L);
    push_saved(L, a);
    lua_pushnil(L);
    return finish(L, 2);
}

int m_set_async(lua_State* L) {
    datastore::Address a = check_address(L);
    luaL_checkany(L, 3);
    // Arguments 4 and 5 (user ids and options) are accepted and not kept.
    save(L, a, 3);
    lua_pushnil(L);  // the version id, once versions are kept
    return finish(L, 1);
}

int m_update_async(lua_State* L) {
    datastore::Address a = check_address(L);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    lua_pushvalue(L, 3);
    push_saved(L, a);
    lua_pushnil(L);  // DataStoreKeyInfo
    // A C call boundary: a callback that yields gets Luau's "attempt to
    // yield across metamethod/C-call boundary", matching the docs' rule
    // that it cannot yield. Its errors go to the caller.
    lua_call(L, 2, 1);
    if (lua_isnil(L, -1)) return finish(L, 1);  // nil cancels the write
    std::string json = save(L, a, lua_gettop(L));
    lua_pop(L, 1);
    // Return what was stored, not the table the callback built.
    push_packed(L, guarded(L, [&] { return codec::from_json(json); }));
    lua_pushnil(L);
    return finish(L, 2);
}

int m_increment_async(lua_State* L) {
    datastore::Address a = check_address(L);
    // The docs say delta is an integer; a fraction is cut toward zero.
    double delta = double(luaL_optinteger(L, 3, 1));
    push_saved(L, a);
    if (!lua_isnil(L, -1) && lua_type(L, -1) != LUA_TNUMBER)
        luaL_error(L, "IncrementAsync: the value of key '%s' is not a number", a.key.c_str());
    double value = lua_tonumber(L, -1) + delta;  // nil counts as 0
    lua_pop(L, 1);
    lua_pushnumber(L, value);
    save(L, a, lua_gettop(L));
    return finish(L, 1);
}

int m_remove_async(lua_State* L) {
    datastore::Address a = check_address(L);
    push_saved(L, a);
    guarded(L, [&] { files(L).remove(a); });
    lua_pushnil(L);
    return finish(L, 2);
}

const luaL_Reg kServiceMethods[] = {{"GetDataStore", m_get_data_store}, {nullptr, nullptr}};

const luaL_Reg kStoreMethods[] = {{"GetAsync", m_get_async},
                                  {"SetAsync", m_set_async},
                                  {"UpdateAsync", m_update_async},
                                  {"IncrementAsync", m_increment_async},
                                  {"RemoveAsync", m_remove_async},
                                  {nullptr, nullptr}};

}  // namespace

void register_datastore_api(lua_State* L) {
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kStoresByName);
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kStoreAddresses);
    add_class_methods(L, "DataStoreService", kServiceMethods);
    add_class_methods(L, "GlobalDataStore", kStoreMethods);
}

}  // namespace goblocks::script
