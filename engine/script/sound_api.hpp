// Sound as scripts see it: Play, Pause, Resume and Stop, and the events
// Played, Paused, Resumed, Stopped, Ended, DidLoop and Loaded. The methods
// only set Playing and TimePosition and fire their event; engine/sound
// does the playing, and the embedder passes what it reports (an ending, a
// loop, a load) back here with fire_sound_event.
#pragma once

#include <memory>
#include <string_view>

#include "engine/core/instance.hpp"

namespace goblocks::script {

class ScriptVM;

// Fires `event` ("Ended", "DidLoop" or "Loaded") on `sound` for the
// scripts in vm, with the Sound's SoundId (and, for DidLoop, loop_count)
// as arguments.
void fire_sound_event(ScriptVM& vm, const std::shared_ptr<Instance>& sound, std::string_view event, int loop_count = 0);

}  // namespace goblocks::script
