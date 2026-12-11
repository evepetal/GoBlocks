# 0026: Sound playback

- **Status:** Done
- **Module:** `engine/sound` (and `engine/script/sound_api.cpp`, `editor/play.cpp`)
- **Pull request:** this one

## What and why

Scripts and places use `Sound` for music, effects and footsteps. This
plays them during Play: `Play`, `Pause`, `Resume`, `Stop`, `Looped`,
`PlaybackSpeed`, `Volume`, `SoundGroup`, the `Ended`, `DidLoop`, `Loaded`,
`Played`, `Paused`, `Resumed` and `Stopped` events, and 3D falloff by
`RollOffMode`. Behaviour follows the Creator Hub Sound, SoundGroup and
RollOffMode pages (the project research notes); defaults come from the studio
probes (Volume 0.5, PlaybackSpeed 1, RollOff 10 to 10000, Inverse).

## How it fits

- **Uses:** `engine/core`; miniaudio 0.11.25 and stb_vorbis (public domain
  or MIT-0 / MIT), fetched by `cmake/SoundDependencies.cmake`.
- **Used by:** `editor` (Play). `engine/script` does not use it: its
  `sound_api.hpp` takes events from whoever runs the SoundWorld.
- **Public interface:** `sound_world.hpp`: `SoundWorld`, `SoundEvent`,
  `local_path`. `engine/script/sound_api.hpp`: `fire_sound_event`.

## How it works

- `SoundWorld::step(dt)` walks Workspace, SoundService and Players for
  Sounds and keeps a `Track` per Sound (by InstanceId). A new SoundId is
  measured with `clip_length` (reads the file header) and sets `IsLoaded`,
  `TimeLength` and fires `Loaded`. A playing Sound's `TimePosition` moves
  on by `dt * PlaybackSpeed`; at the end it loops (`DidLoop`, with the
  count) or stops, rewinds to 0 and fires `Ended`.
- With speakers, each loaded Sound has a `Voice` (`ma_sound`, streamed
  from disk). Each step sets its gain (`Volume` x SoundGroup x rolloff),
  pan (listener's right axis against the direction to the sound) and
  speed, starts or stops it, and seeks it when it drifts from
  `TimePosition` by more than 0.1 s.
- The editor (`play.cpp`) makes a silent SoundWorld for the server world
  and a speaker one for the client world, steps both after the scripts,
  and hands their events to the matching VM with `fire_sound_event`.
  Pause silences the speakers; Stop drops both worlds first.
- Script methods only set properties and fire their event: `Play` sets
  `TimePosition` 0 and `Playing` true; `Pause` clears `Playing`; `Resume`
  sets it; `Stop` clears it and rewinds.

## Choices made

- miniaudio over SDL3 audio: SDL gives a raw stream, so we would write
  decoders, resampling and mixing; miniaudio has all of them, in one file,
  public domain. OpenAL Soft is LGPL, which we avoid for a static build.
- Our own falloff and pan instead of miniaudio's spatializer, so the four
  RollOffMode curves are exactly ours and testable without a sound card.
- `TimePosition` as the only clock, rather than reading the voice's
  cursor: the server has no voice, and replication sends the server's
  value to the client, so both sides agree without special cases.
- Walking the tree each step instead of tracking DescendantAdded: simpler,
  and cheap at today's place sizes (marked `shortcut:` in the code).

## How it is tested

`tests/test_sound.cpp`: rolloff curves, `local_path`, and a silent world
playing a WAV the test writes (load, time, speed, end, loop, pause, a
missing file, Sounds outside the played containers). `tests/luau/sound.luau`:
the methods and their events. The speaker path needs a sound card, so CI
does not run it; check it by hand in Play.

## Open questions

Our guesses, to check against Studio when possible:

- The RollOffMode curves between min and max (the docs give no formulas).
- Whether a Sound rewinds when it ends, and whether `Play` should start
  from the last `TimePosition` a script set (the docs say so; we start
  from 0).
- How a SoundGroup's Volume combines with a Sound's (we treat 0.5 as
  unchanged).
- Not done yet: SoundEffect classes, `PlayOnRemove`, PlaybackRegion and
  LoopRegion, SoundService listener settings, `PlayLocalSound`, and
  previewing a Sound while editing.
