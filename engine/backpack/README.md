# engine/backpack: tools

A `Tool` a player carries: kept in the `Backpack`, held by the character,
activated by a click. Design: `docs/design/0017-tools-and-hotbar.md`.

| File | What it holds |
| --- | --- |
| `backpack.hpp` | `equip_tool`, `unequip_tools`, `equipped_tool`, `backpack_of`, and `ToolHost`. Start here. |
| `equip.cpp` | The Instance-level rules: moving the tool and welding its Handle to the hand. No scripting. |
| `hotbar.cpp` | `Hotbar`: which tool is in which of the nine slots, and what pressing a slot does. The editor draws it. |
| `tool_host.cpp` | The Luau side: `Humanoid:EquipTool`, `Humanoid:UnequipTools`, `Tool:Activate` and the Tool events. |

## Rules

- Uses `engine/core`, `engine/geometry` and `engine/script` (`modules.txt`).
- The hand is the character part that has a `RightGripAttachment`, so the
  Jointed and Blocky presets and custom rigs follow one rule.
- `Equipped` and `Unequipped` come from the tool's `Parent` changing to or
  from a Model with a Humanoid, so a script that sets `tool.Parent`
  directly still gets them. Only `equip_tool` makes the grip weld.
- A tool's events exist only after a script has asked for one of them.
