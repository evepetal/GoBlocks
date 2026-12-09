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
| `types/` | One file per data type (`vector3.cpp`, `cframe.cpp`, ...), registered by `types/register.cpp`. |
| `luau_util.hpp/.cpp` | Helpers every binding uses: typed userdata, metatables, turning C++ errors into Luau errors. |
| `tags.hpp` | One userdata tag per engine type, so a type check is one integer compare. |

## Rules

- Uses `engine/core` and Luau (`modules.txt`).
- One thread only: a `ScriptVM` lives on the engine's main loop. The
  editor creates one when Play starts and drops it when Play stops, so no
  script state leaks into editing.
- Tests: `tests/test_script.cpp`, which runs the Luau files in `tests/luau/`.
- More: `ARCHITECTURE.md` under "Scripting".
