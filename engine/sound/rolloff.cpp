#include "rolloff.hpp"

#include <algorithm>

namespace goblocks::sound {

float rolloff_gain(RollOff mode, float distance, float min_distance, float max_distance) {
    min_distance = std::max(min_distance, 0.0f);
    if (distance <= min_distance) return 1.0f;
    if (distance > max_distance) return 0.0f;
    const float inverse = min_distance / distance;
    // max <= min leaves no room to fade: full volume up to max, then nothing.
    const float span = max_distance - min_distance;
    const float linear = span > 0 ? 1.0f - (distance - min_distance) / span : 1.0f;
    switch (mode) {
        case RollOff::Inverse: return inverse;
        case RollOff::Linear: return linear;
        case RollOff::LinearSquare: return linear * linear;
        case RollOff::InverseTapered: return std::min(inverse, linear * linear);
    }
    return inverse;
}

}  // namespace goblocks::sound
