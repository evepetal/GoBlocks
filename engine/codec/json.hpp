// Packed values as JSON text: the form data stores save, so a saved value
// can be read in any text editor. Only nil, booleans, numbers, strings and
// tables can be written; packing for a data store already refuses anything
// else.
//
// Follows HttpService:JSONEncode as the Creator Hub describes it:
//   - an empty table is written as an empty array, []
//   - a table with an array part is written as an array, otherwise as an
//     object
//   - inf, -inf and nan are written as the bare words inf, -inf and nan,
//     which are not valid JSON. The docs say JSONEncode allows these
//     values; the exact words are our choice (unverified).
#pragma once

#include <string>
#include <string_view>

#include "packed.hpp"

namespace goblocks::codec {

// Deepest nesting of tables either function accepts.
inline constexpr int kMaxDepth = 512;

// Throws std::runtime_error for a value JSON cannot hold (a datatype or an
// instance), or nesting past kMaxDepth.
std::string to_json(const Packed& value);

// Throws std::runtime_error, with the byte offset, for text that is not
// JSON (plus inf, -inf and nan) or nests past kMaxDepth.
Packed from_json(std::string_view text);

}  // namespace goblocks::codec
