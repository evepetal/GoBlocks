# engine/datastore: data stores in local files

Where DataStoreService keeps values: one readable JSON file per key, at
`<place>.gbdata/<store>/<scope>/<key>.json` beside the place file. Nothing
here reaches a network. Design: `docs/design/0009-local-data-stores.md`.

| File | What it holds |
| --- | --- |
| `local_store.hpp/.cpp` | `LocalStore`: read, write and remove one key's JSON text, file names, the Play overlay. Start here. |

The Luau side (DataStoreService methods, turning values into JSON) is in
`engine/script/datastore_api.cpp`.

## Rules

- Its interface is `local_store.hpp` (the `public` line in `modules.txt`).
- Uses nothing but the C++ standard library. It stores JSON text and never
  parses it.
- A file write goes to `<key>.json.tmp`, then is renamed over `<key>.json`,
  so a crash leaves the old value or the new one.
- While playing, writes go to an overlay in memory, dropped on Stop.
- One thread only, like the script VM that uses it.
- Tests: `tests/test_datastore.cpp` (files and overlay) and
  `test_data_stores` in `tests/test_script.cpp` (the script methods).
