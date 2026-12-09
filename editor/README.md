# editor: the editor window

The Studio-style window: menu bar, ribbon, Explorer, Properties, Toolbox,
Output and the 3D view. It is one `Editor` class (`editor.hpp`) whose
methods are split into one file per panel or job; the table of files is
in `ARCHITECTURE.md` under "The editor".

## How a change flows

Panels read the place directly but never change it themselves: they call
a method in `actions.cpp` (insert, delete, group, set a property), which
changes the instances and closes an undo step. To find what a button does,
find its `actions.cpp` call.

## Rules

- Its interface is `editor_main.hpp` (`run_editor` and `run_editor_self_test`): the only header other modules may include (the `public` line in `modules.txt`). Everything else here is private and can change freely.
- May use every engine module, plus SDL3, Dear ImGui and NanoSVG
  (`modules.txt`). No engine module may include anything from here.
- Looks: colours and spacing live in `style.hpp/.cpp`; icons are Lucide,
  mapped in `assets/icons/icons.map`.
