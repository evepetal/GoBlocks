// How loud a positioned Sound is at a distance from the listener: the four
// RollOffMode curves. Private to engine/sound (its tests include it).
#pragma once

namespace goblocks::sound {

// RollOffMode's values, numbered as the public enum documents them.
enum class RollOff { Inverse = 0, Linear = 1, LinearSquare = 2, InverseTapered = 3 };

// The volume factor, 0 to 1, for a listener `distance` studs away.
// Every mode is 1 up to `min_distance` and 0 past `max_distance`
// (RollOffMaxDistance is documented as the furthest a listener still
// hears the sound). Between them:
//   Inverse          min / distance
//   Linear           falls in a straight line from 1 at min to 0 at max
//   LinearSquare     Linear, squared
//   InverseTapered   the quieter of Inverse and LinearSquare, so it follows
//                    Inverse near the sound and reaches 0 at max
// The exact curves are our reading of the mode names and the enum page,
// which gives no formulas (the project research notes, open question 2).
float rolloff_gain(RollOff mode, float distance, float min_distance, float max_distance);

}  // namespace goblocks::sound
