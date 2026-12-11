# Design notes

A design note is one page, written before a big feature, that says what
will be built and how it fits the modules around it. It lets the people
(and the Claude threads) working in parallel agree on the shape of a change
before anyone writes code, and it stays behind as the record of why the
code looks the way it does.

## When to write one

Write a note before a change that does any of these:

- adds a module, or a new `uses` line in `modules.txt`
- changes a header that another module includes
- adds a third-party library
- adds a file format, a thread, or anything that runs during Play

Bug fixes and changes inside one module do not need a note.

## How

1. Copy `TEMPLATE.md` to `NNNN-short-name.md`, using the next free number. Check the open pull
   requests too, because builders working in parallel can pick the same
   number.
2. Fill it in. Keep it to one page; link to research notes rather than
   repeating them.
3. Open it as its own small pull request, or as the first commit of the
   feature's pull request. The reviewer checks the note before the code.
4. When the code lands, set the status to `Done` and fix anything that
   turned out differently. A note that no longer matches the code is
   worse than none.

Notes are numbered and never deleted. If a later change replaces a design,
write a new note and set the old one's status to `Replaced by NNNN`.

## Index

| Note | Status |
| --- | --- |
| [0001: RenderFidelity detail levels by distance](0001-render-fidelity.md) | Done |
| [0002: Rebuild a union's geometry only when it is first needed](0002-lazy-union-rebuild.md) | Done |
| [0003: Physics sleep, one wake path, and the Awake Parts overlay](0003-physics-sleep.md) | Done |
| [0004: Union collision by CollisionFidelity](0004-union-collision-fidelity.md) | Done |
| [0005: Blocky and Jointed rig presets](0005-rig-presets.md) | Done |
| [0006: Explorer selection and drag to reparent](0006-explorer-selection-and-drag.md) | Done |
| [0007: Script zones in the profiler (debug.profilebegin / profileend)](0007-script-profiler-zones.md) | Done |
| [0008: One value codec for remote arguments and data stores](0008-value-codec.md) | Done |
| [0009: Local data stores](0009-local-data-stores.md) | Done |
| [0010: Server and client worlds in Play](0010-server-and-client-worlds.md) | Done |
| [0011: Picking uses each part's real shape](0011-picking-real-shapes.md) | Done |
| [0012: Reversed depth for the camera](0012-reversed-depth.md) | Done |
| [0013: Joints that move: hinges, ball sockets, rods, ropes and springs](0013-joints-that-move.md) | Proposed |
| [0014: GUI layouts and size constraints](0014-gui-layouts.md) | Accepted |
| [0015: Default character, Humanoid movement and camera](0015-default-character.md) | Done |
| [0016: Avatar Settings](0016-avatar-settings.md) | Accepted |
| [0017: Tools and the hotbar](0017-tools-and-hotbar.md) | Proposed |
| [0018: Touched, TouchEnded and collision groups](0018-touched-and-collision-groups.md) | Done |
| [0019: The wider script services](0019-wider-services.md) | Accepted |
| [0020: Particle emitters](0020-particle-emitters.md) | Accepted |
| [0021: Script editor](0021-script-editor.md) | Accepted |
| [0022: Toolbox My Models](0022-toolbox-my-models.md) | Done |
| [0023: Drawing Jointed bodies with GPU skinning](0023-skinned-mesh-rendering.md) | Done |
| [0024: Surface-following drag](0024-surface-following-drag.md) | Done |
| [0025: GUI objects drawn by GoBlocks](0025-gui-objects.md) | Accepted |
| [0026: Sound playback](0026-sound.md) | Done |
| [0027: MeshPart, SpecialMesh and OBJ / glTF import](0027-mesh-import.md) | Accepted |
| [0028: Settings dialog](0028-settings-dialog.md) | Accepted |
| [0029: Player input (UserInputService and ContextActionService)](0029-player-input.md) | Done |
| [0030: Input Action System (InputContext, InputAction, InputBinding)](0030-input-action-system.md) | Done |
| [0031: Animation playback](0031-animation-playback.md) | Accepted |
| [0032: BillboardGui, SurfaceGui and UIGradient](0032-world-gui.md) | Accepted |
| [0033: Humanoid states, death and respawn](0033-humanoid-states.md) | Done |
| [0034: Lighting, sky, atmosphere and post effects](0034-lighting-sky-post-effects.md) | Done |
| [0035: MaterialVariant, MaterialService and SurfaceAppearance](0035-material-variants-and-surface-appearance.md) | Accepted |
