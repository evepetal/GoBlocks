# 0009: Local data stores

- **Status:** Done
- **Module:** `engine/datastore`, with the Luau side in `engine/script`
- **Pull request:** the one that adds this note

## What and why

Scripts save player data with DataStoreService. GoBlocks has no online
services, so it keeps data stores in files on this computer, beside the
place (plan, "Local data stores and remotes"). Saves made while playing go
to a throwaway copy, so testing never changes the saved data (the maintainer,
2026-12-09). Behaviour follows the Creator Hub pages for DataStoreService,
GlobalDataStore and "Error codes and limits".

## How it fits

- **Uses:** `engine/datastore` uses only the C++ standard library. The
  bindings in `engine/script` use it with `engine/codec` (JSON) and
  `pack.hpp` (Luau values).
- **Used by:** `engine/script` (`datastore_api.cpp`) and the editor, which
  makes a store for each Play.
- **Public interface:** `engine/datastore/local_store.hpp` (`LocalStore`,
  `Address`) and `ScriptVM::set_data_stores`.

## How it works

- `LocalStore` reads, writes and removes the JSON text of one key. The
  file is `<place>.gbdata/<store>/<scope>/<key>.json`. Names are escaped
  so every file system takes them: `a-z`, `0-9`, `_` and `-` stay, and every
  other byte becomes `%XX`. Capitals are escaped too, because Windows and
  macOS see `Key` and `key` as one file. Windows device names such as `con`
  get their first letter escaped.
- A file write goes to `<key>.json.tmp`, which is then renamed over the
  old file. A crash leaves the old value or the new one.
- `Writes::ToOverlay` keeps writes and removes in a map in memory. Reads
  look there first, then at the files. Play uses this mode, and the overlay
  is dropped with the VM on Stop. A place that was never saved has no
  folder, so everything stays in memory.
- `datastore_api.cpp` adds `GetDataStore` to DataStoreService and
  `GetAsync`, `SetAsync`, `UpdateAsync`, `IncrementAsync` and `RemoveAsync`
  to GlobalDataStore. Values are packed with `PackRules::DataStore`,
  written with `codec::to_json`, and read back with `codec::from_json` and
  `push_packed`. The JSON text is limited to 4,194,304 bytes (error 105),
  and keys, names and scopes to 1 to 50 bytes (errors 101 and 102).
- `GetDataStore` returns one DataStore instance per name and scope, as the
  reference engine does. A registry table maps each instance to its name
  and scope.
- Each method does its work at once, then yields until the next scheduler
  step, because the reference engine's methods yield and scripts can rely
  on other threads running in between. Where a thread cannot yield, such as
  inside an UpdateAsync callback, the method returns at once.
- The UpdateAsync callback runs through `lua_call`, so a callback that
  yields gets Luau's C-call boundary error. The docs say the callback
  cannot yield. Returning nil cancels the write.
- The first save in a VM prints a note that values saved while playing are
  discarded on Stop.

## Choices made

- **A module of its own instead of a file in engine/script.** The file and
  overlay rules can be tested without Luau, and the editor needs to make
  the store.
- **The store holds JSON text, not packed values.** It stays a small file
  store. The script side owns the value rules.
- **Escaped file names instead of hashed ones.** Escaped names stay
  readable in a file browser, which fits the readable-files goal.
- **Work first, then yield.** Doing the file work after the yield would
  need the arguments kept across it. Nothing a script can see depends on
  the order.
- **The overlay lives in memory.** A temporary folder would need cleaning
  up after a crash, and Play data is small.

## How it is tested

- `tests/test_datastore.cpp`: file names, the place folder, writes, reads
  and removes on disk, no `.tmp` left behind, scopes kept apart, the
  overlay leaving files untouched, and the unsaved-place case.
- `test_data_stores` in `tests/test_script.cpp`: every method, the yield
  (a deferred thread runs before the call returns), the error messages,
  the 4 MB limit, a yielding UpdateAsync callback, the first-save note, a
  file written to disk, and a VM with no store.

## Open questions

These are unverified or left for later:
- The second result of GetAsync, UpdateAsync and RemoveAsync
  (DataStoreKeyInfo) is nil, and SetAsync returns nil instead of a version
  id. Both wait until versions are kept.
- DataStoreOptions, GetGlobalDataStore, OnUpdate, the version and listing
  methods, and OrderedDataStore are not built yet.
- The user id and metadata arguments are accepted and not saved.
- Unverified: whether the reference engine's error text has the
  "101: " number prefix, and the exact 105 text ("4MB" here).
- Our wording: the errors for empty or long store names and scopes, and
  IncrementAsync on a value that is not a number.
- IncrementAsync cuts a fractional delta toward zero. The docs only say
  that it is an integer.
- UpdateAsync returns nil when the callback cancels. Unverified.
- The docs say data store strings must be valid UTF-8. GoBlocks does not
  check this yet.
- The reference engine's 4-second read cache is not copied. Local reads
  are cheap, and nothing else writes to the store.
