# GoBlocks architecture

This is the map of the code: what each part does, how the parts connect, and
where to make a given kind of change. Keep it current: a change that adds,
moves or removes a module updates this file in the same commit.

## The big picture

```
api/*.gbapi ──(tools/gen_api.py, at build time)──> reflection.gen.hpp + api.json
                                                          │
engine/core   Value · Reflection · Instance  <────────────┘
     │            the object model: a tree of instances whose
     │            properties come from the generated tables
     ▼
editor/       Editor (SDL3 window + GPU, Dear ImGui panels)
     │            shows and edits one place: a DataModel tree
     ▼
app/main.cpp  goblocks executable: no arguments opens the editor,
              flags print what the API database contains
```

Dependencies point one way only: `editor` uses `engine`, `engine` never
includes anything from `editor`, and `engine/core` uses no third-party
library. That keeps the engine usable without a window (tests, a future
player, command-line tools).

## Folders

| Folder | Job | Read first |
| --- | --- | --- |
| `api/` | The class database: every class, property, enum and script global, in a small text format. The single source of truth for what exists. | `classes.gbapi` |
| `tools/` | Build-time scripts. `gen_api.py` checks the database and writes the C++ tables; `fetch_icons.py` vendors and checks icons. | `gen_api.py` docstring |
| `engine/core/` | The object model. `value.*` (property value types and comparing them), `signal.hpp` (event handlers), `reflection.*` (look up classes, properties, enums, globals), `instance.*` (the tree of objects), `attributes.cpp` (custom data on instances). | `instance.hpp` |
| `editor/` | The editor window. One `Editor` class whose methods are split by job, one file each (below). | `editor.hpp` |
| `app/` | `main.cpp`, the `goblocks` executable. | |
| `tests/` | Tests run by CTest. | |
| `assets/` | Data shipped with the app: `icons/icons.map` (editor action → Lucide icon) and the vendored Lucide SVGs. | |
| `cmake/` | `Dependencies.cmake`: the pinned third-party libraries and how they are built. | |
| `packaging/` | Desktop file, app icon, metainfo and the Flatpak manifest. | |
| `.github/workflows/` | CI: build and test with sanitizers, build the Flatpak, publish releases. | `build.yml` |

## The object model (`engine/core`)

- **Value** is a `std::variant` of every property type (bool, number,
  string, Color3, Vector3, CFrame, UDim2, enum values, instance references…).
- **Reflection** wraps the generated tables: `find_class`, `properties(c)`
  (inherited first), `find_enum`, `default_value`, `find_global`. It also
  knows the exclusion list, so online-only classes cannot be created.
- **Instance** is one node of the tree. It owns its children
  (`shared_ptr`), knows its parent (raw pointer), and stores only the
  properties that differ from the class default. `get` and `set` check types
  and, for `Access::Script`, read-only and hidden flags.
- **Signal** (`signal.hpp`) is a list of handlers: `connect` returns a
  `Connection` that can `disconnect`; `fire` runs the handlers connected
  before it started, so handlers may connect, disconnect or even destroy
  the owner safely. It is what scripts will see as RBXScriptSignal.
- **Change events**: `set` and `set_parent` fire `property_changed_signal(name)`
  and then `changed()` after the value is stored, and only when it really
  changed (`values_equal`). These back Instance.Changed and
  GetPropertyChangedSignal.
- **Attributes** (`attributes.cpp`): `set_attribute`, `get_attribute`,
  `attributes()` (sorted by name), `attribute_changed()` and
  `attribute_changed_signal(name)`. Names are 1–100 letters, digits or
  underscores and may not start with `RBX`; setting Nil removes one;
  integers become numbers; instance references, Faces and
  PhysicalProperties are refused. Attributes live apart from properties and
  are not in `modified_properties()`; place files save them separately.

To add a property or class, edit `api/classes.gbapi` and rebuild; no C++
change is needed for it to appear in the Properties panel.

## The editor (`editor/`)

| File | Job |
| --- | --- |
| `editor.hpp` | The `Editor` class: all editor state in one place. |
| `editor.cpp` | Opens the window and GPU device, runs the frame loop, renders, builds the default panel layout. |
| `actions.cpp` | Every change to the place: new place, select, insert, delete, group, set a property on the selection. Panels call these; they do not change instances themselves. |
| `toolbar.cpp` | Menu bar, ribbon tabs and buttons, command bar, status bar. |
| `explorer.cpp` | Explorer panel: the instance tree, search, drag to reparent. |
| `properties.cpp` | Properties panel: one widget per value type, grouped by category. |
| `toolbox.cpp` | Toolbox panel: local parts and materials only (no online store). |
| `output.cpp` | Output panel: the log with filters. |
| `viewport.cpp` | The 3D view. A 2D placeholder until the renderer lands in M1. |
| `style.hpp/.cpp` | Colours, theme and shared UI helpers. Change the look here. |
| `icons.hpp/.cpp` | Loads `icons.map`, rasterises Lucide SVGs with NanoSVG and uploads them as GPU textures. |
| `paths.hpp` | Where bundled data (`share/goblocks` or the source tree's `assets/`) and user settings (the layout file) live. |

Each frame: SDL events → Dear ImGui new frame → bars → dock space →
panels → render into the swapchain. Panels read the place directly and call
actions to change it.

## Where to make common changes

| I want to… | Change |
| --- | --- |
| Add a class, property or enum | `api/*.gbapi`, then rebuild |
| Add a ribbon button | `toolbar.cpp` (`draw_ribbon`) and an icon line in `assets/icons/icons.map` |
| Add a panel | a new `editor/<panel>.cpp`, a `draw_<panel>` method in `editor.hpp`, a call in `Editor::frame`, a dock slot in `default_layout`, and the file in `CMakeLists.txt` |
| Change colours or spacing | `editor/style.hpp` and `style.cpp` |
| Add a third-party library | `cmake/Dependencies.cmake` (pinned tag or commit) and its licence in `THIRD_PARTY_NOTICES.md` |

## Conventions

- One job per file; a file that grows past a few hundred lines is split.
- Plain names that say what a thing is (`insert_part`, `draw_explorer`).
- Comments explain why, not what; each file opens with a line saying what
  it is for.
- No network code anywhere. GoBlocks is an offline engine; online-only
  Roblox APIs are listed in `api/excluded.gbapi` and refused at build time.
- Warnings are errors for GoBlocks code in CI (`GOBLOCKS_WERROR`), never for
  pinned libraries.

## Coming next

Later milestones add folders here as they land: a renderer (M1), saving and
loading places (M2), Luau scripting and play mode (M3), solid modelling
(M4) and plugins (M5). Each gets its own folder under `engine/` and a row
in the tables above.
