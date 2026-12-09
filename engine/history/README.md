# engine/history: undo and redo

`History` watches one place and records every change to it, so editor
tools, scripts and plugins never have to report what they changed: they
change instances, then call `set_waypoint("Name")` to close one undo step.
Plugins reach it as ChangeHistoryService.

| File | What it holds |
| --- | --- |
| `history.hpp` | The `History` class: waypoints, undo, redo, recordings. Start here. |
| `history.cpp` | How changes are captured from the object model's signals and replayed. |

## Rules

- Its interface is `history.hpp`: the only headers other modules may include (the `public` line in `modules.txt`). Everything else here is private and can change freely.
- Uses `engine/core` only (`modules.txt`).
- Tests: `tests/test_history.cpp`.
- What is and is not recorded, and why, is in `ARCHITECTURE.md` under
  "Undo and redo".
