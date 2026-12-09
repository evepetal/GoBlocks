# 0030: Input Action System (InputContext, InputAction, InputBinding)

- **Status:** Done
- **Module:** `engine/input`
- **Pull request:** the one that adds this note

## What and why

The Input Action System lets a game describe its controls as instances
instead of code: an `InputContext` (a set of controls that can be switched
on and off) holds `InputAction`s ("Jump", "Move"), and each action holds
`InputBinding`s (E, WASD, the left stick). Scripts read an action's state
with `GetState` or listen to `Pressed`, `Released` and `StateChanged`.
Behaviour follows the Creator Hub pages for those three classes and the
`InputActionType` and `InputBindingType` enums. Defaults come from the maintainer's
Studio class dump (`studio-probes/results/class-defaults.md`), enum numbers
from the enum dump, and the member list from the public API dump.

## How it fits

- **Uses:** what `engine/input` already uses (`engine/core`,
  `engine/script`, Luau).
- **Used by:** scripts only. The editor already feeds the input host.
- **Public interface:** no new header. `input.hpp` gains
  `InputHost::action_system()`; `input_actions.hpp` is private.

## How it works

- `api/classes.gbapi` declares the three classes as plain instances, so
  they save, load, clone and show in Properties like any other.
- `input_actions.cpp` keeps what properties cannot: a raw value per
  `Enum.KeyCode` (1 for a held key or button, the amount for a trigger,
  x and y for a stick or the pointer), each action's state and events, and
  each binding's last value.
- `InputHost::fire` hands every input to the action system after
  ContextActionService and before UserInputService's events. The system
  then walks the place for `InputContext`s, highest `Priority` first, and
  recomputes each `InputAction` child from its `InputBinding` children:
  - A binding reads `KeyCode`, or the direction keys (`Up`, `Down`,
    `Left`, `Right`, `Forward`, `Backward`) when `KeyCode` is None. Both
    modifiers, when set, must be held. Sticks and triggers get the dead
    zone (0.1 to 1) and `ResponseCurve`.
  - By action `Type`: Bool presses at `PressedThreshold` and lets go below
    `ReleasedThreshold`; Direction1D is a number times `Scale`;
    Direction2D and Direction3D are vectors, clamped to length 1 when
    `ClampMagnitudeToOne`, times `Vector2Scale` or `Vector3Scale`;
    ViewportPosition reads `KeyCode.MousePosition`; CFrame stays identity.
  - The action's state is the value of the binding that most recently
    left its default and still holds one; `PreferredBinding` names it.
  - A disabled context or action reads its default.
  - A context with `Sink` hides the keys its bindings use from contexts of
    lower priority. Contexts of equal priority all see them.
- Events fire after every action is settled: `Pressed` when the state
  leaves the default, `Released` when it returns, then `StateChanged`.
- `InputBinding:Fire(value)` sets that binding's value until real input
  changes it; a `Scriptable` binding takes only `Fire`.
  `InputAction:Fire(value)` (deprecated, still used) acts as one more
  binding. A value that does not fit the action's `Type` is an error.

## Choices made

- Recompute every action on each input, rather than track which actions
  each key reaches: short, and right after any tree or property change.
  It walks the place on every input (mouse moves included); a list of
  contexts kept up to date is the upgrade if big places feel it.
- State lives beside the instances, not as hidden properties, so files and
  Properties never see it.

## How it is tested

`tests/test_input_actions.cpp` builds contexts, actions and bindings from
Luau and drives keys, a stick, a trigger and the pointer through the host:
events, clamping, the dead zone, trigger hysteresis, modifiers, the latest
binding winning, disabled contexts, Sink between priorities, `Fire` and
Scriptable bindings, Direction1D `Scale`, ViewportPosition and
`release_all`.

## Open questions

Written from memory of the docs, which the cloud proxy blocks; unverified:

- Whether contexts must sit in particular places (PlayerScripts,
  ReplicatedStorage) to be active. GoBlocks takes any context in the place.
- How several active bindings combine (GoBlocks: the latest wins), whether
  Pressed and Released fire for non-Bool types, and their order against
  StateChanged.
- Which way `Forward` points on a Direction3D action (GoBlocks: -Z).
- Whether Sink also sets `gameProcessedEvent` or blocks ContextActionService
  (GoBlocks: neither).
- Left for later: `Deadzone` (needs a NumberRange value in engine/core),
  `UIButton` and `UIModifier` (stored, not acted on), `MouseDelta` and
  `MouseWheel` bindings, touch, and VR's CFrame actions. A context
  disabled while a key is held settles at the next input, not at once.
