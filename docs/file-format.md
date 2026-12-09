# GoBlocks file formats

This is the specification of the files GoBlocks saves, and of how it reads
Roblox files. The code that implements it is in `engine/formats/`; keep the
two in step.

| Extension | Holds | Encoding | GoBlocks can |
| --- | --- | --- | --- |
| `.gbp` | Place: a whole world with its services | Native binary | (M4) open and save; File > Save default |
| `.gbm` | Model: loose instances, no services | Native binary | (M4) open and save |
| `.gbpx` | Place | Native XML | open and save (Save As) |
| `.gbmx` | Model | Native XML | open and save (Save As) |
| `.rbxlx`, `.rbxmx` | Roblox place, model | Roblox XML | import only |
| `.rbxl`, `.rbxm` | Roblox place, model | Roblox binary | (M4) import only |

GoBlocks never writes a Roblox format. Until the binary forms land in M4,
saving to `.gbp` or `.gbm` is refused with a message pointing to the XML
forms.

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

Kept values from other origins (later binary imports) use
`<Raw origin="…" name="…" type="…" encoding="base64">bytes</Raw>`. That
form is also the fallback: a kept value that claims an XML origin but is
not exactly one well-formed element (a hand edit, a damaged file) is read
with a warning and kept as bytes under origin `unknown`, so one damaged
value can never make a place unsaveable.

## Native binary (`.gbp`, `.gbm`) — M4

Not built yet. Agreed so far: a header with a magic marker, the same
format version and feature list, and the compression codec (LZ4 or
Zstandard); then a sequence of chunks, each with its own checksum so a
damaged file is detected on open. It carries exactly the data model above.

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
- `AttributesSerialize` is decoded into attributes when every attribute in
  it has a type GoBlocks supports; otherwise the whole blob is kept.
- Every class and property not brought over is listed in the **import
  report** (`ImportReport`), meant for the Output panel, which
  `goblocks --check FILE` prints.

## Open items

- **Unions.** The geometry and source parts of `UnionOperation` and
  friends live outside the property system (`OperationData`, solid
  modelling PR) and are not saved yet. Plan: save the source parts with
  `original_size` and `original_cframe`, and rebuild the solid on open.
- **Old and new property names together.** If a Roblox file holds both
  spellings of one property (`Texture` and `TextureContent`), the later one
  in the file wins, silently.
- **Unverified name mappings.** Rows marked unverified in `kAliases`
  (`Velocity`, `RotVelocity`, `Health_XML`, `WorldPivotData`) need checking
  against a real Studio file.
- **Undo.** Undo history does not record ID changes or kept data; that is
  intended, since neither is something a user edits.
- **ID cost.** Every new instance draws a random ID. If scripts creating
  many short-lived instances show this in a profile, generate it on first use.

## Command line

```
goblocks --check FILE           open a place or model and report what it holds
goblocks --convert FILE OUTPUT  open any supported file, save it as .gbpx or .gbmx
```
