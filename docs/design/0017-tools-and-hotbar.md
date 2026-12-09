# 0017: Tools and the hotbar

- **Status:** Accepted. Part 1 (tools) is PR 119; part 2 (the hotbar, section 4) followed.
- **Module:** `engine/backpack`, `editor` (the hotbar)
- **Pull request:** the draft pull request that claims the plan task "Tools"

## What and why

A game gives its players things to hold: a sword, a flashlight, a building
tool. The Creator Hub's `Tool` page describes a Tool that waits in the
player's Backpack, is held in the right hand when equipped, and fires
`Activated` when the player clicks. A hotbar along the bottom of the view
lists the Backpack's tools and lets the player pick one with the number keys
or a click.

## How it fits

- **Uses:** `engine/core`, `engine/geometry` (CFrame maths), `engine/script`
  (the Luau side). The test also uses `engine/characters` and `engine/physics`.
- **Used by:** `editor/play.cpp` installs a `ToolHost` in each script world.
  The hotbar (second part) uses `equip_tool`, `unequip_tools` and the host's
  `activate`.
- **Public interface:** `backpack.hpp`.

## How it works

1. **Classes.** `BackpackItem` (abstract, a Model with `TextureId`) and `Tool`
   (`CanBeDropped`, `Enabled`, `ManualActivationOnly`, `RequiresHandle`,
   `ToolTip`, `Grip`). The reference engine also has `GripPos`, `GripForward`,
   `GripRight` and `GripUp`; they are views of `Grip`, not added yet.
2. **Equipping.** `equip_tool(character, tool)` needs a Humanoid and an
   Enabled Tool. It puts away the held tool, moves the tool into the
   character, and welds the Handle to the hand: a `Weld` named `RightGrip`
   in the hand, `C0` the hand's `RightGripAttachment`, `C1` the tool's `Grip`
   (`Part1.CFrame = Part0.CFrame * C0 * C1:Inverse()`). The Handle is moved
   to where the weld holds it at once, so it does not jump on the first
   physics step. Putting away moves the tool to the player's Backpack and
   removes the weld.
3. **Events.** `ToolHost` makes a tool's signals when a script first asks
   for one of its events. `Equipped` and `Unequipped` follow the tool's
   `Parent` entering or leaving a character, however that happens.
   `Activated` and `Deactivated` are fired by `Tool:Activate()` and by the
   editor's mouse click; they fire only for an Enabled tool a character holds.
4. **Hotbar (second pull request).** Slots 1 to 9 show the Backpack's tools
   in the order they arrived, so a tool keeps its slot while held. The number
   keys and a click equip or put away; a click in the view activates the held
   tool unless `ManualActivationOnly`. The bar is drawn by the editor, with
   no GUI objects, until the GUI module can draw a ScreenGui of its own.
   `backpack::Hotbar` keeps the slots; `editor/hotbar.cpp` draws them. The
   server owns the player, so a slot press equips the server's tool and
   replication shows it on the client. A click fires `Activated` on the
   server's tool and on its client copy, and the release fires
   `Deactivated` on the same ones. Slots show the tool's name; `TextureId`
   images wait for the GUI module.

## Choices made

- A new module, not `engine/characters`: tools depend on scripting, and
  characters must stay usable without it.
- Events watch `Parent` instead of hooking `equip_tool`, because scripts set
  `tool.Parent = character` all the time.
- No `Equipped(mouse)` argument yet: `Mouse` is deprecated and `Player:GetMouse`
  does not exist here. Scripts get the event with no arguments.

## How it is tested

`tests/test_backpack.cpp`: equip, swap and put away on both rigs, the weld
frames, refusals (disabled tool, no Humanoid, not a Tool), the four events
from real Luau including `Parent` set by a script, and a walk in the physics
world checking that the Handle stays with the hand.

## Open questions

- Setting `tool.Parent = character` fires Equipped but makes no grip weld
  (only `equip_tool` does). The reference engine welds in that case too; it
  needs a watcher on every Tool entering a character.
- Whether `Humanoid:EquipTool` on a tool already in the character does
  nothing or re-welds. We re-weld.
- Dropping a tool (`CanBeDropped`) is not done.
