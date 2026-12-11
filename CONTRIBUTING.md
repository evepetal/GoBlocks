# Contributing to GoBlocks

Thanks for helping. GoBlocks is a from-scratch C++ 3D engine and editor with
Luau scripting. Please read this page and the README of the module you are
changing before you open a pull request.

## Ground rules

- **Original work only.** Write your own code, art, icons and sounds. Do not
  copy code, art, icons, sounds or documentation text from Roblox or from any
  source whose licence does not allow it. API names, enum values and plain
  facts (such as the BrickColor palette) are fine. Never decompile or
  disassemble Roblox Studio. If you are unsure about something, say so in the
  pull request.
- **No online services.** GoBlocks works offline. Do not add anything that
  contacts a marketplace, store, account, collaboration or telemetry service.
- **New dependencies** must allow commercial use. Add the licence text to
  `THIRD_PARTY_NOTICES.md` in the same change.
- **Icons** come from [Lucide](https://lucide.dev/icons/); see the README.
- By contributing you agree your work is licensed under the Apache License 2.0
  (see `LICENSE`), as described in section 5 of that licence.

## Making a change

1. Open an issue first for anything large. Large features start with a short
   design note in `docs/design/` (use `docs/design/TEMPLATE.md`).
2. Keep pull requests small and focused: one feature or fix each.
3. Build and test by hand (steps are in the README). Run the module checks:
   `python3 tools/check_files.py` and `python3 tools/modules.py check`.
4. Merge the latest `main` into your branch and get CI green.

## Code style

People must be able to read, edit and audit this code without AI help.

- Keep module boundaries (`modules.txt`) and small public interface headers.
- Use plain names. Comments explain *why*, not what.
- Avoid clever macros and generated code that hides logic.
- Each module keeps its own `README.md`, `CMakeLists.txt` and notes; update
  them and `ARCHITECTURE.md` when behaviour changes.
- Behaviour that mirrors Roblox Studio should follow its public documentation;
  mark anything you could not verify with `UNVERIFIED`.

## Pull requests from forks

CI on the self-hosted runners only runs for branches in this repository.
Fork pull requests get light checks automatically; a maintainer builds the
rest by hand, so expect that to take a little longer.

## Conduct and security

See `CODE_OF_CONDUCT.md`. Report vulnerabilities privately as described in
`SECURITY.md`.
