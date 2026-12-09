// Instances in Luau. Every class and property comes from the class database
// through Reflection, so a class added to api/classes.gbapi is scriptable
// with no change here. Member lookup on an instance goes:
//   1. a property of its class (or an inherited one)
//   2. a method of its class or an ancestor class (the tables below)
//   3. a child with that name
// which is the order scripts written for the reference engine rely on.
#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "bindings.hpp"
#include "luau_util.hpp"
#include "script_vm.hpp"

namespace goblocks::script {
namespace {

struct InstanceUd { std::shared_ptr<Instance> ptr; };

// Registry key of the weak table mapping Instance* to its userdata, so one
// instance is always the same Luau value (== and table keys work).
const char* const kInstanceCache = "goblocks.instances";
// Registry key of the table of method tables, keyed by class name.
const char* const kMethods = "goblocks.methods";
// Callback members scripts have set: "<instance id>/<name>" -> function.
const char* const kCallbacks = "goblocks.callbacks";

// The on_set hook of callback member `key` on inst's class or an ancestor,
// or nullptr when it is not a callback member.
const CallbackSet* find_callback(lua_State* L, const Instance& inst, std::string_view key) {
    auto& all = ScriptVM::from(L).class_callbacks();
    for (const api::ClassInfo* c = &inst.class_info(); c; c = Reflection::get().parent_of(*c)) {
        auto cls = all.find(std::string_view(c->name));
        if (cls == all.end()) continue;
        auto it = cls->second.find(key);
        if (it != cls->second.end()) return &it->second;
    }
    return nullptr;
}

std::string callback_key(const Instance& inst, std::string_view name) {
    return inst.id().to_string() + "/" + std::string(name);
}

std::string describe(const Instance& i) {
    return std::string(i.class_name()) + " \"" + full_name(i) + "\"";
}

std::shared_ptr<Instance> check_shared(lua_State* L, int idx) {
    return check_udata<InstanceUd>(L, idx, kTagInstance, "Instance").ptr;
}

const char* check_class_name(lua_State* L, int idx) { return luaL_checkstring(L, idx); }

// ---- tree searches

Instance* find_child(const Instance& parent, std::string_view name, bool recursive) {
    for (const auto& c : parent.children())
        if (c->name() == name) return c.get();
    if (recursive)
        for (const auto& c : parent.children())
            if (Instance* f = find_child(*c, name, true)) return f;
    return nullptr;
}

template <class Pred>
Instance* find_child_if(const Instance& parent, bool recursive, Pred pred) {
    for (const auto& c : parent.children())
        if (pred(*c)) return c.get();
    if (recursive)
        for (const auto& c : parent.children())
            if (Instance* f = find_child_if(*c, true, pred)) return f;
    return nullptr;
}

template <class Pred>
Instance* find_ancestor_if(const Instance& inst, Pred pred) {
    for (Instance* a = inst.parent(); a; a = a->parent())
        if (pred(*a)) return a;
    return nullptr;
}

void collect_descendants(const Instance& inst, std::vector<Instance*>& out) {
    for (const auto& c : inst.children()) {
        out.push_back(c.get());
        collect_descendants(*c, out);
    }
}

void push_list(lua_State* L, const std::vector<Instance*>& list) {
    lua_createtable(L, int(list.size()), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        push_instance(L, list[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
}

// Removes an instance and everything under it from the tree. Children go
// first so each one leaves the tree while its parent is still known.
// TODO: lock Parent and disconnect the instance's connections, as Destroy
// does in the reference engine; both need support in engine/core.
void destroy(Instance& inst) {
    auto children = inst.children();  // copy: the list changes as we go
    for (auto& c : children) destroy(*c);
    inst.set_parent(nullptr);
}

std::shared_ptr<Instance> clone_tree(const Instance& src, std::map<const Instance*, Instance*>& remap,
                                     std::vector<std::pair<Instance*, const api::PropInfo*>>& refs) {
    if (!std::get<bool>(src.get("Archivable", Access::Engine))) return nullptr;
    auto copy = Instance::create(src.class_name(), Access::Engine);
    remap[&src] = copy.get();
    for (const api::PropInfo* p : Reflection::get().properties(src.class_info())) {
        if (p->flags & api::NoSave) continue;  // derived or runtime-only: recomputed
        std::string_view name = p->name;
        if (name == "Parent" || name == "ClassName") continue;
        Value v = src.get(name, Access::Engine);
        if (std::holds_alternative<Nil>(v)) continue;
        if (p->type == api::ValueType::Ref) refs.emplace_back(copy.get(), p);
        copy->set(name, std::move(v), Access::Engine);
    }
    for (const auto& c : src.children())
        if (auto cc = clone_tree(*c, remap, refs)) cc->set_parent(copy.get());
    return copy;
}

// ---- Instance methods

int m_get_children(lua_State* L) {
    std::vector<Instance*> list;
    for (const auto& c : check_instance(L, 1).children()) list.push_back(c.get());
    push_list(L, list);
    return 1;
}
int m_get_descendants(lua_State* L) {
    std::vector<Instance*> list;
    collect_descendants(check_instance(L, 1), list);
    push_list(L, list);
    return 1;
}
int m_find_first_child(lua_State* L) {
    push_instance(L, find_child(check_instance(L, 1), luaL_checkstring(L, 2), lua_toboolean(L, 3)));
    return 1;
}
int m_find_first_child_of_class(lua_State* L) {
    std::string_view cls = check_class_name(L, 2);
    push_instance(L, find_child_if(check_instance(L, 1), false, [&](const Instance& i) { return i.class_name() == cls; }));
    return 1;
}
int m_find_first_child_which_is_a(lua_State* L) {
    std::string_view cls = check_class_name(L, 2);
    push_instance(L, find_child_if(check_instance(L, 1), lua_toboolean(L, 3), [&](const Instance& i) { return i.is_a(cls); }));
    return 1;
}
int m_find_first_descendant(lua_State* L) {
    push_instance(L, find_child(check_instance(L, 1), luaL_checkstring(L, 2), true));
    return 1;
}
int m_find_first_ancestor(lua_State* L) {
    std::string_view n = luaL_checkstring(L, 2);
    push_instance(L, find_ancestor_if(check_instance(L, 1), [&](const Instance& i) { return i.name() == n; }));
    return 1;
}
int m_find_first_ancestor_of_class(lua_State* L) {
    std::string_view cls = check_class_name(L, 2);
    push_instance(L, find_ancestor_if(check_instance(L, 1), [&](const Instance& i) { return i.class_name() == cls; }));
    return 1;
}
int m_find_first_ancestor_which_is_a(lua_State* L) {
    std::string_view cls = check_class_name(L, 2);
    push_instance(L, find_ancestor_if(check_instance(L, 1), [&](const Instance& i) { return i.is_a(cls); }));
    return 1;
}
int m_is_a(lua_State* L) {
    lua_pushboolean(L, check_instance(L, 1).is_a(check_class_name(L, 2)));
    return 1;
}
int m_is_descendant_of(lua_State* L) {
    Instance& self = check_instance(L, 1);
    Instance* other = lua_isnil(L, 2) ? nullptr : &check_instance(L, 2);
    bool yes = false;
    for (Instance* a = self.parent(); a && !yes; a = a->parent()) yes = a == other;
    lua_pushboolean(L, yes);
    return 1;
}
int m_is_ancestor_of(lua_State* L) {
    Instance& self = check_instance(L, 1);
    Instance& other = check_instance(L, 2);
    bool yes = false;
    for (Instance* a = other.parent(); a && !yes; a = a->parent()) yes = a == &self;
    lua_pushboolean(L, yes);
    return 1;
}
int m_get_full_name(lua_State* L) {
    std::string s = full_name(check_instance(L, 1));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int m_destroy(lua_State* L) {
    auto self = check_shared(L, 1);
    guarded(L, [&] { destroy(*self); });
    return 0;
}
int m_clear_all_children(lua_State* L) {
    auto self = check_shared(L, 1);
    guarded(L, [&] {
        auto children = self->children();
        for (auto& c : children) destroy(*c);
    });
    return 0;
}
int m_clone(lua_State* L) {
    auto self = check_shared(L, 1);
    std::shared_ptr<Instance> copy = guarded(L, [&] {
        std::map<const Instance*, Instance*> remap;
        std::vector<std::pair<Instance*, const api::PropInfo*>> refs;
        auto c = clone_tree(*self, remap, refs);
        // References inside the cloned tree point at the copies; ones that
        // point outside it keep pointing at the original target.
        for (auto& [inst, prop] : refs) {
            auto target = std::get<InstanceRef>(inst->get(prop->name, Access::Engine)).get();
            auto it = remap.find(target);
            if (it != remap.end()) inst->set(prop->name, InstanceRef(it->second), Access::Engine);
        }
        return c;
    });
    push_instance(L, copy.get());
    return 1;
}

// ---- tags (also reached through CollectionService)

int m_add_tag(lua_State* L) {
    auto self = check_shared(L, 1);
    const char* tag = luaL_checkstring(L, 2);
    guarded(L, [&] { self->add_tag(tag); });
    return 0;
}
int m_remove_tag(lua_State* L) {
    auto self = check_shared(L, 1);
    const char* tag = luaL_checkstring(L, 2);
    guarded(L, [&] { self->remove_tag(tag); });
    return 0;
}
int m_has_tag(lua_State* L) {
    auto self = check_shared(L, 1);
    lua_pushboolean(L, self->has_tag(luaL_checkstring(L, 2)));
    return 1;
}
int m_get_tags(lua_State* L) {
    auto self = check_shared(L, 1);
    std::vector<std::string> tags = self->tags();
    lua_createtable(L, int(tags.size()), 0);
    for (size_t i = 0; i < tags.size(); ++i) {
        lua_pushlstring(L, tags[i].data(), tags[i].size());
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

// ---- attributes and change signals

int m_get_attribute(lua_State* L) {
    auto self = check_shared(L, 1);
    const char* name = luaL_checkstring(L, 2);
    Value v = guarded(L, [&] { return self->get_attribute(name); });
    push_value(L, v);
    return 1;
}
int m_set_attribute(lua_State* L) {
    auto self = check_shared(L, 1);
    const char* name = luaL_checkstring(L, 2);
    Value v = to_value(L, 3);
    if (std::holds_alternative<Nil>(v) && !lua_isnoneornil(L, 3))
        luaL_error(L, "%s is not a supported attribute type", luaL_typename(L, 3));
    guarded(L, [&] { self->set_attribute(name, std::move(v)); });
    return 0;
}
int m_get_attributes(lua_State* L) {
    auto self = check_shared(L, 1);
    lua_createtable(L, 0, int(self->attributes().size()));
    for (const auto& [name, value] : self->attributes()) {
        push_value(L, value);
        lua_setfield(L, -2, name.c_str());
    }
    return 1;
}
int m_get_property_changed_signal(lua_State* L) {
    push_property_signal(L, check_shared(L, 1), luaL_checkstring(L, 2));
    return 1;
}
int m_get_attribute_changed_signal(lua_State* L) {
    push_attribute_signal(L, check_shared(L, 1), luaL_checkstring(L, 2));
    return 1;
}

// ---- DataModel methods

int m_get_service(lua_State* L) {
    Instance& game = check_instance(L, 1);
    const char* name = check_class_name(L, 2);
    Instance* found = find_child_if(game, false, [&](const Instance& i) { return i.class_name() == name; });
    if (!found) {
        // Services are made on first request, as the reference engine does.
        const api::ClassInfo* c = Reflection::get().find_class(name);
        if (!c || !(c->flags & api::Service)) luaL_error(L, "'%s' is not a valid Service name", name);
        auto service = guarded(L, [&] {
            auto s = Instance::create(name, Access::Engine);
            s->set_parent(&game);  // may fire signals, which may throw
            return s;
        });
        found = service.get();
    }
    push_instance(L, found);
    return 1;
}
int m_find_service(lua_State* L) {
    const char* name = check_class_name(L, 2);
    push_instance(L, find_child_if(check_instance(L, 1), false, [&](const Instance& i) { return i.class_name() == name; }));
    return 1;
}

// ---- ParticleEmitter methods

int m_emit(lua_State* L) {
    Instance& emitter = check_instance(L, 1);
    // Clamped as a double first: a huge or NaN count must not overflow int.
    const double n = luaL_optnumber(L, 2, 16);
    const int count = n > 0 ? int(std::min(n, 1e6)) : 0;
    if (const auto& emit = ScriptVM::from(L).particle_hooks().emit) emit(emitter, count);
    return 0;
}
int m_clear(lua_State* L) {
    Instance& emitter = check_instance(L, 1);
    if (const auto& clear = ScriptVM::from(L).particle_hooks().clear) clear(emitter);
    return 0;
}

const luaL_Reg kParticleEmitterMethods[] = {{"Emit", m_emit}, {"Clear", m_clear}, {nullptr, nullptr}};

const luaL_Reg kInstanceMethods[] = {
    {"GetChildren", m_get_children}, {"getChildren", m_get_children}, {"children", m_get_children},
    {"GetDescendants", m_get_descendants},
    {"FindFirstChild", m_find_first_child}, {"findFirstChild", m_find_first_child},
    {"FindFirstChildOfClass", m_find_first_child_of_class},
    {"FindFirstChildWhichIsA", m_find_first_child_which_is_a},
    {"FindFirstDescendant", m_find_first_descendant},
    {"FindFirstAncestor", m_find_first_ancestor},
    {"FindFirstAncestorOfClass", m_find_first_ancestor_of_class},
    {"FindFirstAncestorWhichIsA", m_find_first_ancestor_which_is_a},
    {"IsA", m_is_a}, {"isA", m_is_a},
    {"IsDescendantOf", m_is_descendant_of}, {"IsAncestorOf", m_is_ancestor_of},
    {"GetFullName", m_get_full_name},
    {"Destroy", m_destroy}, {"destroy", m_destroy}, {"Remove", m_destroy}, {"remove", m_destroy},
    {"ClearAllChildren", m_clear_all_children},
    {"Clone", m_clone}, {"clone", m_clone},
    {"GetAttribute", m_get_attribute}, {"SetAttribute", m_set_attribute},
    {"GetAttributes", m_get_attributes},
    {"AddTag", m_add_tag}, {"RemoveTag", m_remove_tag}, {"HasTag", m_has_tag}, {"GetTags", m_get_tags},
    {"GetPropertyChangedSignal", m_get_property_changed_signal},
    {"GetAttributeChangedSignal", m_get_attribute_changed_signal},
    {nullptr, nullptr}};

const luaL_Reg kDataModelMethods[] = {
    {"GetService", m_get_service}, {"getService", m_get_service}, {"service", m_get_service},
    {"FindService", m_find_service}, {nullptr, nullptr}};

// Methods written in Luau because they wait: they yield through task.wait,
// which only works from Luau code. They move to C++ once child-added
// signals exist (they can then wait for the event instead of polling).
const char* const kLuauMethods = R"(
local methods = {}
function methods.WaitForChild(self, name, timeout)
    local child = self:FindFirstChild(name)
    local waited, warned = 0, false
    while not child do
        if timeout and waited >= timeout then
            return nil
        end
        if not timeout and not warned and waited >= 5 then
            warned = true
            warn("Infinite yield possible on '" .. self:GetFullName() .. ":WaitForChild(\"" .. name .. "\")'")
        end
        waited += task.wait()
        child = self:FindFirstChild(name)
    end
    return child
end
return methods
)";

bool push_class_method(lua_State* L, const Instance& inst, std::string_view key) {
    lua_getfield(L, LUA_REGISTRYINDEX, kMethods);
    for (const api::ClassInfo* c = &inst.class_info(); c; c = Reflection::get().parent_of(*c)) {
        lua_rawgetfield(L, -1, c->name);
        if (lua_istable(L, -1)) {
            lua_pushlstring(L, key.data(), key.size());
            lua_rawget(L, -2);
            if (!lua_isnil(L, -1)) {
                lua_replace(L, -3);
                lua_pop(L, 1);
                return true;
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return false;
}

// ---- metamethods

int index(lua_State* L) {
    auto self = check_shared(L, 1);
    size_t len = 0;
    const char* k = luaL_checklstring(L, 2, &len);
    std::string_view key(k, len);
    if (Reflection::get().find_property(self->class_info(), key)) {
        Value v = guarded(L, [&] { return self->get(key, Access::Script); });
        push_value(L, v);
        return 1;
    }
    if (push_class_method(L, *self, key)) return 1;
    if (push_instance_event(L, self, key)) return 1;
    if (find_callback(L, *self, key)) {
        std::string d = describe(*self);
        luaL_error(L, "%s is a callback member of %s; you can only set the callback value, get is not available", k,
                   d.c_str());
    }
    if (Instance* child = self->find_first_child(key)) {
        push_instance(L, child);
        return 1;
    }
    std::string d = describe(*self);
    luaL_error(L, "%s is not a valid member of %s", k, d.c_str());
}

int newindex(lua_State* L) {
    auto self = check_shared(L, 1);
    size_t len = 0;
    const char* k = luaL_checklstring(L, 2, &len);
    std::string_view key(k, len);
    const api::PropInfo* p = Reflection::get().find_property(self->class_info(), key);
    if (!p) {
        if (const CallbackSet* on_set = find_callback(L, *self, key)) {
            if (!lua_isnil(L, 3)) luaL_checktype(L, 3, LUA_TFUNCTION);
            std::string ck = callback_key(*self, key);
            lua_getfield(L, LUA_REGISTRYINDEX, kCallbacks);
            lua_pushvalue(L, 3);
            lua_setfield(L, -2, ck.c_str());
            lua_pop(L, 1);
            (*on_set)(L, self);
            return 0;
        }
        std::string d = describe(*self);
        luaL_error(L, "%s is not a valid member of %s", k, d.c_str());
    }
    Value v = to_property_value(L, 3, *p);
    guarded(L, [&] { self->set(key, std::move(v), Access::Script); });
    return 0;
}

int tostring(lua_State* L) {
    std::string n = check_instance(L, 1).name();
    lua_pushlstring(L, n.data(), n.size());
    return 1;
}

int instance_new(lua_State* L) {
    const char* cls = luaL_checkstring(L, 1);
    Instance* parent = lua_isnoneornil(L, 2) ? nullptr : &check_instance(L, 2);
    auto inst = guarded(L, [&] {
        auto i = Instance::create(cls, Access::Script);
        if (parent) i->set_parent(parent);
        return i;
    });
    push_instance(L, inst.get());
    return 1;
}

void add_methods(lua_State* L, const char* class_name, const luaL_Reg* methods) {
    lua_getfield(L, -1, class_name);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, -3, class_name);
    }
    for (const luaL_Reg* r = methods; r->name; ++r) {
        lua_pushcfunction(L, r->func, r->name);
        lua_setfield(L, -2, r->name);
    }
    lua_pop(L, 1);
}

}  // namespace

void push_instance(lua_State* L, Instance* inst) {
    if (!inst) {
        lua_pushnil(L);
        return;
    }
    lua_getfield(L, LUA_REGISTRYINDEX, kInstanceCache);
    lua_pushlightuserdata(L, inst);
    lua_rawget(L, -2);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        // The userdata keeps the instance alive; the cache entry goes away
        // by itself once no script holds the userdata (weak values).
        push_udata(L, kTagInstance, InstanceUd{inst->shared_from_this()});
        lua_pushlightuserdata(L, inst);
        lua_pushvalue(L, -2);
        lua_rawset(L, -4);
    }
    lua_remove(L, -2);
}

Instance* to_instance(lua_State* L, int idx) {
    auto* ud = to_udata<InstanceUd>(L, idx, kTagInstance);
    return ud ? ud->ptr.get() : nullptr;
}

Instance& check_instance(lua_State* L, int idx) { return *check_shared(L, idx); }

void add_class_callback(lua_State* L, std::string class_name, std::string name, CallbackSet on_set) {
    ScriptVM::from(L).class_callbacks()[std::move(class_name)][std::move(name)] = std::move(on_set);
}

bool push_callback(lua_State* L, const Instance& inst, std::string_view name) {
    std::string ck = callback_key(inst, name);
    lua_getfield(L, LUA_REGISTRYINDEX, kCallbacks);
    lua_getfield(L, -1, ck.c_str());
    lua_remove(L, -2);
    return lua_isfunction(L, -1);
}

void add_class_method_k(lua_State* L, const char* class_name, const char* name, int (*fn)(lua_State*),
                        int (*cont)(lua_State*, int)) {
    lua_getfield(L, LUA_REGISTRYINDEX, kMethods);
    lua_getfield(L, -1, class_name);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, -3, class_name);
    }
    lua_pushcclosurek(L, fn, name, 0, cont);
    lua_setfield(L, -2, name);
    lua_pop(L, 2);
}

void add_class_methods(lua_State* L, const char* class_name, const luaL_Reg* methods) {
    lua_getfield(L, LUA_REGISTRYINDEX, kMethods);
    add_methods(L, class_name, methods);
    lua_pop(L, 1);
}

void register_instance_api(lua_State* L) {
    static const luaL_Reg meta[] = {{"__index", index}, {"__newindex", newindex}, {"__tostring", tostring}, {nullptr, nullptr}};
    define_type(L, kTagInstance, "Instance", meta);
    register_dtor<InstanceUd>(L, kTagInstance);

    lua_newtable(L);
    lua_newtable(L);
    lua_pushstring(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_setfield(L, LUA_REGISTRYINDEX, kInstanceCache);

    lua_newtable(L);  // class name -> method table
    add_methods(L, "Instance", kInstanceMethods);
    add_methods(L, "DataModel", kDataModelMethods);
    add_methods(L, "ParticleEmitter", kParticleEmitterMethods);
    lua_setfield(L, LUA_REGISTRYINDEX, kMethods);
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kCallbacks);

    static const luaL_Reg ctors[] = {{"new", instance_new}, {nullptr, nullptr}};
    push_library(L, ctors);
    set_global_table(L, "Instance");
}

// Called from register_globals once task and warn exist, because the Luau
// methods use them.
void register_luau_methods(lua_State* L) {
    ScriptVM& vm = ScriptVM::from(L);
    lua_State* co = vm.load(L, kLuauMethods, "GoBlocks.InstanceMethods", nullptr);
    if (!co || lua_resume(co, L, 0) != LUA_OK || !lua_istable(co, -1)) {
        // Only a bug in kLuauMethods can get here; fail loudly in tests.
        vm.output(OutputKind::Error, "GoBlocks: built-in Instance methods failed to load");
        lua_settop(L, 0);
        return;
    }
    lua_getfield(L, LUA_REGISTRYINDEX, kMethods);
    lua_getfield(L, -1, "Instance");
    lua_pushnil(co);
    while (lua_next(co, -2)) {
        lua_pushvalue(co, -2);
        lua_xmove(co, L, 2);  // key, value
        lua_insert(L, -2);
        lua_rawset(L, -3);
    }
    lua_pop(L, 3);  // Instance methods, method tables, thread
}

}  // namespace goblocks::script
