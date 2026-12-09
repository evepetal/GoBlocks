// CollectionService: tag methods that take an instance, GetTagged and
// GetAllTags, and the per-tag added and removed signals. The tags
// themselves live on instances (engine/core/tags.cpp); this file only
// watches the VM's place for them.
#include <lua.h>
#include <lualib.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "bindings.hpp"
#include "luau_util.hpp"
#include "script_vm.hpp"
#include "signals.hpp"

namespace goblocks::script {

struct CollectionState {
    // Created when a script first asks for a tag's signal. std::map nodes
    // never move, so a signal handed to Luau stays put.
    std::map<std::string, Signal<Instance*>, std::less<>> added, removed;
    std::vector<Connection> watching;  // on the place's root, made once
    // The place outlives the VM; its handlers must not.
    ~CollectionState() {
        for (auto& c : watching) c.disconnect();
    }
};

namespace {

// Walks the place in tree order.
template <class F>
void each_in_place(Instance& root, F&& f) {
    std::vector<Instance*> todo{&root};
    for (size_t i = 0; i < todo.size(); ++i) {
        f(*todo[i]);
        for (const auto& c : todo[i]->children()) todo.push_back(c.get());
    }
}

Signal<Instance*>* find(std::map<std::string, Signal<Instance*>, std::less<>>& m, std::string_view tag) {
    auto it = m.find(tag);
    return it == m.end() ? nullptr : &it->second;
}

std::shared_ptr<CollectionState> state(ScriptVM& vm) {
    std::shared_ptr<CollectionState>& s = vm.collection_state();
    if (s) return s;
    s = std::make_shared<CollectionState>();
    std::weak_ptr<CollectionState> weak = s;
    Instance& root = *vm.game();
    // An instance entering or leaving the place counts for each of its
    // tags; so does a tag added or removed inside the place.
    auto each_tag = [weak](Instance* inst, bool added) {
        auto st = weak.lock();
        if (!st) return;
        for (const auto& t : inst->tags())
            if (auto* sig = find(added ? st->added : st->removed, t)) sig->fire(inst);
    };
    s->watching.push_back(root.descendant_added().connect([each_tag](Instance* i) { each_tag(i, true); }));
    s->watching.push_back(root.descendant_removing().connect([each_tag](Instance* i) { each_tag(i, false); }));
    s->watching.push_back(
        root.tag_changed_below().connect([weak](Instance* inst, const std::string& tag, bool added) {
            auto st = weak.lock();
            if (!st) return;
            if (auto* sig = find(added ? st->added : st->removed, tag)) sig->fire(inst);
        }));
    return s;
}

int m_add_tag(lua_State* L) {
    Instance& inst = check_instance(L, 2);
    const char* tag = luaL_checkstring(L, 3);
    guarded(L, [&] { inst.add_tag(tag); });
    return 0;
}

int m_remove_tag(lua_State* L) {
    Instance& inst = check_instance(L, 2);
    const char* tag = luaL_checkstring(L, 3);
    guarded(L, [&] { inst.remove_tag(tag); });
    return 0;
}

int m_has_tag(lua_State* L) {
    Instance& inst = check_instance(L, 2);
    lua_pushboolean(L, inst.has_tag(luaL_checkstring(L, 3)));
    return 1;
}

int push_strings(lua_State* L, const std::vector<std::string>& list) {
    lua_createtable(L, int(list.size()), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        lua_pushlstring(L, list[i].data(), list[i].size());
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

int m_get_tags(lua_State* L) { return push_strings(L, check_instance(L, 2).tags()); }

int m_get_tagged(lua_State* L) {
    std::string tag = luaL_checkstring(L, 2);
    // shortcut: walks the whole place on every call; keep a tag index if
    // profiles show GetTagged in hot loops.
    std::vector<Instance*> found;
    each_in_place(*ScriptVM::from(L).game(), [&](Instance& i) {
        if (i.has_tag(tag)) found.push_back(&i);
    });
    lua_createtable(L, int(found.size()), 0);
    for (size_t i = 0; i < found.size(); ++i) {
        push_instance(L, found[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

int m_get_all_tags(lua_State* L) {
    std::set<std::string> all;  // sorted, so the order is the same each call
    each_in_place(*ScriptVM::from(L).game(), [&](Instance& i) {
        for (auto& t : i.tags()) all.insert(std::move(t));
    });
    return push_strings(L, std::vector<std::string>(all.begin(), all.end()));
}

int push_tag_signal(lua_State* L, bool added) {
    std::string tag = luaL_checkstring(L, 2);
    std::shared_ptr<CollectionState> s = state(ScriptVM::from(L));
    auto& map = added ? s->added : s->removed;
    Signal<Instance*>& sig = map.try_emplace(tag).first->second;
    push_signal(L, added ? "InstanceAdded" : "InstanceRemoved", sig, s);
    return 1;
}
int m_get_instance_added_signal(lua_State* L) { return push_tag_signal(L, true); }
int m_get_instance_removed_signal(lua_State* L) { return push_tag_signal(L, false); }

const luaL_Reg kMethods[] = {{"AddTag", m_add_tag},
                             {"RemoveTag", m_remove_tag},
                             {"HasTag", m_has_tag},
                             {"GetTags", m_get_tags},
                             {"GetTagged", m_get_tagged},
                             {"GetAllTags", m_get_all_tags},
                             {"GetInstanceAddedSignal", m_get_instance_added_signal},
                             {"GetInstanceRemovedSignal", m_get_instance_removed_signal},
                             {nullptr, nullptr}};

}  // namespace

void register_collection_service(lua_State* L) { add_class_methods(L, "CollectionService", kMethods); }

}  // namespace goblocks::script
