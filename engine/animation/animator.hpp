// Animator: plays clips on one rig by writing Motor6D.Transform, the
// extra turn and shift a joint applies between its C0 and C1. Each
// AnimationTrack instance scripts hold has a Track here with its weight,
// fade and speed; the track's script-visible values (IsPlaying,
// TimePosition, WeightCurrent...) are its instance's properties, kept
// current by step().
//
// No Luau here: engine/script/animation_api.cpp binds this to scripts and
// steps every Animator once per frame, after RunService.PreAnimation.
#pragma once

#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "clip.hpp"
#include "engine/core/instance.hpp"
#include "engine/core/signal.hpp"

namespace goblocks::animation {

struct Track {
    std::shared_ptr<Instance> instance;  // the AnimationTrack scripts see
    std::shared_ptr<const Clip> clip;    // never null; empty when loading failed
    double weight = 0;                   // WeightCurrent
    double target = 1;                   // WeightTarget
    double fade_rate = std::numeric_limits<double>::infinity();  // weight per second
    double speed = 1;
    bool playing = false;     // IsPlaying
    bool fading_out = false;  // stopped, but still blending out
    bool fresh = false;       // just started: events at the start time fire too

    Signal<> stopped;  // Stop() or the end of a clip that does not loop
    Signal<> ended;    // faded out completely: moves nothing any more
    Signal<> did_loop;
    Signal<const std::string&> keyframe_reached;                    // Keyframe name
    Signal<const std::string&, const std::string&> marker_reached;  // marker name, Value
};

class Animator {
public:
    // Most tracks one Animator keeps loaded. Tracks no script holds and
    // that are not playing are let go first. Our number.
    static constexpr size_t kMaxTracks = 256;

    explicit Animator(const std::shared_ptr<Instance>& animator);

    // A new AnimationTrack for `animation` (named after it, with Length,
    // Looped and Priority from the clip). Throws goblocks::Error past
    // kMaxTracks.
    std::shared_ptr<Track> load(Instance& animation, std::shared_ptr<const Clip> clip);
    // The track behind an AnimationTrack instance, if this Animator made it.
    std::shared_ptr<Track> find(const Instance& track_instance) const;

    // AnimationTrack methods. A fade of 0 or less is instant.
    void play(Track& t, double fade, double weight, double speed);
    void stop(Track& t, double fade);
    void adjust_weight(Track& t, double weight, double fade);
    void adjust_speed(Track& t, double speed);
    std::vector<std::shared_ptr<Track>> playing_tracks() const;

    // Advances every track by dt seconds, blends them per joint and writes
    // Transform on the rig's Motor6Ds: the Motor6Ds under the Animator's
    // parent's parent (the character Model), matched by their Part1's name.
    // Joints no track moves any more go back to identity. Track events fire
    // at the end, after every Transform is written.
    void step(double dt);

    // AnimationPlayed: a track started playing.
    Signal<const InstanceRef&> animation_played;

    const std::shared_ptr<Instance> instance() const { return animator_.lock(); }

private:
    void halt(Track& t, double fade);  // stop() without firing Stopped

    std::weak_ptr<Instance> animator_;
    std::vector<std::shared_ptr<Track>> tracks_;
    std::vector<std::weak_ptr<Instance>> posed_;  // Motor6Ds written last step
};

// Moves every Motor6D's Part1 to Part0 * C0 * Transform * inverse(C1),
// parents before children, for a world with no physics (Play's client
// world): there nothing else turns Transform into part positions.
void pose_parts(Instance& rig);

}  // namespace goblocks::animation
