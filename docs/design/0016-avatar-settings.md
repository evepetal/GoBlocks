# 0016: Avatar Settings

- **Status:** Accepted
- **Module:** `editor` (`editor/avatar.cpp`), `api` (one property and enum)
- **Pull request:** see the PR that adds this file

## What and why

Each place chooses the character it spawns in Play: the Blocky rig, the
Jointed rig, or a custom rig made by the author. The plan's "Avatars and
characters" section describes the choice; this adds the window to make it.
The ribbon's Avatar > Settings opens it.

## How it fits

- **Uses:** `editor` only; the window reads and writes two things in the place.
- **Used by:** the spawn code in `engine/characters` (`spawn.cpp`), which reads
  the same two things when Play starts.
- **Public interface:** none new. The two things are data in the place, so
  they are saved with it:
  - `StarterPlayer.CharacterRig`, an `Enum.CharacterRig` (Blocky, Jointed,
    Custom; default Jointed). GoBlocks only, no Creator Hub page.
  - A Model named `StarterCharacter` inside StarterPlayer, the custom rig.

## How it works

- The window has three radio buttons, a status line about the custom rig,
  and a button that copies the one selected Model into StarterPlayer as
  `StarterCharacter` and switches to Custom. Each change is one undo step.
- A custom rig is usable when it has a Humanoid, a part named
  HumanoidRootPart and at least one Motor6D. The window lists what is
  missing. Spawning falls back to the Jointed rig while Custom has no usable
  model, so Play never fails to spawn.
- The window does not build previews or edit the rig; the Explorer and the
  3D view already do that.

## Choices made

- **A property, not a hidden setting:** scripts, plugins and files see it
  like anything else in the place, and undo works with no new code.
- **Copy, not move:** the selected Model stays where it is, so the author
  keeps their working copy.
- **Names:** the enum says Blocky and Jointed, never R6 or R15, as the rest
  of the UI does.

## How it is tested

`editor_headless` copies a Model in as the custom rig, checks the property,
the copy's name and children, and that the window draws. `properties` covers
the new default through the existing database checks.

## Open questions

- A rig preview and picking the part colours (Studio's avatar page has a
  few more fields) wait for a later release.
