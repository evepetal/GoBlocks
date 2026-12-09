// Tools a player carries (docs/design/0017-tools-and-hotbar.md).
//
// A Tool waits in the player's Backpack. Equipping moves it into the
// character, welds its Handle to the right hand and fires Equipped; putting
// it away moves it back to the Backpack and fires Unequipped. Activating the
// equipped tool (a click in Play, or Tool:Activate()) fires Activated.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "engine/core/instance.hpp"
#include "engine/core/signal.hpp"

namespace goblocks::script {
class ScriptVM;
}

namespace goblocks::backpack {

// ---- Instance-level rules (no scripting needed) ----

// The Tool `character` holds now (a direct child Tool), or nullptr.
Instance* equipped_tool(const Instance& character);

// The Backpack of the Player whose Character is `character`, or nullptr
// when no player owns it.
Instance* backpack_of(const Instance& character);

// Puts `tool` in `character`'s hands: puts away the tool held now, moves
// `tool` into the character and welds its Handle to the right hand. Returns
// false, changing nothing, when `character` has no Humanoid, `tool` is not a
// Tool or is not Enabled. A tool that RequiresHandle but has none is held
// without a weld, as in the reference engine.
bool equip_tool(Instance& character, Instance& tool);

// Moves every Tool held by `character` back to the player's Backpack (or to
// nowhere when the character has no player) and removes its grip weld.
void unequip_tools(Instance& character);

// ---- The hotbar ----

// The slots along the bottom of the view in Play: the player's tools in the
// order they arrived, so a tool keeps its slot while it is held. Pressing a
// slot's number key, or clicking it, equips its tool or puts it away.
class Hotbar {
public:
    static constexpr size_t kSlots = 9;  // keys 1 to 9

    // Brings the slots up to date with what `player` carries: the Tools in
    // its Backpack and the Tool its Character holds. A tool that is gone
    // leaves and the ones after it move down; a new one joins at the end.
    void update(const Instance& player);
    // The tools in slot order, at most kSlots of them.
    std::vector<Instance*> tools() const;
    // Slot `slot` (from 0) was pressed: equips its tool, or puts it away
    // when it is the one held. Does nothing for an empty slot or a player
    // with no character.
    void press(const Instance& player, size_t slot);

private:
    std::vector<std::weak_ptr<Instance>> tools_;
};

// ---- Luau ----

// What a script VM needs to see tools: Humanoid:EquipTool,
// Humanoid:UnequipTools, Tool:Activate and the events Equipped, Unequipped,
// Activated and Deactivated. install() runs before the VM runs scripts. The
// VM's registry keeps the host alive.
class ToolHost {
public:
    static std::shared_ptr<ToolHost> install(script::ScriptVM& vm);
    ~ToolHost();
    ToolHost(const ToolHost&) = delete;
    ToolHost& operator=(const ToolHost&) = delete;

    // The player used `tool` (pressed, then released): fires Activated.
    // Does nothing unless the tool is Enabled and held by a character.
    void activate(Instance& tool);
    // The use ended (button released): fires Deactivated.
    void deactivate(Instance& tool);

    // The signals of one tool. Made when a script first asks for an event
    // of that tool; a tool nobody listens to has none.
    struct Events {
        Signal<> equipped, unequipped, activated, deactivated;
        Connection watching_parent;  // fires equipped / unequipped
        bool held = false;           // parent was a character at the last look
    };
    Events& events_of(Instance& tool);

private:
    ToolHost() = default;
    std::map<std::string, std::unique_ptr<Events>> events_;  // by Instance id
};

}  // namespace goblocks::backpack
