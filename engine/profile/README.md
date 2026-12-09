# engine/profile

The frame profiler: named zones per frame, a short history of frames, and
summaries for the editor's Profiler panel. It has no dependencies, so any
module may mark zones.

- `profiler.hpp`: `Profiler` (frames and zones), `Zone` and the
  `GOBLOCKS_PROFILE_ZONE("Name")` macro, plus `frame_stats` and
  `zone_totals` for the panel.

To time something, put `GOBLOCKS_PROFILE_ZONE("What it is");` at the top
of the scope. The editor calls `begin_frame` and `end_frame` around each
frame; zones outside a frame are ignored. The panel itself is
`editor/profiler.cpp`.
