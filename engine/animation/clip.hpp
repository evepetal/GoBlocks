// Clips: a KeyframeSequence read once into plain data that is quick to
// sample every frame, and loading one from a file named by an
// Animation.AnimationId.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "engine/core/instance.hpp"

namespace goblocks::animation {

// One joint's pose at one keyframe. `style` and `direction` are the
// Pose's PoseEasingStyle and PoseEasingDirection values; they shape the
// move from this key to the next one.
struct PoseKey {
    double time = 0;
    CFrame cframe;
    int32_t style = 0;      // Enum.PoseEasingStyle (0 = Linear)
    int32_t direction = 0;  // Enum.PoseEasingDirection (0 = In)
};

struct Marker {  // a KeyframeMarker: GetMarkerReachedSignal(name) fires with value
    double time = 0;
    std::string name;
    std::string value;
};

struct NamedKeyframe {  // for KeyframeReached and GetTimeOfKeyframe
    double time = 0;
    std::string name;
};

struct Clip {
    double length = 0;       // time of the last Keyframe
    bool loop = true;        // KeyframeSequence.Loop
    int32_t priority = 2;    // Enum.AnimationPriority (2 = Action)
    // Keys per joint, by the name of the part the joint moves (the Pose's
    // name, which is the Motor6D's Part1), sorted by time.
    std::map<std::string, std::vector<PoseKey>> joints;
    std::vector<Marker> markers;            // sorted by time
    std::vector<NamedKeyframe> keyframes;   // every Keyframe, sorted by time
};

// Reads a KeyframeSequence and everything under it. Keyframes and poses
// in any order are fine. A Pose with Weight 0 only holds the tree
// together and is not a key for its joint (UNVERIFIED: this is how we read
// the editor's output; see docs/design/0031-animation-playback.md).
Clip clip_from_sequence(const Instance& sequence);

// The clip an Animation.AnimationId names: a file path, absolute or
// relative to the working folder, or a file:// URL, of a model or place
// file holding a KeyframeSequence (the first one found is used). Returns
// nullptr and sets `error` when there is no such file or clip. Asset ids
// (rbxassetid://, http) need Roblox's servers, so they load nothing.
std::shared_ptr<const Clip> load_clip(const std::string& content_id, std::string& error);

// The joint's pose at time `t`: held before the first key and after the
// last, eased between two keys by the earlier key's style and direction.
CFrame sample(const std::vector<PoseKey>& keys, double t);

// How far along a move between two keys is, for `alpha` from 0 to 1, by
// PoseEasingStyle and PoseEasingDirection values.
double ease(int32_t style, int32_t direction, double alpha);

// Position moved in a straight line and rotation turned the short way
// round (quaternion slerp), `alpha` of the way from a to b.
CFrame blend(const CFrame& a, const CFrame& b, double alpha);

}  // namespace goblocks::animation
