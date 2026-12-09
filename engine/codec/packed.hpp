// A value packed for leaving a script: the argument of a RemoteEvent, or
// what a data store saves. Plain C++ data with no Luau in it, so the
// remote bus and the data store backend can queue, copy and save it
// without a script VM. engine/script/pack.hpp turns Luau values into this
// and back, applying the rules of each destination.
#pragma once

#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "engine/core/value.hpp"

namespace goblocks::codec {

struct Packed;

// A table after packing: its array part t[1..n] and its string-keyed
// fields. Packing turns every other key into a string or drops it, so
// these two parts are all a packed table has. Fields are sorted by key,
// which makes the encoded form the same every time.
struct PackedTable {
    std::vector<Packed> array;
    std::vector<std::pair<std::string, Packed>> fields;
};

struct Packed {
    // Nil, booleans, numbers and strings are stored as themselves.
    // Datatypes (Vector3, CFrame, ...) and instance references are kept as
    // an engine Value, and only remote arguments carry them.
    std::variant<Nil, bool, double, std::string, Value, PackedTable> data;
};

}  // namespace goblocks::codec
