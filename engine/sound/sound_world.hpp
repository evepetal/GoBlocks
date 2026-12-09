// Sounds in one world: advancing each playing Sound's TimePosition, ending
// and looping it, and (in the world the player hears) mixing it on the
// sound card, louder or quieter by distance and panned left or right.
// See docs/design/0026-sound.md and this folder's README.md.
//
// One thread only (the engine's main loop). miniaudio mixes on its own
// thread, but nothing here is shared with it except through miniaudio's
// thread-safe setters.
#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/core/instance.hpp"
#include "engine/core/instance_id.hpp"

namespace goblocks::sound {

class AudioOutput;
class Voice;

// Something a script can connect to that happened during step(). The
// embedder hands these to its script VM (engine/script/sound_api.hpp).
struct SoundEvent {
    enum class Kind { Loaded, Ended, DidLoop };
    Kind kind = Kind::Ended;
    std::shared_ptr<Instance> sound;
    int loop_count = 0;  // DidLoop: how many times it has looped since Play
};

// The local file a SoundId names, or "" for ids that are not local files
// (empty, rbxassetid://, rbxasset://, http(s)://). GoBlocks is offline, so
// only files on this computer play.
std::string local_path(const std::string& sound_id);

class SoundWorld {
public:
    enum class Output {
        Silent,   // keeps time but makes no sound: the server world, tests
        Speakers  // also plays through the sound card, when there is one
    };
    // `game` is the DataModel whose Sounds this world plays. With Speakers
    // and no audio device it runs silent and why() says so.
    SoundWorld(std::shared_ptr<Instance> game, Output output);
    ~SoundWorld();
    SoundWorld(const SoundWorld&) = delete;
    SoundWorld& operator=(const SoundWorld&) = delete;

    // Where the listener is: the camera. Positioned Sounds are heard from
    // here.
    void set_listener(const CFrame& listener) { listener_ = listener; }

    // Advances every Sound by dt seconds and updates the speakers. Writes
    // IsPlaying, IsLoaded, TimeLength and TimePosition (engine access) and
    // sets Playing to false when a Sound that does not loop reaches its
    // end. Returns what happened, in order.
    std::vector<SoundEvent> step(double dt);

    // Silences the speakers while Play is paused, and lets them carry on.
    // Sounds keep their positions; step() is simply not called meanwhile.
    void set_paused(bool paused);

    // Why the speakers are silent when Speakers was asked for; "" otherwise.
    const std::string& why_silent() const { return why_silent_; }

private:
    struct Track;
    void update(Track& track, Instance& sound, double dt, std::vector<SoundEvent>& events);
    void mix(Track& track, Instance& sound, float speed);

    std::shared_ptr<Instance> game_;
    std::unique_ptr<AudioOutput> output_;  // nullptr when silent
    std::string why_silent_;
    CFrame listener_;
    bool paused_ = false;
    std::unordered_map<InstanceId, std::unique_ptr<Track>, InstanceIdHash> tracks_;
};

}  // namespace goblocks::sound
