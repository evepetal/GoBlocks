# editor/settings: the editor's preferences

A list of settings (checkbox, number, or read-only text), each with a
default, limits and a one-line tip, plus the text file they are saved in.
No window code: `settings_dialog.cpp` (in `editor/`) draws the dialog and
the rest of the editor reads values with `number()` / `boolean()`.

## Rules

- Add a setting in `Settings::Settings()` (`settings.cpp`) and read it
  where it takes effect. Do not add one that nothing reads.
- The id (`"camera.speed"`) is the key in the file. Renaming one resets
  that setting for everyone, so rename only with a reason.
- The file lists only values that differ from the default, so a changed
  default reaches people who never touched the setting.
- Read it from the frame loop, not from the render path or another thread.

## Tests

`tests/test_settings.cpp` (CTest name `settings`): defaults, clamping,
save and load, tolerance of bad files, search matching.
