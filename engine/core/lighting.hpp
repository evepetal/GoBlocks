// Lighting's clock and where the sun and moon are, as Studio works them
// out (measured: research/studio-observations.md §2). Used by Instance (to
// keep ClockTime and TimeOfDay in step), the renderer and scripts.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "value.hpp"

namespace goblocks {

// ClockTime is hours in [0, 24), kept to the second; anything outside a
// day (and NaN) reads back as 0, as in Studio.
double normalize_clock_time(double hours);
// TimeOfDay text ("14:30:00", "7", "25:61:00") to hours, wrapped into one
// day, or nothing when it is not a time.
std::optional<double> parse_time_of_day(std::string_view text);
// Hours to TimeOfDay text, "HH:MM:SS".
std::string format_time_of_day(double hours);

// Unit vectors toward the sun and the moon for a ClockTime and
// GeographicLatitude (degrees). Y is up; at 6:00 the sun rises in +X.
Vector3 sun_direction(double clock_time, double latitude);
Vector3 moon_direction(double clock_time, double latitude);

}  // namespace goblocks
