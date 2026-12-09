// Luau values in and out of codec::Packed (engine/codec), with the rules of
// the place the value is going. One packer serves remote arguments and
// data stores, so one set of tests covers both
// (docs/design/0008-value-codec.md).
#pragma once

#include "engine/codec/packed.hpp"

struct lua_State;

namespace goblocks::script {

enum class PackRules {
    // RemoteEvent and RemoteFunction arguments, as observed in Studio
    // (research/datastores-remotes.md, probe 07):
    //   - numbers and strings arrive exactly (NaN, inf, -0, \0 bytes)
    //   - datatypes and instances are kept
    //   - functions, threads, the Enum type objects and other userdata
    //     become nil; in a table, that field disappears
    //   - tables are copied without metatables; a table reached twice
    //     arrives as two copies
    //   - a table with t[1] keeps only its leading array t[1..n]
    //   - other tables keep string keys; number keys become strings
    //     ("2", "-1"; 1.5 becomes "1"), a table key becomes
    //     "<Table> (table: 0x...)" and an instance key "<Instance> (Name)"
    //   - errors: a cyclic table ("tables cannot be cyclic") and a
    //     boolean key ("Invalid table key type used")
    Remote,
    // Data store values, which are saved as JSON (HttpService:JSONEncode
    // rules, from the Creator Hub): the same table rules, but only nil,
    // booleans, numbers, strings and tables may be stored. Anything else,
    // anywhere in the value, is an error "Can't store <type> in DataStore."
    // and so is a table key that is not a string or a number.
    DataStore,
};

// Packs the value at idx. Raises a Luau error for what the rules refuse,
// and for tables nested deeper than codec::kMaxDepth.
codec::Packed pack(lua_State* L, int idx, PackRules rules);

// Pushes a fresh Luau value built from p.
void push_packed(lua_State* L, const codec::Packed& p);

}  // namespace goblocks::script
