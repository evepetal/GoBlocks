# GoBlocks file formats

This is the specification of the files GoBlocks saves, and of how it reads
Roblox files. The code that implements it is in `engine/formats/`; keep the
two in step.

| Extension | Holds | Encoding | GoBlocks can |
| --- | --- | --- | --- |
| `.gbp` | Place: a whole world with its services | Native binary | open and save; File > Save default |
| `.gbm` | Model: loose instances, no services | Native binary | open and save |
| `.gbpx` | Place | Native XML | open and save (Save As) |
| `.gbmx` | Model | Native XML | open and save (Save As) |
| `.rbxlx`, `.rbxmx` | Roblox place, model | Roblox XML | import only |
| `.rbxl`, `.rbxm` | Roblox place, model | Roblox binary | import only |

GoBlocks never writes a Roblox format. When opening, GoBlocks looks at the
first bytes rather than trusting the extension, so a binary file renamed
to an XML extension (or the reverse) still opens.

## One data model, two encodings

Both native encodings carry exactly the same thing, so a file converts
between them with no loss:

- a **kind**: `place` (exactly one `DataModel` root, services under it) or
  `model` (any number of top-level instances);
- a tree of **instances**, each with a class name, a stable ID, its
  properties, its attributes and its children, in order;
- **kept values**: data GoBlocks read but does not understand yet, written
  back unchanged (see "Nothing is dropped").

Only properties that differ from their class default are written, in the
order the class database (`api/classes.gbapi`) lists them, inherited ones
first. Properties marked `!nosave` are never written. An instance whose
`Archivable` is false is not saved, nor is anything under it.

## Version and features

Every file names a **format version** (currently `1`) and the **features**
it uses. A reader:

- refuses a file whose version is newer than it knows, saying so, rather
  than guess at it;
- refuses a file that lists a feature it does not know, because it could
  not keep that data safe through a save;
- accepts any older version.

The version goes up only for a change an older reader would misread. New,
optional data gets a new feature name instead, so files that do not use it
still open in older builds.

Features defined in version 1:

| Feature | Meaning |
| --- | --- |
| `attributes` | Instances may have an `<Attributes>` block. |
| `roblox-raw` | Properties may include `<Raw origin="roblox-xml">` values kept from a Roblox import. |
| `operations` | Unions, intersections and negated parts carry their source parts (see "Solid modelling operations"). |

Both encodings use the same version number and feature names.

## Stable instance IDs

Each instance has one permanent ID for its whole life: 128 bits, written
as 32 lowercase hex digits. A new instance gets a random ID; opening a file
restores the saved ones. References between instances store the target's
ID, so a small edit changes only the lines it touches, and two copies of a
place can be compared and merged. (Roblox files renumber every instance on
each save.)

IDs are unique within a file. If a reader finds a missing, malformed or
repeated ID it gives that instance a new one and reports a warning; a
writer that finds two instances sharing an ID gives the second a new one.

Roblox files usually name instances with `RBX` followed by 32 hex digits.
The importer keeps those digits as the instance's ID, so importing the same
file twice gives the same IDs.

## Nothing is dropped

GoBlocks implements a growing subset of the Roblox classes. Data it cannot
use yet is kept, never discarded:

- **Unknown class.** The instance becomes an `UnsupportedInstance` (a
  GoBlocks-only class that does nothing) which remembers the original
  class name. Its `Name`, `Archivable` and attributes work as usual; its
  other properties are kept. A save writes the original class name back,
  so once GoBlocks supports the class the instance opens as that class.
  Classes left out on purpose because they need an online service are
  treated the same way: kept as data, never run.
- **Unknown property, or a value that does not fit** (an enum number
  GoBlocks does not know, a type a later GoBlocks wrote): the property is
  kept exactly as it was in the file and written back on save.
- **Values from a Roblox import** are kept in their Roblox form, tagged
  with the format they came from. Every time the file opens, GoBlocks tries
  to convert them again, so they come to life as soon as GoBlocks supports
  them.

## Native XML (`.gbpx`, `.gbmx`)

Built for version control: a fixed order, one property per line, plain
text values.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<goblocks version="1" kind="place" features="attributes">
  <Item class="DataModel" id="5f0c0c6a8c1e4d4fa1f1d6e2b8a90c11">
    <Properties>
      <string name="Name">Obby</string>
    </Properties>
    <Item class="Workspace" id="0b8e…">
      <Properties/>
      <Item class="Part" id="9a66…">
        <Properties>
          <string name="Name">Base</string>
          <CFrame name="CFrame">0 5.5 -2 1 0 0 0 1 0 0 0 1</CFrame>
          <Color3 name="Color">0.1 0.2 0.3</Color3>
          <Enum name="Material">Neon</Enum>
          <Vector3 name="Size">8 1 8</Vector3>
          <bool name="Anchored">true</bool>
        </Properties>
        <Attributes>
          <double name="Speed">16.5</double>
        </Attributes>
      </Item>
    </Item>
  </Item>
</goblocks>
```

**Root.** `<goblocks>` with `version` (required), `kind` (`place` or
`model`, required) and `features` (space-separated, omitted when empty).
For a place the root holds exactly one `<Item class="DataModel">`; for a
model, one `<Item>` per top-level instance. Readers ignore other elements
under the root, so later versions can add blocks.

**Item.** `<Item class="…" id="…">` holding, in this order, one
`<Properties>`, an optional `<Attributes>`, then the child `<Item>`s.

**Property.** `<Tag name="Property">text</Tag>`, where the tag is the
property's type as `api/classes.gbapi` spells it. Text values:

| Tag | Text |
| --- | --- |
| `bool` | `true` or `false` |
| `int` | decimal integer |
| `float`, `double` | shortest decimal that reads back exactly; `inf`, `-inf`, `nan` |
| `string`, `Source`, `Content` | the text itself (XML-escaped; line breaks kept, carriage returns as `&#13;`) |
| `Color3` | `r g b`, each 0 to 1 |
| `Vector2`, `Vector3` | `x y`, `x y z` |
| `CFrame` | `x y z` then the rotation matrix by rows: `r00 r01 r02 r10 r11 r12 r20 r21 r22` |
| `UDim`, `UDim2` | `scale offset`, `xScale xOffset yScale yOffset` |
| `Rect` | `minX minY maxX maxY` |
| `BrickColor` | the colour number |
| `Faces` | face names separated by spaces, from `Right Top Back Left Bottom Front`; empty for none |
| `PhysicalProperties` | `default`, or `density friction elasticity frictionWeight elasticityWeight` |
| `NumberRange` | `min max` |
| `NumberSequence` | `time value envelope` per keypoint; at least two keypoints, times in order from 0 to 1 |
| `ColorSequence` | `time r g b 0` per keypoint (the trailing 0 is an unused envelope, as Roblox files write it); same keypoint rules |
| `Enum` | the item name (`Neon`); a number when the item has no name in the database |
| `Ref` | the target's ID; `null` for none (empty references are normally left out) |

Floats are written with the fewest digits that read back to the same
value, so opening and saving an unchanged file gives the same bytes. (A
value equal to its default is not written at all, so a property set to
`-0` where the default is `0` reopens as `0`.)

A string that XML cannot hold (control characters, invalid UTF-8) is
written as `<string name="…" encoding="base64">…</string>`. A reader that
meets an `encoding` it does not know keeps the property as a raw value.

**Attributes.** `<Attributes>` holds one element per attribute, sorted by
name, using the tags above. An `Enum` attribute also names its enum:
`<Enum name="Kind" enum="Material">Wood</Enum>`. Attribute numbers are
always `double`.

**Tree depth.** Readers and writers accept instance trees up to 4096
levels deep (`kMaxTreeDepth`). Saving a deeper tree is refused with a
message naming the instance, so GoBlocks never writes a file it cannot
open.

**Kept values.** A property kept from a native file is written back as the
same element. A property kept from a Roblox import is wrapped so readers
know how to convert it:

```xml
<Raw origin="roblox-xml"><BinaryString name="Tags">SGVsbG8AV29ybGQ=</BinaryString></Raw>
```

Kept values from other origins (such as a property a newer GoBlocks wrote
into a binary file, origin `goblocks-binary`) use
`<Raw origin="…" name="…" type="…" encoding="base64">bytes</Raw>`. That
form is also the fallback: a kept value that claims an XML origin but is
not exactly one well-formed element (a hand edit, a damaged file) is read
with a warning and kept as bytes under origin `unknown`, so one damaged
value can never make a place unsaveable.

## Native binary (`.gbp`, `.gbm`)

The same data model as the XML form, in compressed chunks that each carry
a checksum, so a damaged file is caught on open instead of loading wrong.
Every number is little-endian. A **string** is a `u32` byte count and the
bytes.

**Header** (16 bytes):

| Bytes | Field |
| --- | --- |
| 8 | Magic `89 47 42 4B 0D 0A 1A 0A` (`\x89GBK\r\n\x1a\n`). The high byte and the line endings catch files mangled by text-mode transfers. |
| `u16` | Format version (1). Newer versions are refused, as in XML. |
| `u8` | Kind: 0 place, 1 model. |
| `u8` | Codec the writer preferred (0 none, 1 LZ4, 2 Zstandard). Informational: each chunk names its own. |
| `u32` | Reserved, 0. A reader refuses anything else. |

**Chunks** follow, each with a 20-byte header:

| Bytes | Field |
| --- | --- |
| 4 | Tag, such as `TREE`. |
| `u8` | Codec of the body: 0 stored as is, 1 LZ4 block, 2 Zstandard frame. |
| 3 | Zero. |
| `u32` | Stored size (the body's bytes in the file). |
| `u32` | Raw size (after decompressing). |
| `u32` | CRC-32 (the zlib polynomial) of the raw bytes. |

A writer stores a chunk uncompressed when compression would not make it
smaller. A reader decompresses to exactly the raw size, then checks the
CRC; any mismatch refuses the file. An unknown chunk whose tag starts with
a lowercase letter is optional and skipped; an unknown chunk starting with
an uppercase letter holds data the reader would lose, so the file is
refused, with the tag in the message.

| Chunk | Holds |
| --- | --- |
| `FEAT` | `u32` count, then that many feature names (strings). Unknown features are refused, as in XML. |
| `TREE` | The instances (below). |
| `OPER` | Solid modelling operations, if any (see "Solid modelling operations"). After `TREE`, at most once. |
| `END\0` | Empty, codec 0, CRC 0. Must be last; nothing may follow it. |

`FEAT` and `TREE` appear at most once each; a second copy of either is
refused. `TREE` is required. A file may hold at most 2,000,000 instances
(`kMaxFileInstances`), so a tiny, highly compressed file cannot claim
enough of them to use up memory; Roblox binary import applies the same
cap. A save whose instance data exceeds the 1 GiB chunk limit is refused
with a message suggesting XML, rather than writing a file that would not
open.

**`TREE`** is a `u32` instance count, then each instance in pre-order
(parents before children, siblings in order):

- `u32` index of the parent in this list, or `FFFFFFFF` for a top-level
  instance;
- 16 bytes of ID (the high half then the low half, each big-endian, so the
  bytes read like the hex form);
- class name (string);
- properties: `u32` count, then for each its name, type tag and value bytes
  (three strings);
- attributes: `u32` count, then name, type tag and value bytes likewise;
- kept values: `u32` count, then name, type, origin and data (four
  strings), exactly as they were kept.

Type tags are the XML element names (`bool`, `Vector3`, `Enum`, …). Value
bytes:

| Type | Bytes |
| --- | --- |
| `bool` | `u8` 0 or 1 |
| `int` | `i64` |
| `float`, `double` | `f64` (a float property's value is kept at full precision) |
| `string`, `Source`, `Content` | the raw bytes (the string's own length is the count) |
| `Color3`, `Vector2`, `Vector3`, `Rect` | `f32` per component, in the XML order |
| `UDim` | `f32` scale, `i32` offset |
| `UDim2` | X then Y, each as `UDim` |
| `BrickColor` | `i32` number |
| `Faces` | `u8` mask |
| `CFrame` | position as 3 `f32`, then the 9 rotation `f32`s, row by row |
| `PhysicalProperties` | `u8` 0 for default, or 1 followed by 5 `f32`: density, friction, elasticity, friction weight, elasticity weight |
| `NumberRange` | 2 `f32`: min, max |
| `NumberSequence` | 3 `f32` per keypoint (time, value, envelope), filling the value |
| `ColorSequence` | 4 `f32` per keypoint (time, r, g, b), filling the value |
| `Enum` | enum name (string), then `i32` value |
| `Ref` | the target's 16-byte ID; an empty reference is not written |

A property whose tag or bytes do not fit what this build expects is kept
with origin `goblocks-binary` (attributes: `goblocks-binary-attribute`) and
written back as the same record. Kept values from XML or a Roblox import
keep their own origin, so converting XML → binary → XML gives back the
same text, and binary → XML → binary gives back the same bytes. Saving an
unchanged file gives the same bytes again.

GoBlocks writes the tree chunk with Zstandard at level 6. LZ4 is read and
can be written (it is faster but larger); both are needed anyway for
Roblox files.

## Solid modelling operations

A `UnionOperation`, `IntersectOperation` or `NegateOperation` has geometry
that no property holds. Files store what it was made from instead, and
the geometry is rebuilt from that (the first time it is needed, not
while opening), so Separate (and un-negating) still work after a reload:

- **original size** (`Vector3`) and **original CFrame**: the operation's
  size and place when it was made. Its current `Size` and `CFrame` are
  ordinary properties; the difference is how far it has moved and been
  stretched since.
- **sources**: the parts it was made from, where they were then, as a
  model of their own. A source can itself be an operation with sources.

In XML, an `<Operation>` element inside the operation's `<Item>`, after
`<Attributes>`, holds `<Vector3 name="OriginalSize">`,
`<CFrame name="OriginalCFrame">` (attribute encoding), then the sources as
`<Item>` elements. In binary, the `OPER` chunk holds a `u32` count, then for
each operation: the `u32` index of the operation in `TREE` order, its
original size and CFrame (value bytes as above), and its sources as a
complete nested `.gbm` file (a string; stored uncompressed, since the chunk
as a whole is compressed).

The sources are read as nested models, at most 64 levels deep, and their
instances count toward the file's instance limit. If they no longer combine
(a damaged file), the operation is shown as a box of its original size, a
warning says so, and the sources are kept and saved back. Operation data on
anything that is not an operation is dropped with a warning.

## Importing Roblox XML (`.rbxlx`, `.rbxmx`)

Follows the community format notes (see
`research/place-file-format.md` and `research/roblox-xml-properties.md` in
the project files); nothing is copied from Roblox.

- The root must be `<roblox>`; a `version` other than `4` is noted in the
  import report and read anyway. `<Meta>` and `<External>` are ignored.
- In a place, the top-level items become children of a new `DataModel`.
- `<SharedStrings>` entries are resolved, and a kept `SharedString`
  property carries its bytes inline (`inline="true"`), because native files
  have no shared-string table.
- Property names that differ from the API name (`size`, `Color3uint8`,
  `shape`, `Disabled` → `Enabled` inverted, `TimeOfDay` → `ClockTime`…) are
  mapped by the table in `roblox_xml.cpp`.
- The old joint classes `Snap`, `Glue`, `ManualWeld` and `ManualGlue`
  become `Weld`s (same Name, Part0, Part1, C0 and C1), so their parts stay
  together in Play; the import report counts them.
- `AttributesSerialize` is decoded into attributes when every attribute in
  it has a type GoBlocks supports; otherwise the whole blob is kept.
- Every class and property not brought over is listed in the **import
  report** (`ImportReport`), meant for the Output panel, which
  `goblocks --check FILE` prints.

## Importing Roblox binary (`.rbxl`, `.rbxm`)

Follows the community notes on the binary layout (header, `META`, `SSTR`,
`INST`, `PROP`, `PRNT`, `END` chunks; interleaved, zigzag-coded columns;
Roblox's float layout with the sign bit last). The importer decodes each
property column into the same elements a Roblox XML file would hold and
then runs the XML importer on them, so names, conversions, kept values and
the report follow one set of rules.

- Compressed chunks are LZ4 blocks unless the body starts with the
  Zstandard magic `28 B5 2F FD`. Real Studio saves use both (often in one
  file), plus uncompressed chunks, so all three are read.
- Each instance gets a new permanent ID (binary referents are small
  numbers that change on every save).
- Strings are kept as `string` when they are valid XML text, and as Base64
  `BinaryString` for blobs (`AttributesSerialize`, `Tags`, terrain data…)
  and anything else.
- CFrames saved as one of the 24 axis-aligned rotation codes are expanded
  to the full matrix: the code minus one gives the X column's axis
  (divided by 6) and the Y column's axis (remainder), over +X +Y +Z -X -Y
  -Z; Z is X × Y.
- 32-bit floats are passed on as the exact double they equal, so the
  value GoBlocks stores is the one in the file.
- A column whose type GoBlocks cannot decode is left out and named in the
  report's notes; it cannot be kept, because without knowing its layout
  the values cannot be told apart.
- `UniqueId` and `SecurityCapabilities` are kept (as Roblox XML would write
  them) but not used. `SIGN` and `META` chunks are ignored.
- Damaged files are refused: unknown rotation codes, parent loops, an
  instance with two parents, columns that do not fill their chunk, shared
  string indices out of range, trees deeper than the XML limit.

Checked against the binary and XML twins in the MIT-licensed
`rbx-test-files` collection (59 Studio files): every binary file opens, and
apart from content the two Studio saves genuinely differ in (Studio writes
some services to only one form), the binary import matches the XML import
value for value. That check is not part of CI because those files are
Studio output.

## Open items

- **Old and new property names together.** If a Roblox file holds both
  spellings of one property (`Texture` and `TextureContent`), the later one
  in the file wins, silently.
- **Unverified name mappings.** Rows marked unverified in `kAliases`
  (`Velocity`, `RotVelocity`, `Health_XML`, `WorldPivotData`) need checking
  against a real Studio file.
- **Undo.** Undo history does not record ID changes or kept data; that is
  intended, since neither is something a user edits.
- **Tiny numbers.** A double below about 2.2e-308 (subnormal) is read
  back from XML as 0, because the parser treats it as out of range. Binary
  files keep it exactly.
- **Bundled terrain.** A Roblox `AssetContentMap` that only names an
  uploaded bundle keeps no data (GoBlocks has no online services); the
  report says so.
- **ID cost.** Every new instance draws a random ID. If scripts creating
  many short-lived instances show this in a profile, generate it on first use.

## Command line

```
goblocks --check FILE           open a place or model and report what it holds
goblocks --convert FILE OUTPUT  open any supported file, save it as .gbp, .gbm, .gbpx or .gbmx
```
