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

1. Copy `TEMPLATE.md` to `NNNN-short-name.md`, using the next free number.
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
| [0001: RenderFidelity detail levels](0001-render-fidelity.md) | Done |
| [0002: Lazy union rebuild](0002-lazy-union-rebuild.md) | Done |
| [0003: Physics sleep](0003-physics-sleep.md) | Done |
| [0005: Blocky and Jointed rig presets](0005-rig-presets.md) | Done |
| [0006 Explorer selection and drag](0006-explorer-selection-and-drag.md) | Done |
| [0011: Picking uses each part's real shape](0011-picking-real-shapes.md) | Done |
| [0012: Reversed depth for the camera](0012-reversed-depth.md) | Done |
| [0013: Joints that move: hinges, ball sockets, rods, ropes and springs](0013-joints-that-move.md) | Proposed |
| [0014: GUI layouts and size constraints](0014-gui-layouts.md) | Accepted |
| [0016: Player input](0016-player-input.md) | Done |
| [0017: BillboardGui, SurfaceGui and UIGradient](0017-world-gui.md) | Accepted |
| [0017: Lighting, sky, atmosphere and post effects](0017-lighting-sky-post-effects.md) | Done |
| [0021: Script editor](0021-script-editor.md) | Accepted |
| [0019: The wider script services](0019-wider-services.md) | Accepted |
| [0017: Animation playback](0017-animation-playback.md) | Accepted |
| [0017: Humanoid states, death and respawn](0017-humanoid-states.md) | Done |
| [0018: Touched, TouchEnded and collision groups](0018-touched-and-collision-groups.md) | Done |
| [0020: Particle emitters](0020-particle-emitters.md) | Accepted |
