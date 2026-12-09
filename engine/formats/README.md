# engine/formats: place and model files

Reading and writing places and models. GoBlocks saves only its own
formats; Roblox files are imported, never written. The byte-level layout of
every format is specified in `docs/file-format.md`: change the spec and
the code together.

| File | What it holds |
| --- | --- |
| `files.hpp/.cpp` | `open` and `save` by file name; picks the format from the extension. Start here. |
| `document.hpp/.cpp` | What reading a file produces, whatever the format: the instances plus an import report. |
| `native_xml.*` | The native XML form, `.gbpx` places and `.gbmx` models. |
| `value_text.*` | How each property value is written as text, shared by the XML writer and reader. |
| `roblox_xml.*` | Import of Roblox `.rbxlx` and `.rbxmx`. Properties GoBlocks cannot use yet are kept as raw values, so a save carries them. |
| `roblox_attributes.*` | Decodes the attribute blob Roblox files store. |
| `xml.*` | A small XML reader and writer, written here so the writer controls layout (one property per line keeps files diffable). Never loads external entities. |
| `base64.*` | Base64, how XML files carry bytes. |
| `format_error.hpp` | `FormatError`, the one error the formats throw: a message fit to show the user. |

## Rules

- Its interface is `files.hpp`, `document.hpp`, `format_error.hpp`: the only headers other modules may include (the `public` line in `modules.txt`). Everything else here is private and can change freely.
- Uses `engine/core` only (`modules.txt`). The editor and the plugin host
  reach files through `files.hpp`.
- Tests: `tests/test_formats.cpp`, with sample files in `tests/data/`.
- Format details and the research behind Roblox import: `ARCHITECTURE.md`
  under "Files", and the research notes named in `roblox_xml.hpp`.
