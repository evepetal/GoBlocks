# engine/sound: Sounds in Play

Plays the `Sound` instances of one world while the place is playing:
keeps each Sound's time, loops or ends it, and in the world the player
hears, mixes it on the sound card with miniaudio. Nothing plays while
editing.

| File | What it holds |
| --- | --- |
| `sound_world.hpp/.cpp` | `SoundWorld`: one per world. `step(dt)` loads files, moves `TimePosition` on, ends and loops Sounds, and sets each speaker voice's volume, pan and speed. `local_path` says which SoundIds are local files. Start here. |
| `rolloff.hpp/.cpp` | `rolloff_gain`: how loud a positioned Sound is at a distance, for each `RollOffMode`. |
| `audio_output.hpp/.cpp` | `AudioOutput` (the sound card), `Voice` (one file streaming to it) and `clip_length`. The only GoBlocks file that includes `miniaudio.h`. |
| `miniaudio_impl.c` | Compiles miniaudio and stb_vorbis, as their documentation says. No GoBlocks code. |

How it works and why: `docs/design/0026-sound.md`. In short:

- The editor makes two SoundWorlds in Play: the server's is `Silent` (it
  keeps time so server scripts get `Ended`), the client's uses `Speakers`.
  Without an audio device the client's runs silent and the Output panel
  says why.
- `TimePosition` is the truth. A script seeking, or the server's value
  arriving on the client, moves it; the speaker voice follows when it is
  more than 0.1 s off.
- A Sound inside a `BasePart` or `Attachment` is heard from there, quieter
  with distance from the camera and panned left or right. Any other Sound
  plays at the same volume everywhere.
- Only Sounds under `Workspace`, `SoundService` and `Players` play.
- Files: WAV, MP3, FLAC and Ogg Vorbis on this computer (a path, or a
  `file://` URL). Online ids (`rbxassetid://`, `http(s)://`) never load.

## Rules

- Its interface is `sound_world.hpp` (the `public` line in `modules.txt`).
  Uses `engine/core` and miniaudio only; script events go through the
  embedder (the editor calls `engine/script/sound_api.hpp`).
- One thread: the engine's main loop. miniaudio mixes on its own thread;
  only `Voice`'s setters cross over, and miniaudio makes those safe.
- Tests: `tests/test_sound.cpp` (silent, so it runs on CI), and
  `tests/luau/sound.luau` for the script methods.
