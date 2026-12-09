// ToolHost: the Luau side of tools. Humanoid:EquipTool, Humanoid:UnequipTools,
// Tool:Activate and the four Tool events.
#include <lua.h>
#include <lualib.h>

#include <new>

#include "backpack.hpp"
#include "engine/script/bindings.hpp"
#include "engine/script/luau_util.hpp"
#include "engine/script/script_vm.hpp"
#include "engine/script/signals.hpp"

namespace goblocks::backpack {

namespace {

constexpr const char* kHostKey = "GoBlocks.ToolHost";

// The registry keeps the host alive as long as the VM lives, so a binding
// can never reach a freed host.
struct HostBox {
    std::shared_ptr<ToolHost> host;
};

ToolHost& host_of(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kHostKey);
    auto* box = static_cast<HostBox*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    if (!box || !box->host) luaL_error(L, "tools are not available in this VM");
    return *box->host;
}

// A character is a Model with a Humanoid; a tool is held when its parent is one.
bool in_character(const Instance& tool) {
    const Instance* parent = tool.parent();
    return parent && parent->is_a("Model") && parent->find_first_child("Humanoid") != nullptr;
}

Instance& check_tool(lua_State* L, int idx) {
    Instance& tool = script::check_instance(L, idx);
    if (!tool.is_a("Tool")) luaL_typeerrorL(L, idx, "Tool");
    return tool;
}

// Humanoid:EquipTool(tool)
int m_equip_tool(lua_State* L) {
    Instance& humanoid = script::check_instance(L, 1);
    Instance& tool = check_tool(L, 2);
    if (Instance* character = humanoid.parent()) equip_tool(*character, tool);
    return 0;
}

// Humanoid:UnequipTools()
int m_unequip_tools(lua_State* L) {
    Instance& humanoid = script::check_instance(L, 1);
    if (Instance* character = humanoid.parent()) unequip_tools(*character);
    return 0;
}

// Tool:Activate()
int m_activate(lua_State* L) {
    Instance& tool = check_tool(L, 1);
    host_of(L).activate(tool);
    return 0;
}

const luaL_Reg kHumanoidMethods[] = {{"EquipTool", m_equip_tool}, {"UnequipTools", m_unequip_tools}, {nullptr, nullptr}};
const luaL_Reg kToolMethods[] = {{"Activate", m_activate}, {nullptr, nullptr}};

// Registers `name` as an event of Tool backed by Events::*member.
void add_event(lua_State* L, const char* name, Signal<> ToolHost::Events::* member) {
    script::add_class_event(L, "Tool", name, [name, member](lua_State* L, const std::shared_ptr<Instance>& tool) {
        ToolHost::Events& events = host_of(L).events_of(*tool);
        script::push_signal(L, name, events.*member, tool);
    });
}

}  // namespace

std::shared_ptr<ToolHost> ToolHost::install(script::ScriptVM& vm) {
    std::shared_ptr<ToolHost> host(new ToolHost());
    lua_State* L = vm.state();
    void* p = lua_newuserdatadtor(L, sizeof(HostBox), [](lua_State*, void* b) { static_cast<HostBox*>(b)->~HostBox(); });
    new (p) HostBox{host};
    lua_setfield(L, LUA_REGISTRYINDEX, kHostKey);

    script::add_class_methods(L, "Humanoid", kHumanoidMethods);
    script::add_class_methods(L, "Tool", kToolMethods);
    add_event(L, "Equipped", &Events::equipped);
    add_event(L, "Unequipped", &Events::unequipped);
    add_event(L, "Activated", &Events::activated);
    add_event(L, "Deactivated", &Events::deactivated);
    return host;
}

ToolHost::~ToolHost() {
    for (auto& [id, events] : events_) events->watching_parent.disconnect();
}

ToolHost::Events& ToolHost::events_of(Instance& tool) {
    std::unique_ptr<Events>& slot = events_[tool.id().to_string()];
    if (slot) return *slot;

    slot = std::make_unique<Events>();
    Events* events = slot.get();
    events->held = in_character(tool);
    // The reference engine fires Equipped and Unequipped when the tool's
    // parent becomes, or stops being, a character, however that happened
    // (EquipTool, the hotbar or a script setting Parent). `tool` is only
    // used while it is alive: the connection belongs to its own signal.
    Instance* raw = &tool;
    events->watching_parent = tool.property_changed_signal("Parent").connect([events, raw]() {
        const bool now = in_character(*raw);
        if (now == events->held) return;
        events->held = now;
        (now ? events->equipped : events->unequipped).fire();
    });
    return *events;
}

void ToolHost::activate(Instance& tool) {
    if (!tool.is_a("Tool") || !in_character(tool)) return;
    if (!std::get<bool>(tool.get("Enabled", Access::Engine))) return;
    events_of(tool).activated.fire();
}

void ToolHost::deactivate(Instance& tool) {
    if (!tool.is_a("Tool") || !in_character(tool)) return;
    events_of(tool).deactivated.fire();
}

}  // namespace goblocks::backpack
