# Contract tests

A contract test pins down one promise that a module makes to the modules
that use it, using only public headers (the `public` lines in
`modules.txt`; `tools/modules.py check` enforces this). Unit tests next to
each module check how it works inside. Contract tests check what other
modules rely on, so that two people, or two threads, changing modules in
parallel cannot break each other without a test going red.

Each test is listed under every module on both sides of its contract in
`modules.txt`, so a pull request that changes either side runs it.

| Test | The promise |
| --- | --- |
| `test_contract_files.cpp` | `engine/formats` saves and reopens every saved property of every class in the database, so adding a class or property to `api/*.gbapi` can never silently lose data. |
| `test_contract_undo.cpp` | `engine/history` records every change made through `engine/core`, property, attribute, reparent, insert and delete, without the caller reporting it, so editor tools, scripts and plugins are undoable by default. |
| `test_contract_shapes.cpp` | `engine/modeling` gives a valid mesh for every part shape and for the result of a union, which is what the renderer and physics draw and collide with. |

To add one: write `tests/contracts/test_contract_<name>.cpp` using only
public headers, add it to `CMakeLists.txt` like the others, list
`contract_<name>` on the `tests` line of each module involved, and add a
row here.
