# engine/input: player input

UserInputService, ContextActionService, InputObject and the Input Action
System (InputContext, InputAction, InputBinding) for one script VM while a
place plays. The editor reports keys, mouse and gamepads to the
client world's `InputHost`; scripts read them through the two services.
Design: `docs/design/0016-player-input.md` and
`docs/design/0017-input-action-system.md`.

| File | What it holds |
| --- | --- |
| `input.hpp` | `InputHost`, the module's whole interface. Start here. |
| `input_host.cpp` | What is held, the InputObjects, firing input, and the UserInputService methods and events. |
| `context_actions.cpp` | ContextActionService: binding actions, priorities, Pass and Sink, Cancel on unbind. |
| `input_actions.cpp`, `input_actions.hpp` | Private: the Input Action System, its raw inputs, action states and events. |
| `host_registry.hpp` | Private: how the binding files find the host of a VM. |

## How input flows

1. The editor (`editor/play_input.cpp`) calls `key`, `mouse_button`,
   `mouse_move`, `wheel` or a gamepad call on the client's host.
2. The host updates what is held and the InputObject for that source (one
   per key, button or stick, reused from Begin to End).
3. Bound ContextActionService actions that list the input's KeyCode or
   UserInputType are called, highest priority first and the latest bind
   first within a priority, until one does not return
   `Enum.ContextActionResult.Pass`.
4. The Input Action System recomputes every InputAction under an enabled
   InputContext (highest Priority first) and fires Pressed, Released and
   StateChanged for those that changed.
5. UserInputService fires InputBegan, InputChanged or InputEnded, with
   `gameProcessedEvent` true when an action sank the input.

## Rules

- Uses `engine/core` and `engine/script` and Luau (`modules.txt`). Codes
  are Enum numbers, so no window-system type comes in.
- `InputHost::install` runs before the VM's scripts start. The VM's
  registry keeps the host alive; the host makes no Luau calls in its
  destructor, so it may go with the VM.
- Action functions live in a registry table of the VM
  (`kActionFunctions`), so the host holds no Luau references.
- An action belongs to the script run that bound it: once that script
  stops, the action is skipped.
- Enum numbers come from the Studio enum dump
  (`studio-probes/results/02-enums.json`).
- Input Action System state (action states, binding values) lives in
  `ActionSystem`, never in properties, so files never store it.
- Tests: `tests/test_input.cpp`, `tests/test_input_actions.cpp`.
