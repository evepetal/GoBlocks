# 0008: One value codec for remote arguments and data stores

- **Status:** Done
- **Module:** new `engine/codec`, plus `engine/script/pack.hpp`
- **Pull request:** the one that adds this note

## What and why

RemoteEvent arguments and DataStore values both leave a script and come
back as fresh Luau values somewhere else. Both need the same machinery:
copying tables, finding cycles, and choosing which keys survive. The plan
has one codec for both, so one test suite covers both, built before data
stores and remotes.

The rules come from three sources:
- Remote rules were observed in Studio with probe 07, recorded in
  `research/datastores-remotes.md`, "Argument rules".
- Data store rules come from the Creator Hub's
  [error codes and limits](https://create.roblox.com/docs/cloud-services/data-stores/error-codes-and-limits)
  page. It says a value is stored as JSON from HttpService:JSONEncode,
  error 104 reads "Can't store X in DataStore", and the limit is
  4,194,304 characters per key, with 50 for names, keys and scopes.
- The JSON rules come from the
  [JSONEncode reference](https://create.roblox.com/docs/reference/engine/classes/HttpService#JSONEncode):
  string or number keys, an array part wins over string keys, `{}`
  becomes `[]`, cycles are an error, and inf and nan are allowed.

This confirms the rules that the research had marked UNVERIFIED for data
stores. The page that would not load then
(`cloud-services/data-stores/limits`) is now
`error-codes-and-limits`, read from the creator-docs repository.

## How it fits

- **Uses:** `engine/codec` uses `engine/core` only, for the engine
  `Value` that datatypes ride in. `engine/script` gains
  `uses engine/codec`.
- **Used by:** the coming data store and remote bus code.
- **Public interface:** `engine/codec/packed.hpp` (`Packed`,
  `PackedTable`), `engine/codec/json.hpp` (`to_json`, `from_json`,
  `kMaxDepth`), and `engine/script/pack.hpp` (`PackRules`, `pack`,
  `push_packed`).

## How it works

- `Packed` is a small tree: nil, boolean, number, string, an engine
  `Value` (datatypes and instances, remotes only), or a table. A table is
  its array part plus string-keyed fields sorted by key, because packing
  turns every other key into a string or drops it.
- `pack` (`engine/script/pack.cpp`) walks the Luau value once. It keeps
  the tables on the current path to find cycles, and stops at
  `kMaxDepth` (512) levels. A table with `t[1]` keeps only its leading
  run. Any other table keeps string keys and turns number keys into
  strings ("2", "-1", and 1.5 becomes "1", as observed). Remotes also
  turn table and instance keys into "<Table> (table: 0x...)" and
  "<Instance> (Name)", and drop what cannot travel. Data stores raise
  "Can't store X in DataStore." instead.
- `to_json` and `from_json` (`engine/codec/json.cpp`) write and read
  the text a data store saves. Numbers use the shortest text that reads
  back exactly. Strings are byte-exact, including invalid UTF-8.

## Choices made

- The codec does not check the 4,194,304 limit. The data store checks
  it on the JSON text it is about to save, which is where the size is
  known.
- A binary encoding for remotes is left out for now. The loopback bus
  can pass `Packed` trees directly, and the 1000-byte limit of
  UnreliableRemoteEvent can be measured when that bus is built.
- Instances are kept as references. Mapping one to the receiving world's
  copy (or nil) is the remote bus's job, since only it knows both worlds.

## How it is tested

- `tests/test_codec.cpp` covers the JSON text: numbers including inf,
  nan and -0, byte-exact strings, escapes, arrays versus objects, and
  refusing bad or too-deep text.
- `tests/test_script.cpp`, `test_pack_rules`, runs each rule in a real
  VM, for remotes and for data stores.

## Open questions

- Unverified: the words JSONEncode writes for inf and nan (we write
  `inf`, `-inf`, `nan`), how deep a remote table may nest (200 levels
  arrived, 512 is our limit), what happens to inf or nan number keys
  and to key types other than tables and instances (dropped here), and
  whether data stores accept invalid UTF-8.
- Buffers: JSONEncode accepts them (as base64), and so do remotes.
  GoBlocks has no buffer datatype binding yet, so a buffer is refused
  for a data store and dropped for a remote.
