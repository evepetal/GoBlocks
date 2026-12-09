# 0015: Player input (UserInputService and ContextActionService)

- **Status:** Proposed
- **Module:** `engine/input` (new), fed by `editor`
- **Pull request:** the one that adds this note

## What and why

While a place plays, LocalScripts read the keyboard, mouse and gamepads
through UserInputService (events and "is this held" questions) and
ContextActionService (named actions bound to inputs, with priorities).
Character controls, tools and every game menu need this. Behaviour follows
the Creator Hub pages for UserInputService, ContextActionService,
InputObject and the KeyCode, UserInputType, UserInputState and
ContextActionResult enums. Enum numbers come from the maintainer's Studio enum dump
(`studio-probes/results/02-enums.json`), which is factual data.

## How it fits

- **Uses:** `engine/core` and `engine/script` (`bindings.hpp`,
  `luau_util.hpp`, `signals.hpp`, `script_vm.hpp`), and Luau.
- **Used by:** `editor`, which turns SDL events into engine key codes and
  hands them to the client world's input host.
- **Public interface:** `engine/input/input.hpp`: `InputHost`, made for one
  `ScriptVM` before its scripts start, with plain calls the editor makes:
  `key(code, down)`, `mouse_button(type, down, x, y)`,
  `mouse_move(x, y, dx, dy)`, `wheel(x, y, amount)`,
  `gamepad_connected(pad, bool)`, `gamepad_button(pad, code, down)`,
  `gamepad_axis(pad, code, x, y, z)` and `release_all()`. Key codes are the
  `Enum.KeyCode` numbers, so no SDL type crosses the boundary.

## How it works

- `input_host.cpp` keeps what is held (keys, mouse buttons, gamepad buttons
  and axes) and the mouse position. Each call updates that state, makes an
  InputObject (KeyCode, UserInputType, UserInputState, Position, Delta) and
  fires it at once: first through ContextActionService's bound actions, then
  UserInputService's InputBegan, InputChanged or InputEnded.
- `user_input_service.cpp` adds the UserInputService methods
  (`IsKeyDown`, `GetKeysPressed`, `IsMouseButtonPressed`,
  `GetMouseButtonsPressed`, `GetMouseLocation`, `GetMouseDelta`,
  `GetConnectedGamepads`, `GetGamepadConnected`, `GetGamepadState`,
  `IsGamepadButtonDown`, `GetNavigationGamepads`) and its events with
  `add_class_methods` and `add_class_event`, so the service still appears
  through `game:GetService` like any other.
- `context_action_service.cpp` keeps the bound actions in a stack.
  `BindAction` puts an action at the default priority (Medium, 2000),
  `BindActionAtPriority` at a given one. An input goes to the actions bound
  to it from the highest priority down, latest bound first within a
  priority. A handler that returns `Enum.ContextActionResult.Pass` lets the
  next one see it; anything else (nil included) sinks it. `UnbindAction`
  while its input is held calls the handler once with `Cancel`.
- The server world gets an input host too, so its scripts can call the
  methods (nothing is ever held there); only the client's is fed.
- The editor feeds the client host only while playing, only while the 3D
  view is hovered (mouse) or focused (keys), and not while a text field
  has the keyboard. Losing focus calls `release_all()`, which ends every
  held input, so nothing stays stuck down. F5 and the other editor
  shortcuts keep working; scripts also see those keys, as in Studio.
- `gameProcessedEvent` is true when a ContextActionService action sank
  the input (the InputBegan reference page says it is "also true for input
  events connected via ContextActionService"), otherwise false: GoBlocks
  has no TextBox focus or GUI button sinking yet.

## Choices made

- A module of its own, not more files in `engine/script`: the script
  module stays about the language, and input grows (touch, the Input
  Action System) without touching it.
- Events fire at once from the editor's calls, not queued to the next
  step: the editor makes them at the start of the frame, before scripts
  step, so the order scripts see is the same and no queue is needed.
- `MouseBehavior` and `MouseIconEnabled` are stored and readable;
  locking the real cursor waits for the play camera.

## How it is tested

`tests/test_input.cpp` makes a ScriptVM with an input host, presses keys,
buttons and sticks through the host and checks from Luau: events and their
InputObjects, `IsKeyDown` and the other questions, action priority, Pass
and Sink, Cancel on unbind, and `release_all`.

## Open questions

- Unverified (written from memory of the docs, which the cloud proxy
  blocks): that `gameProcessedEvent` is true for sunk actions, and whether
  an action that passed counts too. GoBlocks counts only a sink.
- Unverified: the exact order of ContextActionService handlers and
  UserInputService events for the same input.
