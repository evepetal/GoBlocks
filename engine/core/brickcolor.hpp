// The BrickColor palette: every named colour with its number, its place in
// the 128-colour palette, and its RGB value, plus the lookups the object
// model and scripts need. Lives in core because parts keep BrickColor and
// Color in step (see Instance::set).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "value.hpp"

namespace goblocks {

struct BrickColorInfo {
    int32_t number;     // what BrickColor.new(number) and place files use
    const char* name;   // what BrickColor.new(name) and .Name use
    int32_t palette;    // index for BrickColor.palette(i), or -1 if not in it
    uint8_t r, g, b;
};

inline constexpr int32_t kDefaultBrickColor = 194;  // Medium stone grey

// Every named colour, sorted by number.
std::span<const BrickColorInfo> brick_colors();

// The entry for a number, or nullptr if there is none.
const BrickColorInfo* find_brick_color(int32_t number);

// The RGB value of a BrickColor (the default's for an unknown number).
Color3 brick_color_rgb(BrickColor c);

// The palette entry closest to a colour by distance in RGB. Only the 128
// palette colours are candidates, as in the reference engine.
BrickColor nearest_brick_color(Color3 c);

}  // namespace goblocks
