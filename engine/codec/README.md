# engine/codec: values leaving a script

The plain C++ form of a value that leaves a script: a RemoteEvent's
arguments, or what a data store saves. It has no Luau in it, so the remote
bus and the data store backend can queue, copy and save values without a
script VM. Design: `docs/design/0008-value-codec.md`.

| File | What it holds |
| --- | --- |
| `packed.hpp` | `Packed` and `PackedTable`: the value tree. Start here. |
| `json.hpp/.cpp` | `to_json` and `from_json`: the text form data stores save. |

Turning Luau values into `Packed` and back, with the rules of each
destination, is in `engine/script/pack.hpp`, because it needs Luau.

## Rules

- Its interface is `packed.hpp` and `json.hpp` (the `public` line in `modules.txt`).
- Uses `engine/core` only, for the engine `Value` that datatypes ride in.
- Tests: `tests/test_codec.cpp`.
