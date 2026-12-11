# GoBlocks architecture

This is the map of the code: what each part does, how the parts connect, and
where to make a given kind of change. It is written so that a person can
find their way around, change things and check the code without any tools
beyond an editor, a terminal and CMake. Keep it current: a change that adds,
moves or removes a module updates this file in the same commit.

## The modules

GoBlocks is split into modules. A module is one folder of C++ with one job,
its own `README.md`, and a written list of what it may use. They sit in
layers, and each layer only uses the layers below it:

```
 app                 the goblocks executable: picks the editor or a command-line job
  │
 editor              the window: panels, ribbon, Move/Scale/Rotate tools, 3D view
  │
  ├── engine/input       UserInputService, ContextActionService, input actions
  │        │  uses script
  ├── engine/backpack    Tools: equipping, Tool events, activating a held tool
  │        │  uses script
  ├── engine/plugins     Studio plugins: plugin global, toolbars, Selection, ChangeHistoryService
  │        │  uses history and script
  ├── engine/script      Luau: sandboxed VM, task scheduler, instance API, data types
  │        │  uses codec, datastore and animation
  ├── engine/animation   plays KeyframeSequence clips into Motor6D.Transform (uses formats)
  ├── engine/codec       values leaving a script (remotes, data stores) and their JSON form
  ├── engine/datastore   data store values in JSON files beside the place, throwaway overlay in Play
  ├── engine/replication Play's client world, kept in step with the server world
  ├── engine/history     undo and redo
  ├── engine/codeedit    script editing without the UI: text buffer, Luau colours, errors, completions, types
  ├── engine/formats     open and save place and model files
  ├── engine/render      draws the place on the GPU (only renderer.* and post_effects.* touch the GPU)
  │        │  uses gui (the interface it draws over the 3D view)
  ├── engine/gui         lays out ScreenGuis (frames, scrolling frames) into rectangles
  ├── engine/physics     Jolt physics, only during Play and only on unanchored parts
  ├── engine/sound       Sounds in Play: time, looping, distance, pan; miniaudio plays them
  ├── engine/modeling    Union, Intersect, Negate, Separate on parts
  ├── engine/characters  Blocky and Jointed rigs; Jointed bodies bend at joints
  │        │  render, physics, modeling and characters all use geometry
  ├── engine/geometry    shapes as triangle meshes, mesh files (OBJ, glTF), booleans on solids
  │
 engine/core         the object model: values, classes, instances, signals
 engine/profile      frame profiler: named zones per frame (uses nothing, like core)
  ▲
 api/*.gbapi         every class, property and enum, as plain text
```

The rules, in plain words:

1. **Downward only.** Nothing in `engine/` includes anything from `editor/`
   or `app/`, so the engine runs without a window (tests, command-line
   tools, a future player).
2. **`engine/core` uses nothing.** No other module and no third-party
   library, so the object model can be read and tested on its own.
3. **Each third-party library stays in the modules that need it.** Jolt only
   in `engine/physics`, cgltf only in `engine/geometry/mesh_file.cpp`, Manifold only in `engine/geometry` (and there only
   in `solid.cpp`), Luau in `script`, `plugins` and `codeedit` (its parser and type checker), SDL in
   `render` and `editor`, LZ4 and Zstandard only in `formats`, miniaudio
   only in `engine/sound`, Dear ImGui and NanoSVG only in `editor`.
4. **Modules talk through small public headers.** A module may include
   another module only if its `uses` line in `modules.txt` names it, and
   then only the headers on that module's `public` line. Everything else is
   private to the module, so it can be rewritten without touching, or
   rebuilding, any other module. A module's own tests may include its
   private headers.

`modules.txt` is the exact form of these rules: one block per module with
what it is for, what it uses, which libraries it includes and which tests
check it. `python3 tools/modules.py check` reads every `#include` in the
code and fails, naming the file and line, if one breaks a rule. CI runs it
first on every pull request. To add a dependency, add it to the module's
`uses` line and say why in the pull request; the reviewer checks that line
like code.

Every module folder has a `README.md` with its files, where to start
reading, and the rules that apply to it; the check fails without one. Read
it before changing a module. The sections further down this file explain
how each module behaves in more depth.

Big changes start with a one-page design note in `docs/design/` (its README
says when one is needed), reviewed before the code.

## Checking the code by hand

Everything CI does can be run from a terminal, in this order:

```
python3 tools/modules.py check                  # module rules
cmake -S . -B build -G Ninja                    # configure (fetches pinned libraries)
cmake --build build                             # build
ctest --test-dir build --output-on-failure      # every test
```

The only generated code is the data of the class database:
`tools/gen_api.py` turns `api/*.gbapi` into `reflection.gen.hpp` in the
build folder, and only `engine/core/reflection.cpp` includes it. The types
that data fills in are hand-written in `engine/core/api_types.hpp`. To see
what a class has, read its `.gbapi` entry, or run
`./build/goblocks --class Part`.

## Other folders

| Folder | Job | Read first |
| --- | --- | --- |
| `api/` | The class database: every class, property, enum and script global, in a small text format. The single source of truth for what exists. | `classes.gbapi` |
| `modules.txt` | The module rules (above). | the comment at its top |
| `tools/` | Scripts. `gen_api.py` checks the database and writes the C++ tables; `fetch_icons.py` vendors and checks icons; `modules.py` checks `modules.txt` and picks the tests a pull request needs; `deps.py` finds, builds and shares prebuilt dependency bundles; `setup-cloud.sh` installs the build packages on Ubuntu or Debian. | each script's opening comment |
| `tests/` | Tests run by CTest, one `test_<name>.cpp` per test. `tests/luau/*.luau` are script tests, one fresh VM each. `tests/contracts/` holds contract tests: what one module promises the modules that use it, checked through public headers only. | `contracts/README.md` |
| `docs/` | `file-format.md` (every format GoBlocks reads or writes), `design/` (design notes and the template), `ci.md` (how CI is set up). | `design/README.md` |
| `assets/` | Data shipped with the app: `icons/icons.map` (editor action → Lucide icon) and the vendored Lucide SVGs. | |
| `cmake/` | The pinned libraries, one file each: `SDL.cmake`, `Luau.cmake`, `Jolt.cmake`, `Manifold.cmake`, `FormatDependencies.cmake` (LZ4 and Zstandard), `Dependencies.cmake` (Dear ImGui and NanoSVG for the editor), and `GuiDependencies.cmake` (stb_truetype, stb_image and the Source Sans 3 font for interface text and images, downloaded and checked by hash; not in the bundle). `PrebuiltDeps.cmake`: uses those libraries already compiled when a matching bundle exists (`deps/README.md`). `Shaders.cmake`: GLSL to SPIR-V at build time. `BuildSpeed.cmake`: optional unity builds, precompiled headers and the mold linker, all off by default. | |
| `deps/` | The small CMake project that compiles the pinned libraries into a prebuilt bundle, and the script CI uses to build Ubuntu bundles. | `deps/README.md` |
| `packaging/` | Desktop file, app icon, metainfo and the Flatpak manifest. | |
| `.github/workflows/` | CI: the module check, build and test with sanitizers, the Flatpak, releases. Every job runs on a GitHub-hosted runner (`docs/ci.md`). | `build.yml` |

## The object model (`engine/core`)

- **Value** is a `std::variant` of every property type (bool, number,
  string, Color3, Vector3, CFrame, UDim2, enum values, instance references…).
  `InstanceRef` holds a `weak_ptr`: a property never keeps an instance alive,
  and a freed instance reads as nil. Use `get()` for a quick look and
  `lock()` when the next call could free it.
- **Reflection** wraps the generated tables: `find_class`, `properties(c)`
  (inherited first), `find_enum`, `default_value`, `find_global`. It also
  knows the exclusion list, so online-only classes cannot be created.
- **Instance** is one node of the tree. It owns its children
  (`shared_ptr`), knows its parent (raw pointer, cleared when the parent
  dies), and stores only the properties that differ from the class default.
  `get` and `set` check types and, for `Access::Script`, read-only and
  hidden flags. Linked properties are kept in step in `set`: on a part,
  setting BrickColor sets Color to its RGB, and setting Color moves
  BrickColor to the nearest of the 208 named colours (Manhattan distance,
  as measured in Studio); both fire change events, BrickColor first when
  Color was set. `normalize` turns written values into stored ones: part
  Color to 8 bits per channel (truncated and wrapped), Name cut to 100
  bytes and at a NUL, unknown BrickColor numbers to 194. A tree is at most `kMaxTreeDepth` (4096) levels deep, root included (the
  file reader uses the same constant), checked
  in `set_parent`; the destructor frees a subtree with a loop, not
  recursion, and detaches children that are still referenced elsewhere.
- **Clone** (`clone.cpp`): `Instance::clone` copies an instance and its
  descendants with a loop (properties, attributes, preserved file data, a
  new id, no connections). References into the copied subtree move to the
  copies. `Access::Script` follows Archivable; `Access::Engine` copies all.
- **Engine data**: one opaque, immutable `EngineData` slot per instance
  for modules that keep data with no property type (union geometry). It dies
  with the instance and `clone` shares it.
- **Signal** (`signal.hpp`) is a list of handlers: `connect` returns a
  `Connection` that can `disconnect`; `fire` runs the handlers connected
  before it started, so handlers may connect, disconnect or even destroy
  the owner safely. It is what scripts will see as RBXScriptSignal.
- **Change events**: `set` and `set_parent` fire `property_changed_signal(name)`
  and then `changed()` after the value is stored, and only when it really
  changed (`values_equal`). These back Instance.Changed and
  GetPropertyChangedSignal.
- **Tree events**: `set_parent` fires `child_removed()` on the old parent
  and `child_added()` on the new one after the tree is updated, then the
  child's own Changed("Parent"). These back ChildAdded and ChildRemoved.
  Then `descendant_removing()` and `descendant_added()` fire on every old
  or new ancestor for the child and its subtree (DescendantRemoving fires
  after the move, unlike the reference engine; note 0019).
- **Tags** (`tags.cpp`): `add_tag`, `remove_tag`, `has_tag`, `tags()`,
  kept one per line in the hidden `Tags` property, so files, Clone and
  undo carry them. A tag change fires `tag_changed_below()` on the
  instance and each ancestor, which CollectionService watches at the root.
- **Attributes** (`attributes.cpp`): `set_attribute`, `get_attribute`,
  `attributes()` (sorted by name), `attribute_changed()` and
  `attribute_changed_signal(name)`. Names are 1–100 letters, digits or
  underscores and may not start with `RBX`; setting Nil removes one;
  integers become numbers; instance references, Faces and
  PhysicalProperties are refused. Attributes live apart from properties and
  are not in `modified_properties()`; place files save them separately.

- **Identity and kept data**: every instance has a permanent random
  `InstanceId` (`id()`), which files use for references. `preserved()`
  holds what a file contained that GoBlocks cannot use yet (an unknown
  class name, unknown properties), so saving writes it back. Only
  `engine/formats` reads or writes these.

To add a property or class, edit `api/classes.gbapi` and rebuild; no C++
change is needed for it to appear in the Properties panel.

## Scripting (`engine/script`)

One `ScriptVM` runs the scripts of one place. In play mode a `ScriptRunner`
owns it: the editor makes one for the server world and one for the client
world when play starts (`Side::Server` and `Side::Client`; each runs only
its side's scripts) and drops them when play stops, so nothing a script
did survives into edit mode. Library: `goblocks_script` (links `goblocks_core`, `Luau.VM`,
`Luau.Compiler`; Luau is pinned in `cmake/Luau.cmake`).

| File | Job |
| --- | --- |
| `script_vm.hpp/.cpp` | Creates the `lua_State`, installs everything below, applies the sandbox, enforces the memory budget (custom allocator) and the per-resume time limit (interrupt callback). `run_script` starts a Script; `run_source` runs command-bar code; `step(now)` is called once per frame. |
| `script_runner.hpp/.cpp` | Play mode's scripts. `should_run` says whether a Script or LocalScript runs where it is (service, RunContext, enabled; the rules are in its header comment). `ScriptRunner` starts the ones that should when play starts, then watches the place: a script that arrives where scripts run starts, one that is disabled or leaves the place stops, and a RunContext change restarts it. ModuleScripts run only when required; a module's code belongs to the script that required it first, and stops with it (a load cut short that way fails for every other requirer). |
| `local_player.hpp/.cpp` | Adds the player (Player1, with PlayerScripts, PlayerGui and Backpack filled from the Starter containers) so LocalScripts have somewhere to run. The server world's player is not its LocalPlayer; the client gets the player by replication and makes it its LocalPlayer. |
| `scheduler.hpp/.cpp` | `TaskScheduler`: which suspended thread runs when. Backs `task.*`, legacy `wait/spawn/delay`, and `require` of a module that yields. |
| `bindings.hpp` | The functions every binding file shares: push/read values, instances and enum items, and the `register_*` entry points. |
| `instance_api.cpp` | Instances in Luau: property get/set through Reflection, the Instance and DataModel methods, `Instance.new`, `Clone`, `Destroy`. |
| `values.cpp` | Property `Value` ↔ Luau value, with the coercions scripts expect (enum by item, number or name; nil for an empty reference). |
| `enums.cpp` | The `Enum` global, built from the enum database. |
| `signals.hpp/.cpp` | Events: `RBXScriptSignal` and `RBXScriptConnection` over any `goblocks::Signal` (`push_signal`). Instance events: Changed, ChildAdded, ChildRemoved, AttributeChanged, Get*ChangedSignal. |
| `globals.cpp` | `print`, `warn`, `typeof`, clocks, the `task` library, `require`, `game`/`workspace`. |
| `luau_util.hpp/.cpp` | Typed userdata helpers, `define_type` (a data type's metatable), `guarded` (engine exceptions → Luau errors). |
| `tags.hpp` | One userdata tag per engine type. |
| `types/` | Data types: `vector3.cpp` (Luau's native vector), `cframe.cpp`, `color3.cpp`, `vector2.cpp`, `udim.cpp` (UDim, UDim2, Rect), `brickcolor.cpp`, `misc.cpp`, `sequences.cpp`, `random.cpp`; shared math in `math.hpp`; `register.cpp` lists them all. |

How it fits together:

- **Sandbox.** Libraries and the shared globals table are frozen
  (`luaL_sandbox`). Each script runs in its own thread with a private,
  writable globals table that falls back to the shared one
  (`luaL_sandboxthread`), so scripts cannot change what other scripts see,
  except through `_G` and `shared`, which are plain shared tables on purpose.
  There is no `loadstring`, `load`, file or process access.
- **Generated bindings.** Nothing per class is hand-written for properties:
  `Instance.__index` asks Reflection for the property, so every class and
  property in `api/classes.gbapi` is scriptable automatically. Member lookup
  order is property, then method (per-class tables in `instance_api.cpp`,
  searched up the class chain), then child by name.
- **Identity.** Each instance and enum item is one Luau value for its whole
  life (registry caches), so `==` and table keys work. A script holding an
  instance keeps it alive.
- **Events.** A script's handler runs in a new thread, like `task.spawn`,
  so one that waits or errors cannot affect the code that fired the event.
  Handlers check a token that expires with the VM, and the VM disconnects
  everything it connected when it is destroyed, because instances outlive
  play mode.
- **Stopping a script.** Each `run_script` call is a numbered run, stored
  as Luau thread data on the script's thread. Threads it creates inherit the
  number (Luau's `userthread` callback), and event handlers get the number
  of the run that connected them. `stop_script` drops the run's queued
  threads and disconnects its connections, so a disabled or removed script
  stops completely. Code with no script (the command bar) is run 0.
- **Errors.** Engine code throws `PropertyError`; bindings run it inside
  `guarded`, which turns it into a Luau error. Uncaught script errors go to
  the output sink with a stack trace and never reach C++.
- **Values leaving a script.** `pack.hpp` turns a Luau value into a
  `codec::Packed` tree (`engine/codec`) by the rules of where it is going:
  remote arguments (datatypes and instances kept, functions dropped) or
  data stores (JSON-shaped values only, saved with `codec::to_json`).
  `push_packed` builds a fresh Luau value back. One packer serves both, so
  one test suite covers both (`docs/design/0008-value-codec.md`).
- **Remotes.** `remotes.cpp` gives RemoteEvent and UnreliableRemoteEvent
  their Fire methods and events, and RemoteFunction its Invoke methods
  and callbacks (callback members are set through `add_class_callback`;
  an Invoke yields and is resumed by the Reply message, or for
  InvokeClient by a 30-second timeout). A Fire call packs its arguments
  (`PackRules::Remote`) and hands them to the VM's remote sink. The editor
  puts them on `engine/replication`'s `RemoteBus`, and after the sender's
  scripts have run, delivers them into the other world's VM with
  `deliver_remote`, with instances swapped for their twins
  (`docs/design/0010-server-and-client-worlds.md`).
- **CollectionService.** `collection_service.cpp` binds the service's
  tag methods and per-tag added/removed signals, fed by the place root's
  descendant and tag signals (`docs/design/0019-wider-services.md`).
- **RunService.** `run_service.cpp` gives RunService its events and
  methods. A played frame goes: client `pre_render` (BindToRenderStep
  functions by priority, then PreRender/RenderStepped), server
  `pre_simulation` (PreAnimation, PreSimulation, Stepped), physics, server
  `step` (PostSimulation/Heartbeat, then waiting threads), replication and
  remotes, then the client's `pre_simulation` and `step`. IsClient and
  IsServer follow the runner's side; edit mode counts as the server.
- **Touches and collision groups.** `touch_events.cpp` gives BasePart
  Touched and TouchEnded; Play hands it the server physics world's touch
  signals (`set_touch_events`), and every other VM gets events that never
  fire. `collision_groups_api.cpp` puts the group methods on Workspace and
  PhysicsService; they edit Workspace's hidden `CollisionGroups` text
  (`engine/core/collision_groups.hpp`), which physics watches. See
  `docs/design/0018-touched-and-collision-groups.md`.
- **Data stores.** `datastore_api.cpp` gives `DataStoreService` and
  `DataStore` their methods. Values go through `pack.hpp` and
  `codec::to_json` into `engine/datastore`'s `LocalStore`: one JSON file
  per key at `<place>.gbdata/<store>/<scope>/<key>.json`. The editor gives
  each Play VM a store whose writes go to a memory overlay, dropped on
  Stop; a VM with no store (plugins, edit mode) refuses data store calls.
  Each method yields until the next step, as the reference engine's do
  (`docs/design/0009-local-data-stores.md`).

## Solid modelling (`engine/geometry`, `engine/modeling`)

- **Mesh** is what gets drawn: positions, normals, colours and indices in
  the part's own frame, in studs, counter-clockwise outward. Plain parts
  and operations both produce one, so the renderer needs no special cases.
- **Part shapes** follow fixed rules shared with the renderer (listed in
  `primitives.hpp`): Ball uses the smallest axis, Cylinder runs along X,
  Wedge is tall at the back, CornerWedge's tip is the top right front corner.
  All five are convex, so a part's solid is the convex hull of its corners.
- **Solid** is a closed shape with a colour on every face. Booleans keep
  face colours; faces cut by a negated part take that part's colour.
  `combine` unions or intersects the positive inputs, then subtracts the
  negated ones. Results over 20,000 triangles are simplified until they fit,
  or the operation fails.
- **Mesh files** (`mesh_file.*`, `docs/design/0027-mesh-import.md`): OBJ
  (our own reader) and glTF (cgltf) become one Mesh centred on its box, one
  file unit per stud. MeshPart stretches it to Size; a SpecialMesh child
  reshapes its parent (a file mesh at its own size times Scale, or a
  built-in shape at Size times Scale). Only local files load, read once
  and cached. Physics gives a MeshPart the hull of its mesh unless its
  CollisionFidelity is Box. The Import button (`editor/files.cpp`) makes a
  MeshPart from a file.
- **Operations** (`modeling`): the result sits at the centre of the
  solid's bounding box, turned like the main part (the first part that is not
  negated), and copies its look and behaviour. It keeps its solid in its own
  frame plus detached copies of its source parts (`OperationData`), so it can
  be resized, nested in another union, drawn with any `SmoothingAngle` or
  `UsePartColor`, and separated back into parts that follow its moves.
- `OperationData` derives from `EngineData` and rides in the part's
  engine-data slot, because the object model has no property type for
  geometry. It lives and dies with its part, and `Instance::clone` shares it.
  When place files store union data, the loader and saver call
  `operation_data` and `set_operation_data`.
- Source parts are copied with `Instance::clone(Access::Engine)`, which
  ignores Archivable so no source is ever left out.
- None of these functions changes the place: they return new, unparented
  instances, so the editor can do the whole change as one undo step.

## Files (`engine/formats`)

The full format is in `docs/file-format.md`. The module sits on top of the
object model and nothing in `engine/core` depends on it.

| File | Job |
| --- | --- |
| `files.hpp/.cpp` | The entry point: `open_file` and `save_file` pick the format from the extension (and, when opening, from the first bytes). Saves go through a temporary file and a rename. Roblox extensions can be opened, never saved. |
| `document.hpp` | `LoadResult` (what opening gives back: kind, roots, warnings) and `ImportReport`. |
| `native_xml.*` | Writes and reads `.gbpx` / `.gbmx`: header, version and feature checks, IDs, references, attributes, kept values. |
| `native_binary.*` | Writes and reads `.gbp` / `.gbm`: the same data in checksummed, compressed chunks. Converting between the two native forms loses nothing. |
| `operations.*` | Saving unions, intersections and negated parts: what files store for each (its source parts and original size and place), and handing them to `engine/modeling` on open, which rebuilds each union's geometry the first time it is needed (`docs/design/0002-lazy-union-rebuild.md`). The one place this module uses solid modelling. |
| `native_common.hpp` | What both native forms share: feature names, kept-value origins, which instances are saved. |
| `compression.*` | LZ4 and Zstandard behind one `compress` / `decompress` pair, and CRC-32. The only code that touches those libraries. |
| `binary_io.hpp` | Bounds-checked little-endian reading and writing; a short read throws `FormatError`. |
| `roblox_binary.*` | Imports `.rbxl` / `.rbxm`: decodes the column chunks into the elements a Roblox XML file would hold, then hands them to the XML importer, so both Roblox forms share one set of rules. |
| `value_text.*` | The text form of each value type in native XML. Change an encoding here and in the spec together. |
| `roblox_xml.*` | Imports `.rbxlx` / `.rbxmx`: the property-name table (`kAliases`), value conversion, the import report. `import_roblox_document` is also the second half of the binary import, and `apply_roblox_property` runs when a native file holds values kept from an import. |
| `roblox_attributes.*` | Decodes the attribute blob in Roblox files. |
| `xml.*` | A small XML reader and writer (no third-party library), with exact control over layout. |
| `base64.*` | Base64 for bytes inside XML. |

LZ4 and Zstandard are compiled from pinned sources by
`cmake/FormatDependencies.cmake`.

How unknown data survives: an unknown class becomes an
`UnsupportedInstance` (a GoBlocks-only class in `classes.gbapi`) that
remembers the original name; an unknown property or a value that does not
fit becomes a `RawProperty` on the instance. Writers put both back exactly
as they were read.

## Undo and redo (`engine/history`)

`History` watches one place (usually the DataModel) and records changes as
they happen, so nothing that edits the place has to report to it. Editor
tools, scripts and plugins just change instances, then name the step.

- **What is recorded**: writes to saved, writable properties (not derived
  ones like Position, which the engine recomputes from CFrame), attribute
  changes, and Parent changes. A change signal only says *that* something
  changed, so History keeps its own copy of each watched instance's values
  to know the old one.
- **Create and delete are reparents.** An instance entering the watched
  tree (seen through `child_added`) is an insert; leaving it is a delete.
  Steps hold `shared_ptr`s to the instances they touch and to any instance
  a recorded value points at, so undoing a delete brings back the same
  object. Edits made while an instance is outside the place are not
  recorded: they are part of what gets inserted.
- **Steps**: changes collect until `set_waypoint(name)` closes them into
  one undo step. Consecutive writes to the same property merge (a drag is
  one change). `undo()` first undoes anything since the last waypoint.
  Any new change clears the redo list. Oldest steps drop past
  `set_max_steps` (256).
- **Recordings** mirror ChangeHistoryService's TryBeginRecording and
  FinishRecording: one open recording per owner (plugin), changes go to
  the newest open one, and finishing commits, cancels (reverts) or appends
  to the previous step. Undo and redo refuse while a recording is open.
- Undo and redo write values back with `Access::Engine` while a flag stops
  those writes from being recorded again. They never throw: a write the
  place now refuses (possible after edits made while history was disabled)
  is skipped and reported through `write_failed()`, and the rest of the
  step still applies.
- **View-only state is not recorded.** A Camera's CFrame and Focus are
  skipped, so the viewport can write them every frame without filling the
  undo list; inserting, deleting or reparenting a Camera is still undoable.
  Any instance passed to `ignore()` is skipped entirely, with everything
  under it.
- **Known cost**: History keeps its own copy of every recorded property of
  every instance in the place, which roughly doubles property memory on a
  big place. If Changed ever carries the old value (or `engine/core` gets
  a before-change hook), that copy can go.

The plugin layer maps ChangeHistoryService straight onto this class (see
below). The editor owns one `History` per open place.

## Plugins (`engine/plugins`)

A plugin is one file in the local plugins folder: a `.lua`/`.luau` file
(one Script) or a model file whose Scripts make up the plugin. There is no
plugin store, no installing by id and no auto-update: GoBlocks is offline.

- **PluginHost** scans the folder (flat, sorted by name, hidden files
  skipped), keeps an `Entry` per file (`Unloaded`, `Running`, `Failed` with
  an error, or `Disabled`), and starts each one. `rescan()` loads new files,
  reloads changed ones and forgets removed ones. The disabled list lives in
  `<state>/plugins.json`.
- **Two seams keep this module small.** Model files are read by a
  `ModelLoader` the editor registers per extension, so the host does not
  depend on the file format code. Scripts are run by a `PluginRunner`, which
  the Luau runtime implements; with no runner, plugins are listed but not
  started.
- **Plugin** is the `plugin` global and lives exactly as long as the plugin
  runs. It owns its toolbars, buttons and actions (`unique_ptr`, so the
  references scripts hold stay valid), its settings, and its own
  `ChangeHistoryService`. Unloading fires `Unloading`, stops the runner,
  deactivates it, cancels recordings it left open (with a warning in
  Output), then destroys it, which removes its toolbars.
- **The shell draws, the engine decides.** Nothing here draws UI. The
  editor walks `PluginHost::plugins()` → `plugin->toolbars()` →
  `buttons()` to fill the Plugins ribbon tab and calls `press()` on a click;
  plugin actions are listed the same way and run with `trigger()`.
  `ui_changed()` fires when any of that changes.
- **Activate** is host-wide: one plugin is active at a time, and the one it
  replaces gets `Deactivation`. An active plugin counts as a tool:
  `active_changed()` tells the editor to drop its own tool, and the editor
  calls `deactivate_active()` when the user picks one of its tools.
- **PluginMouse** (`plugin_mouse.*`) does no picking. The viewport works out
  the pointer, the ray and the part hit (skipping the active mouse's
  `target_filter()`), fills a `MouseState`, and calls
  `PluginHost::mouse_event`, which updates the active plugin's mouse and
  fires the event. It returns true when the plugin took the mouse
  exclusively (`Activate(true)`), and then the editor's tools ignore the
  event. The editor sends `Idle` once a frame when the pointer did not
  move.
- **Settings** (`settings.*`) are JSON-shaped values in
  `<state>/settings/<plugin id>.json`, written through a temporary file on
  every SetSetting. The JSON reader and writer are a few hundred lines of
  our own, so the engine needs no JSON library.
- **Selection** is shared by the editor and plugins: one ordered list of
  weak references, limited to instances inside the place. SelectionChanged
  fires only when the set really changed. Deleted instances disappear from
  `get()` at once; `prune()`, called once a frame, fires the event for them.
- **ChangeHistoryService** is a thin per-plugin view of the place's
  `History`: recordings carry the plugin's id as owner, so each plugin may
  have one open, and only it can finish it. SetWaypoint → `set_waypoint`,
  GetCanUndo → `can_undo`, TryBeginRecording → `try_begin_recording`.
- **Places**: `attach_place(game, history, selection)` restarts running
  plugins, as the reference editor runs plugins per place, so nothing a
  plugin holds points into an old place. Call
  `attach_place(nullptr, nullptr, nullptr)` before destroying a place's
  `History` or `Selection`; the host keeps pointers.

### Plugins on Luau (`engine/plugins/luau`)

A separate library (`goblocks_plugins_luau`) so the host above builds and
tests without Luau.

- **`LuauPluginRunner`** is the `PluginRunner` the editor uses. Each plugin
  gets its own `ScriptVM` over the open place's DataModel: plugins cannot
  see each other's globals, one plugin's endless loop times out alone, and
  unloading is just destroying the VM (its threads and connections go with
  it). It runs every enabled Script in the plugin (not LocalScripts or
  ModuleScripts). A script that fails before its first yield marks the
  plugin failed. The editor calls `step(now)` once a frame so `task.wait`
  works in edit mode.
- **`plugin_api.cpp`** installs the `plugin` global and the
  PluginToolbar, PluginToolbarButton and PluginAction objects: thin
  userdata over the C++ objects, with raw pointers, which is safe because
  a plugin's VM always dies before its Plugin. Events (Click, Triggered,
  Deactivation, Unloading) use `push_signal` from `engine/script/signals.hpp`.
  `typeof` gives "Instance" for these, as scripts expect; `ClassName` and
  `IsA` tell them apart. Settings convert between Luau tables and
  `SettingValue`: arrays (keys 1..n) or string-keyed tables only.
- **`services_api.cpp`** adds the Selection and ChangeHistoryService
  methods and events to those service classes with `add_class_methods` and
  `add_class_event`, only in plugin VMs: that is the Plugin Security check.
  The runner creates both services in the DataModel up front, with history
  off and Archivable off, so GetService never makes an undoable insert and
  place files never store them.
- `GetMouse` returns the PluginMouse userdata: Hit, Target, X, Y,
  ViewSize, UnitRay, Origin, TargetSurface, TargetFilter and Icon, and
  the button, wheel, move, idle and key events.
- **Not yet**: dock widgets (M6), plugin menus and drag (`StartDrag`,
  `DragEnter`). They raise "not supported by GoBlocks yet".

## Frame profiling (`engine/profile`)

One `Profiler` (`Profiler::get()`) records where each frame's time goes.
The editor's frame loop calls `begin_frame`/`end_frame`, and code marks
work with `GOBLOCKS_PROFILE_ZONE("Name")`, an RAII zone that ends at the
end of the scope. Zones nest, and each finished frame keeps its zones with
start, end and depth, so the Profiler panel can draw them as a timeline.

- **No dependencies.** Like `engine/core` it uses no other module, so any
  module may mark zones without pulling in the editor.
- **One thread.** The profiler belongs to the thread that first began a
  frame; zones from other threads are ignored rather than locked, because
  everything timed today runs on the main thread.
- **Bounded.** The last 300 frames are kept (`set_history`) and at most
  20,000 zones a frame; extra zones are counted as dropped, not stored.
  Zone names are interned, so a frame's record holds pointers, not strings.
- **Paused** keeps the history still for reading; frames still run but are
  not recorded.
- Script zones: `debug.profilebegin` / `debug.profileend` go through
  `ScriptVM::profile_begin` / `profile_end`, which count the scripts'
  open zones so a stray end cannot close an engine zone, and close what a
  script left open when the outermost resume ends. At most 4,096
  distinct zone names are kept (`docs/design/0007-script-profiler-zones.md`).

## Physics (`engine/physics`)

`PhysicsWorld` watches one Workspace the way History watches a place:
through ChildAdded and Changed, so nothing that edits parts reports to it.
Jolt is linked privately; no header outside this folder includes it.

| File | Job |
| --- | --- |
| `physics_world.hpp/.cpp` | The world: mirroring parts into bodies, the frame step, writing results back. |
| `jolt_glue.hpp` | Jolt's one-time setup, collision layers, the per-part contact rules and type conversions. |
| `body_builder.hpp/.cpp` | One assembly's Jolt shape, mass, centre of mass and inertia. |
| `limits.hpp` | The values the simulation accepts (finite, within a million studs, size and speed caps) and the checks that keep everything else out of Jolt. |
| `assemblies.hpp/.cpp` | Which parts are welded together, which is the root, where each sits relative to it. No Jolt. |
| `part_shapes.hpp/.cpp` | One part's Jolt collision shape from its class, Shape and Size. |
| `materials.hpp/.cpp` | Default density, friction and elasticity per Material; CustomPhysicalProperties; combining two surfaces. |
| `constraints.hpp/.cpp` | Joints that move (hinge, ball socket, rod, rope, spring, prismatic, rigid): one instance to Jolt constraints, the spring's force and the servos' speed. |

- **One assembly, one body.** Parts joined by an enabled Weld or
  WeldConstraint form an assembly (union-find over the joints). The root
  is Anchored first, then not Massless, then highest RootPriority, then
  largest. An assembly with any Anchored part is a static body.
- **Offsets come from the joints.** A Weld places Part1 at
  Part0 * C0 * C1⁻¹ (and snaps it there in run mode). A WeldConstraint keeps
  the offset its parts had: in edit mode that is wherever they are now, in
  run mode the offset when it became active.
- **Joints that move** (Constraint subclasses, design note 0013) never
  merge bodies. Each ties two bodies with Jolt constraints, built from its
  attachments' world places after regrouping (`process_moving_joints`).
  A body keeps the set of joints on it, and `destroy_body` drops them
  first, since Jolt holds bodies by pointer; they are remade on the new
  bodies. A spring is a force added by a Jolt step listener, or a soft
  Jolt constraint when it is too stiff for that; the same listener sets
  each servo's speed. NoCollisionConstraint pairs live in `ContactRules`
  and rebuild both parts' bodies when they change.
- **Mass is ours, not Jolt's.** Each part's mass is density × volume;
  Massless parts add nothing unless every part is massless. The world sums
  mass, centre of mass and inertia itself and hands them to Jolt, since
  Jolt assumes one density per body.
- **CanCollide and contact rules are per part**, but a welded assembly is
  one body, so each part's shape carries a small `Surface` record. A shape
  filter drops contacts with non-colliding parts, and friction and
  elasticity combine per touching pair (weighted average).
- **Touches and collision groups.** Each `Surface` also carries CanTouch,
  the part's collision group id and the part. `ContactRules` decides per
  pair whether to collide (both CanCollide, groups collide) and whether
  to report a touch (both CanTouch, and groups collide if
  TouchesUseCollisionGroups). A contact that only touches becomes a Jolt
  sensor contact. `TouchListener` counts contacts per pair of parts on
  Jolt's threads; after each frame `fire_touches` compares with the last
  frame and fires `touched` and `touch_ended` (so a rebuilt body fires
  nothing). Changing CanTouch, CollisionGroup or the group table rebuilds
  bodies. Bodies of more than one part turn off Jolt's manifold
  reduction, which would merge contacts of different parts into one
  named after a single part.
- **Edit and run modes.** Edit mode keeps bodies and the derived
  properties (Mass, CenterOfMass, CurrentPhysicalProperties, AssemblyMass,
  AssemblyCenterOfMass, AssemblyRootPart, joint Active) current but never
  simulates; moving a part moves only that part. Run mode simulates, and
  writing a part's CFrame moves its whole assembly.
- **Frame order** (`step(dt)`): PreSimulation → apply pending edits →
  fixed 240 Hz steps (at most 8 a frame) → write CFrames and velocities
  back → PostSimulation. PreAnimation runs before and Heartbeat after;
  the caller (`editor/play.cpp`, through the script runners) owns those. The write-back covers only
  what moves (CFrame, the two velocities, AssemblyCenterOfMass); what a
  rebuild fixes (Mass, AssemblyMass, AssemblyRootPart and the like) is
  written when the body is built, and again if something overwrites it.
- **Rebuilds are lazy and local.** A change marks the part (or joint)
  dirty; the next `sync()` or `step()` regroups only the parts it touches:
  the part, whatever shared its body, and whatever active joints link to
  those. Untouched bodies stay, so moving one part in a 20,000-part place
  rebuilds one body. Rebuilt bodies keep their velocity.
- **Bad values stay out of Jolt.** A part whose CFrame or Size is NaN,
  infinite or more than a million studs out has no body and stays frozen
  until its values are usable again. Non-finite velocities and Gravity
  are ignored, and large ones are capped (`limits.hpp`).
- **Sleep.** Jolt puts resting bodies to sleep (0.33 studs/s, the
  documented threshold). Every reason to wake an assembly and what rests
  on it (velocity or CFrame writes, a body built or removed) goes through
  `Impl::wake` and `Impl::wake_around`; a Gravity change wakes every
  unanchored body directly. `PhysicsWorld::wake`
  is the public entry point. The editor's View > Awake Parts outlines
  awake parts while playing. See `docs/design/0003-physics-sleep.md`.
- **Fast bodies are swept.** Every unanchored body uses Jolt's
  linear-cast motion quality (`create_body`). In a step where a body
  moves more than three quarters of its inner radius, Jolt sweeps its
  shape along the straight path and stops it at the first thing it hits,
  so a fast part meets a thin wall or floor instead of stepping over it.
  The bounce starts on the next step, so a fast part can be up to one
  step (1/240 s) late after a hit. Slower bodies step as before and cost
  the same. Rotation is not swept, so `spin_pieces` cuts each 1/240 s
  step into up to 16 smaller ones while a body's far end would turn
  further than the body is thick in one step (`kMaxSpinPieces`). That
  costs extra steps only while something spins that fast. A spin so fast
  that even 16 pieces move a tip more than the body's thickness can still
  pass a thin post, and in a dense pile-up at several hundred studs a
  second the solver can still push the odd part through a thin wall.
- **Handlers can edit during write-back.** Writes suppress only their own
  Changed echo. Anything a handler changes meanwhile (removing a part,
  anchoring another) is queued and applied at the next sync.
- **Known differences**: write-backs go through `Instance::set`, so
  Changed fires for simulation-driven CFrame changes (Roblox does not
  fire it for those); a quiet engine write in `engine/core` would fix it.
  For the same reason History would record simulated CFrames, so play
  mode must pause or detach History while it runs.
- **Unions collide by CollisionFidelity** (`part_shapes.cpp`): Box is a
  box of Size, Hull the hull of the solid, and Default and
  PreciseConvexDecomposition a compound of convex pieces from
  `geometry::Solid::convex_pieces`, which `OperationData` keeps per level.
  Mass comes from the pieces, so a cut-out weighs nothing. See
  `docs/design/0004-union-collision-fidelity.md`.

## The editor (`editor/`)

| File | Job |
| --- | --- |
| `editor.hpp` | The `Editor` class: all editor state in one place. |
| `editor.cpp` | Opens the window and GPU device, runs the frame loop, renders, builds the default panel layout. |
| `actions.cpp` | Every change to the place: new place, select, insert, delete, group, set a property on the selection, undo and redo. Panels call these; they do not change instances themselves. Each action ends with `checkpoint("Step name")`, which closes an undo step in the place's `History`. Property edits from the Properties panel close into a step when the user lets go of the widget. |
| `files.cpp` | File > New, Open, Save and Save As, and `goblocks FILE`. Uses the system file dialogs; reading and writing is `engine/formats`. A place replaces the open one (with a fresh undo history), a model is inserted as one undo step, and a Roblox import report goes to Output. `.gbp` saves fall back to `.gbpx` until binary lands in M4. |
| `modeling.cpp` | Model tab Union, Intersect, Negate and Separate (Ctrl+Shift+G, I, N, U). `engine/modeling` builds the new instances; this file swaps them in for the selection as one undo step each. |
| `clipboard.cpp` | Copy, Cut, Paste (Ctrl+Shift+V pastes into the selection), Duplicate, Ungroup and Select All. The clipboard is a list of clones held by the editor. |
| `context_menu.cpp` | The right-click menu (3D view and Explorer rows share `draw_object_menu_items`), Select Parent/Children, Zoom to, and the Insert Object picker (Ctrl+I). |
| `plugins.cpp` | The plugin host with its Luau runner (each plugin in its own VM, print and errors to Output, stepped every frame), the Selection service shared with plugins (kept in step with `selection_` once per frame; empty to plugins during Play), plugin toolbars on the Plugins tab (Click handlers run after drawing) and the Manage Plugins window. |
| `plugin_input.cpp` | The active plugin's mouse and keys in the viewport (picking through its TargetFilter, Up events to the plugin that got the Down), and how plugin tools and the editor's own tools take turns. |
| `toolbar.cpp` | Menu bar, ribbon tabs and buttons, command bar (runs Luau on the open place, or on the world shown during Play), status bar. |
| `explorer.cpp` | Explorer panel: the instance tree, search, Shift-click ranges, drag the selection to reparent, open to a selected row. |
| `properties.cpp` | Properties panel: one widget per value type, grouped by category. With several objects selected, the shared properties, edited on all at once. |
| `settings_dialog.cpp` | The Settings window (File > Settings, Alt+S): page list, search, categories of rows, Reset all. Also writes `settings.ini` after a change. The store itself (definitions, limits, file format) is `editor/settings`; design note 0028. |
| `avatar.cpp` | Avatar Settings window: the place's player character (`StarterPlayer.CharacterRig`: Blocky, Jointed or Custom) and the custom rig, a Model named StarterCharacter in StarterPlayer. |
| `toolbox.cpp` | Toolbox panel: parts, materials and My Models (saved `.gbm` files); local only, no online store. |
| `output.cpp` | Output panel: the log with filters. |
| `profiler.cpp` | Profiler panel (View > Profiler, Ctrl+Alt+F6): a frame-time graph of recent frames (click a bar to inspect it), a timeline of that frame's zones, and per-zone totals. Data comes from `engine/profile`. |
| `play.cpp` | Play, Pause and Stop (also F5 and Shift+F5). Play copies the place with `Instance::clone` (references inside it move to the copies) into the server world, which runs `engine/physics` and the server's scripts; `engine/replication` makes the client world from it, which runs the LocalScripts and is shown as `game_` (the "Current: Client/Server" button switches; note 0010). Stop throws both worlds away, so nothing done while playing reaches the place being edited. Undo and redo are off while playing; Save writes the edit place, and opening or starting a place stops play. |
| `hotbar.cpp` | The tool hotbar in Play: nine slots along the bottom of the view, keys 1 to 9 and clicks equip, a left click in the view activates the held tool (`engine/backpack`). |
| `viewport.cpp` | The Viewport panel: shows the renderer's texture, turns mouse and keys into camera moves, clicks into selection, and records the 3D pass each frame. |
| `transform_tools.cpp` | Connects `editor/tools` to the editor: fills a `ToolFrame` from Dear ImGui input, applies a requested selection, draws the overlay. Called first in `viewport_input`, so a tool that takes the mouse blocks camera drags and clicks. |
| `script_editor.cpp`, `code_view.cpp` | Script tabs: double-click a script in the Explorer to edit its Source in a tab beside the 3D view, with line numbers, colours, error and type-error underlines, completions that know types, and the type under the mouse (`engine/codeedit` does the text work; note 0021). Typing writes Source at once, so Save and Play see it; everything typed while a tab has the keyboard is one undo step. Read-only during Play. |
| `self_test.cpp` | `goblocks --editor-test`: opens the real editor offscreen, draws frames, runs the main actions and checks every panel drew. CTest runs it as `editor_headless`; CI runs it on software Vulkan (lavapipe) and fails if it cannot start. |
| `style.hpp/.cpp` | Colours, theme and shared UI helpers. Change the look here. |
| `icons.hpp/.cpp` | Loads `icons.map`, rasterises Lucide SVGs with NanoSVG and uploads them as GPU textures. |
| `paths.hpp` | Where bundled data (`share/goblocks` or the source tree's `assets/`) and user settings (the layout file) live. |

Each frame: SDL events → Dear ImGui new frame → play step (while playing:
physics, server scripts, replication to the client, remotes to the
client, client scripts, remotes to the server) → bars → dock space →
panels (the Viewport reads the scene and sizes the 3D texture) → the 3D
pass into that texture → the UI pass into the swapchain. Panels read the place directly and call
actions to change it.

## The transform tools (`editor/tools`)

The Select, Move, Scale, Rotate and Transform tools (Transform shows the Move arrows and the Rotate rings together, and follows the Move/Rotate axis rule below), built as plain C++ so tests can
drive them with a scripted pointer (`tests/test_tools.cpp`).

| File | Job |
| --- | --- |
| `transform.*` | CFrame axes, turning about an axis, `snap`, ray-to-line and ray-to-plane. |
| `targets.*` | Which BaseParts a selection moves (a Model stands for its parts), the primary part, and the box the handles sit around. |
| `handles.*` | Lays out the handles (six arrows, six balls or three rings), hit tests the pointer, and lists them as flat `Overlay` shapes in screen pixels. |
| `drag.*` | One drag: remembers each part's start, and each frame recomputes CFrame and Size from the start, so snapping is exact. |
| `tool_controller.*` | Per frame: hover, press, drag, release, cancel; wraps each drag in a History recording. |
| `overlay_imgui.*` | Draws an `Overlay` with Dear ImGui. Compiled into the editor, not `goblocks_tools`. |

- **Handles are a 2D overlay**, not meshes in the renderer: they always
  show through parts (as in Studio), they keep the same size on screen,
  and the renderer needs no tool code. Colours: X red, Y green, Z blue,
  yellow when hovered.
- **Snapping** applies to the change, not the absolute value: Move and
  Scale in multiples of the ribbon's stud step, Rotate in multiples of its
  angle. Unticking a snap box drags freely. With snapping on, Scale never
  shrinks a part below one step.
- **Axes**: Move and Rotate follow the world axes, or the primary part's
  with Local (Ctrl+L, the World/Local button). Scale always follows the
  primary part's own axes. The primary part is the last selected part,
  or the PrimaryPart (else first part) of the last selected Model.
- **Scale modifiers**: Ctrl scales both sides about the centre, Shift
  scales all three axes together. Balls always scale evenly and a
  Cylinder's Y and Z change together. With several parts selected, parts
  lined up with the box are resized and the rest only move.
- **Select tool**: pressing a part and moving the pointer a few pixels
  drags it along the surface under the pointer (resting on or against
  other parts, slopes and round surfaces included, see design notes 0024
  and 0011), or over the horizontal plane through
  the grabbed point over empty space, snapped to the stud step. Dragging an unselected part selects it first; locked
  parts cannot be grabbed. A press without movement stays a click.
- **Undo**: each drag is one History recording, committed on release
  ("Move", "Scale", "Rotate", "Drag"). Escape or a right click mid-drag
  cancels it and puts everything back; a drag that ends where it started
  leaves no step. A recording, unlike waypoints, cannot be split by the
  editor's end-of-frame checkpoint.

## The renderer (`engine/render`)

| File | Job |
| --- | --- |
| `scene.hpp/.cpp` | The only file that reads instances. Turns Workspace into `PartDraw` lists (opaque and transparent; unions and other operations carry their own mesh from `modeling::mesh_for`, cached in `MeshCache` until they change, with simpler meshes for far-away unions by RenderFidelity; NegateOperations are see-through red; Jointed body parts carry their skin and their bones' current moves, `read_skin_pose`), finds the grid plane (top of the part named Baseplate), reads Lighting with its Sky and Atmosphere children (`read_lighting`: the sun and moon from `engine/core/lighting.hpp`, fog, exposure; design note 0034), and does click picking (`pick_part`: a ray against each part's real shape, see design note 0011) and focus bounds. Also the size rule for round shapes (`part_render_size`). |
| `render_scene.hpp/.cpp` | `RenderScene`: the Workspace's parts kept between frames. It follows the tree through ChildAdded, ChildRemoved and Changed and re-reads only the parts that changed (with `read_part` from `scene.cpp`). Parts are filed in `SpatialGrid`, a hash map of 64-stud cells, and `cull` tests whole cells against the camera frustum (`frustum.hpp`) and only tests single parts in cells across the edge. Skinned parts are re-posed every `update()`, since their bones are other parts. The editor draws the culled list and clicks against the full list. |
| `frustum.hpp` | The six view planes from a view-projection matrix, and the box-against-frustum test. |
| `particles.hpp/.cpp` | `ParticleSystem`: ParticleEmitter particles, spawned, moved and aged on the CPU from plain `EmitterDraw` settings (read by `read_emitter` in `scene.cpp`; `RenderScene::emitters()` lists them each update), and turned into camera-facing quads sorted back to front. The renderer draws the quads after the transparent parts with `particle.vert/.frag`. Design note 0020. |
| `shadows.hpp/.cpp` | Fits the sun's orthographic shadow view around the camera's view out to 250 studs, snapped to texels. The editor culls the render scene against it to get the casters (opaque parts with CastShadow on); the renderer draws them into a depth map and `part.frag` reads it with hardware comparison. Lighting.GlobalShadows turns it off. |
| `materials.hpp/.cpp` | One row per `Enum.Material`: which procedural pattern, its scale, contrast, roughness, highlight and glow. |
| `textures.hpp/.cpp` | `SurfaceTextures`: MaterialVariant image maps in one texture array, a 512-texel layer per image, loaded the first time a part names it; part instances carry the layer numbers (design note 0035). |
| `camera.hpp/.cpp` | The Studio-style editor camera: WASD/QE, right-drag look, middle-drag pan, wheel zoom to the pointer, F focus, `,` `.` orbit. |
| `render_math.hpp` | The few vector and matrix helpers the above need. |
| `renderer.hpp/.cpp` | SDL GPU code: pipelines, the five shape meshes (from `engine/geometry`'s `make_part_mesh` at size 1, scaled per part in the shader), one instanced draw per shape, one instanced draw per union mesh (copies of a union share one mesh, uploaded once and kept while it is used), skinned parts (Jointed bodies) through their own pipelines, one instanced draw per skin, with each frame's bone moves in a storage buffer (design note 0023), transparent parts back to front into a half-float scene image (distance in alpha), a depth-only shadow pass before the main pass, 4x MSAA when available; then the post effects into the 8-bit picture and the interface (`engine/gui`) over it. |
| `post_effects.hpp/.cpp` | The post-effect passes (design note 0034): bloom and blur through chains of half-size images, depth of field, sun rays, then ColorCorrection after bloom. Public only because `renderer.hpp` holds it. |
| `shaders/` | GLSL: `part.*` (patterns, lighting and shadow lookup), `shadow.*` (depth only, for the shadow map), `skinned.vert` and `skinned_shadow.vert` (the same, with each vertex first bent by its bones in `skin.glsl`), `gui.*` (the interface's rectangles, clipped per rectangle), `sky.*` (the sky dome with sun, moon and stars), `post_down.frag`, `post_up.frag`, `sun_rays.frag` and `composite.frag` (the post effects, run by `post_effects.cpp`), `grid.*`, and `common.glsl` (noise, the sky model and the air: fog and Atmosphere). Compiled to SPIR-V headers by `cmake/Shaders.cmake`. |

Conventions: studs, Y up, right-handed; cameras look down their own -Z.
The camera's depth is reversed (near plane at 1, far plane at 0), which
keeps far surfaces from flickering through each other
(`docs/design/0012-reversed-depth.md`); the shadow map's depth is not.
`CFrame.rot` is row-major (R00 R01 R02 R10 …) with columns right, up and
back, Roblox's component order. Colours are sRGB in properties and lit in
linear space in the shaders. All material art is procedural and original;
there are no texture files.

The editor reads parts through `RenderScene`, so a part is only re-read
when one of its properties changes; `collect_parts` (read everything now)
remains for tests and one-off reads. The grid is for drawing only and does
not look at CanQuery or CanTouch, so queries and drawing stay independent.

## Character rigs (`engine/characters`)

`build_rig(RigPreset::Blocky or Jointed)` returns a detached Model named
`Rig`: body parts, `Motor6D` joints, accessory and rig attachments and a
`Humanoid`, standing on y = 0 and facing -Z. The bodies are original;
only the names and the joint hierarchy match Roblox rigs, so scripts
written for R6 and R15 find what they look for (`Humanoid.RigType` reports
R6 for Blocky and R15 for Jointed; the editor never shows those names).
The rigs are tables in `rig_presets.cpp`; each joint is given as a pivot
and C0/C1 are worked out from it.

Jointed bodies bend smoothly at their joints (mesh deformation). Each
Jointed body part keeps a `BodySkin` in its engine-data slot: its own
mesh, with vertices near a joint weighted between the two parts of that
joint. `deform(skin, part, rig)` returns the mesh bent to the parts'
current CFrames (linear blend skinning with the parts as bones), and
`bone_moves` gives the per-bone moves it blends. The renderer sends those
moves to the GPU and bends the skins there (`docs/design/0023-skinned-mesh-rendering.md`).
Files do not store skins yet. Design: `docs/design/0005-rig-presets.md`.

Humanoid states, health and death (`humanoid_state.hpp`): `update_state`
runs once per Play step per Humanoid. It clamps Health, moves the
Humanoid to `next_state` (a plain function of its properties and a
`StateInputs` struct the caller fills from physics: on floor, vertical and
horizontal speed), and on death breaks the body's joints. The state is
kept in engine-only Humanoid properties (`State`, `DisabledStates`,
`RunSpeed`) that scripts cannot read, so the client world gets it through
the replicator; `engine/script/humanoid_api.cpp` turns their changes into
`StateChanged`, `Died`, `Running` and the other events. `Respawner`
(`respawn.hpp`) gives a dead player a new character after
`Players.RespawnTime`, through a spawn callback. Design:
`docs/design/0033-humanoid-states.md`.
The default character in Play lives here too. When Play starts, the editor
calls `spawn_character` for the joined player (in the server world, before
the client world is copied from it). Each step, before physics runs,
`step_humanoids` sets every character's root part velocity from its
Humanoid (`MoveDirection`, `WalkSpeed`, `Jump`) and keeps it upright; physics
does the colliding. The camera maths is `FollowCamera`; the viewport applies
it when `Camera.CameraType` is Custom with a Humanoid subject, and turns
WASD and Space into the Humanoid's `MoveDirection` and `Jump`. Design:
`docs/design/0015-default-character.md`.

## Animation (`engine/animation`)

Scripts call `Animator:LoadAnimation(animation)`; the Animation's
`AnimationId` names a local model file holding a KeyframeSequence, read
once into a `Clip`. Each played frame, between RunService's PreAnimation
and PreSimulation, every Animator advances its tracks and blends them per
joint (highest priority first, by weight within a priority) into each
`Motor6D.Transform`. On the server, physics moves the parts: when it writes
a body's parts back it applies `C0 * Transform * inverse(C1)` along the
joints. The client world has no physics, so `pose_parts` moves them there.
Design: `docs/design/0031-animation-playback.md`.

## The on-screen interface (`engine/gui`)

`build_gui(root, screen_size)` lays out every enabled `ScreenGui` under a
`StarterGui` or `PlayerGui` into a `GuiDrawList`: filled rectangles in GUI
pixels, back to front, each with the clip rectangle it must stay inside.
It places each `GuiObject` from `Position`, `Size`, `AnchorPoint` and
`SizeConstraint`, grows it for `AutomaticSize`, then applies
`UISizeConstraint` and `UIAspectRatioConstraint`;
a `UIListLayout` or `UIGridLayout` then moves its siblings into a list or
grid. It applies `UIPadding`, `ClipsDescendants` and
`ScrollingFrame` canvases and bars, and orders by `ZIndexBehavior`. It
reads instances and writes nothing. The renderer draws the list last, in
one instanced draw (`shaders/gui.*`, clipping in the fragment shader); the
editor's viewport shows `StarterGui` while editing and the player's
`PlayerGui` in Play. Text (`text.hpp`) uses stb_truetype and the built-in
Source Sans 3 font, rasterised into a glyph atlas the renderer samples.
Images (`images.hpp`) load once from local files with stb_image and are
uploaded once as their own textures. `UICorner` and `UIStroke` are drawn
by the shader from a radius and band width on each quad. While playing,
`write_absolute` fills in the read-only `Absolute*`, `TextBounds` and
`TextFits` properties (and each layout's `AbsoluteContentSize`), and the
mouse wheel scrolls ScrollingFrames (`scroll_at`). Button and text input
come next. `build_world_gui` lays out `BillboardGui`s and `SurfaceGui`s
on canvases of their own and says where each goes in the world; the
renderer draws them with the same shader through a matrix, after the
scene. Design: `docs/design/0025-gui-objects.md`, layouts
`docs/design/0014-gui-layouts.md`, world interfaces
`docs/design/0032-world-gui.md`.

## Sound (`engine/sound`)

A `SoundWorld` plays the Sounds of one world during Play. Each step it
walks `Workspace`, `SoundService` and `Players`, loads a Sound's file the
first time its `SoundId` names a local one (`IsLoaded`, `TimeLength`,
the `Loaded` event), and for a playing Sound moves `TimePosition` on by
`dt * PlaybackSpeed`, looping (`DidLoop`) or stopping and rewinding it at
the end (`Ended`). The editor runs two: the server's, silent, so server
scripts get `Ended`; and the client's, which also plays through the sound
card with miniaudio (`audio_output.cpp`, the only file that includes it).
`TimePosition` is the truth; the speakers are moved back to it when they
drift more than 0.1 s. A Sound inside a `BasePart` or `Attachment` is
heard from there: its volume falls with distance from the view camera by
`RollOffMode` (`rolloff.hpp`) and it is panned left or right. Others play
at the same volume everywhere. Script methods and events (`Play`,
`Ended`...) are in `engine/script/sound_api.cpp`; the editor passes
`SoundWorld::step`'s events to it. Nothing plays while editing. Design:
`docs/design/0026-sound.md`.

## Player input (`engine/input`)

While playing, the editor (`editor/play_input.cpp`) turns the keys and
mouse over the 3D view, and SDL gamepads, into `Enum.KeyCode` and
`Enum.UserInputType` numbers and reports them to the client world's
`InputHost`. The host keeps what is held, updates one reused `InputObject`
per key, button or stick, calls the ContextActionService actions bound to
that input (highest priority first, until one does not pass), recomputes
the Input Action System's InputActions under each enabled InputContext,
then fires UserInputService's InputBegan, InputChanged or InputEnded. The server
world has a host too, never fed, so its scripts can call the methods.
Keys reach scripts only while the 3D view has focus and no text field is
being typed in. Design: `docs/design/0029-player-input.md` and
`docs/design/0030-input-action-system.md`.

## Tools (`engine/backpack`)

A `Tool` waits in the player's `Backpack`. `equip_tool` moves it into the
character, welds its `Handle` to the part with a `RightGripAttachment`
(the hand) using the tool's `Grip`, and puts away the tool held before.
`ToolHost`, one per script world, gives scripts `Humanoid:EquipTool`,
`Humanoid:UnequipTools`, `Tool:Activate` and the events `Equipped` and
`Unequipped` (fired whenever the tool's parent becomes or stops being a
character) and `Activated` and `Deactivated`. `Hotbar` keeps the player's
tools in nine slots in the order they arrived; `editor/hotbar.cpp` draws it
in Play, equips from the number keys or a click on a slot (in the server
world, which replicates), and turns a left click in the view into
`Activated` and `Deactivated` in both worlds. Design:
`docs/design/0017-tools-and-hotbar.md`.

## Where to make common changes

| I want to… | Change |
| --- | --- |
| Add a class, property or enum | `api/*.gbapi`, then rebuild |
| Read a Roblox property saved under another name | a row in `kAliases` in `engine/formats/roblox_xml.cpp` |
| Change how a value is written in files | `engine/formats/value_text.cpp` and `docs/file-format.md`; bump the format version only if old readers would misread it |
| Add optional data to native files | a new feature name in `kKnownFeatures` (`native_xml.cpp`) and the spec |
| Add or change an editor setting | `editor/settings/settings.cpp` (the list), then read it with `settings_.number(id)` where it takes effect |
| Add a ribbon button | `toolbar.cpp` (`draw_ribbon`) and an icon line in `assets/icons/icons.map` |
| Add a panel | a new `editor/<panel>.cpp`, a `draw_<panel>` method in `editor.hpp`, a call in `Editor::frame`, a dock slot in `default_layout`, and the file in `CMakeLists.txt` |
| Change colours or spacing | `editor/style.hpp` and `style.cpp` |
| Change what Enter, Tab or Backspace do in a script | `engine/codeedit/text_buffer.cpp` |
| Change script colours, errors or suggestions | `colour_of` in `editor/code_view.cpp`; `engine/codeedit/luau_assist.cpp` for what gets which kind |
| Teach the script editor a new method or event | `assets/luau/members.d.luau` |
| Add a script data type | a `types/<name>.cpp` with `register_<name>`, a tag in `engine/script/tags.hpp`, a call in `types/register.cpp`, the file in `CMakeLists.txt`, and a test in `tests/luau/` |
| Add an Instance method | a function and a table entry in `engine/script/instance_api.cpp` (`kInstanceMethods`, or a new table registered under its class name) |
| Give scripts an event from another module | `push_signal(L, "Name", signal, owner)` from `engine/script/signals.hpp`; for an event on a class, `add_class_event` (methods: `add_class_methods`) from `bindings.hpp` |
| Add a script global | `engine/script/globals.cpp`, and its line in `api/globals.gbapi` |
| Change how a part shape looks | `engine/geometry/primitives.cpp` (and the rules in `primitives.hpp`, which the renderer follows) |
| Change what a union inherits or where it sits | `engine/modeling/solid_modeling.cpp` (`kCarriedOver`, `make_operation`) |
| Change when far unions get simpler meshes (RenderFidelity) | `detail_for` and `detail_tolerance` in `engine/render/scene.cpp`; see `docs/design/0001-render-fidelity.md` |
| Change how a material looks | its row in `engine/render/materials.cpp`; a new pattern also needs a branch in `shaders/part.frag` |
| Draw a new part class | `shape_of` in `engine/render/scene.cpp` (and a mesh in `engine/geometry/primitives.cpp` if it is a new shape) |
| Change how a tool's handles look or how big they are | `editor/tools/handles.cpp` (the sizes and colours at the top) |
| Change what a drag does | `editor/tools/drag.cpp` |
| Change camera controls | `engine/render/camera.cpp` for the movement, `editor/viewport.cpp` for which keys and buttons |
| Make an editor action undoable | nothing to record by hand: change the instances, then call `history.set_waypoint("Action name")` |
| Time a piece of work in the Profiler panel | `GOBLOCKS_PROFILE_ZONE("Name");` at the top of the scope (`engine/profile/profiler.hpp`, and `engine/profile` in the module's `uses` line) |
| Show plugin toolbars or actions differently | the editor's ribbon code, reading `PluginHost::plugins()`; nothing in `engine/plugins` |
| Support a new plugin file type | register a `ModelLoader` for its extension with `PluginHost::set_model_loader` |
| Change a character body's sizes, colours or joints | the tables at the top of `engine/characters/rig_presets.cpp` |
| Change how parts collide or weigh | `engine/physics/part_shapes.cpp` (shapes) or `materials.cpp` (densities, friction) |
| Add a third-party library | `cmake/Dependencies.cmake` (pinned tag or commit; engine libraries get their own file, like `cmake/Jolt.cmake`) and its licence in `THIRD_PARTY_NOTICES.md` |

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

Later milestones add folders here as they land: play mode (M3, on top of
`engine/script`; physics is already in `engine/physics`) and the Luau side
of plugins (M5). Each gets its own folder under `engine/`, a block in `modules.txt`, a
`README.md` and a line in the module map above. Solid modelling (M4) is in `engine/geometry` and
`engine/modeling`; the Model tab buttons that call it are still to be
added in `editor/actions.cpp`.
