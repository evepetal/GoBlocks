# engine/script: Luau scripting

Runs Scripts and ModuleScripts in a sandboxed Luau VM during Play, with the
task scheduler, the instance API, the globals and the data types
(Vector3, CFrame, Color3 and the rest).

| File | What it holds |
| --- | --- |
| `script_vm.hpp/.cpp` | `ScriptVM`: one Luau VM for one place. Sandbox, memory and time limits, starting scripts. Start here. |
| `scheduler.hpp/.cpp` | When each suspended thread runs again: `task.spawn`, `defer`, `delay`, `wait`, and the old `wait`/`spawn`/`delay`. |
| `bindings.hpp` | Everything scripts can see is registered through the functions declared here, each in the file named after it. |
| `instance_api.cpp` | Instances as scripts see them: properties, methods, events. |
| `globals.cpp`, `enums.cpp`, `values.cpp` | Script globals, `Enum`, and turning engine values into Luau values and back. |
| `types/` | One file per data type (`vector3.cpp`, `cframe.cpp`, ...), registered by `types/register.cpp`. A new file goes on the `GOBLOCKS_SCRIPT_TYPE_SOURCES` list in the root CMakeLists.txt, which also keeps these files out of unity batches. |
| `pack.hpp/.cpp` | Luau values in and out of `codec::Packed`, with the rules for remote arguments and data stores. |
| `remotes.hpp/.cpp` | RemoteEvent and UnreliableRemoteEvent: Fire calls go to the VM's remote sink, and `deliver_remote` fires OnServerEvent or OnClientEvent. Events that arrive before anything connects wait for the first handler. |
| `datastore_api.cpp` | `DataStoreService` and `DataStore` methods, saving through `engine/datastore`. |
| `luau_util.hpp/.cpp` | Helpers every binding uses: typed userdata, metatables, turning C++ errors into Luau errors. |
| `tags.hpp` | One userdata tag per engine type, so a type check is one integer compare. |

## Rules

- Its interface is `script_vm.hpp`, `scheduler.hpp` and `script_runner.hpp`, plus the
  headers plugins need to expose their own objects to Luau the same way
  scripts see them: `bindings.hpp`, `luau_util.hpp`, `signals.hpp`,
  `tags.hpp`, `types/types.hpp`, `pack.hpp` and `remotes.hpp` for Play's remote bus. These are the only headers other modules may include (the
  `public` line in `modules.txt`). Everything else here is private.
- Uses `engine/core`, `engine/profile` (script zones from `debug.profilebegin`), `engine/codec` (packed values), `engine/datastore` (data store files) and Luau (`modules.txt`).
- One thread only: a `ScriptVM` lives on the engine's main loop. The
  editor creates one when Play starts and drops it when Play stops, so no
  script state leaks into editing.
- Tests: `tests/test_script.cpp`, which runs the Luau files in `tests/luau/`.
- More: `ARCHITECTURE.md` under "Scripting".
