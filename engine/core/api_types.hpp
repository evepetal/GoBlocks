// The shapes of the class database: what a class, property, enum and
// script global look like once api/*.gbapi has been read.
//
// These types are written by hand so a reader can see them in the source
// tree. Only the data (the actual list of classes, properties and enums) is
// generated, by tools/gen_api.py into reflection.gen.hpp in the build
// folder, and only reflection.cpp includes that file. Everything else reads
// the database through Reflection (reflection.hpp), so editing api/*.gbapi
// recompiles one file instead of every file that touches an instance.
#pragma once

#include <cstdint>

namespace goblocks::api {

// The C++ type of a property's value. tools/gen_api.py reads this list and
// stops the build if it differs from the types the database uses, so a new
// type is added here first, in alphabetical order, before Ref and Enum.
enum class ValueType : uint8_t {
    Bool, BrickColor, CFrame, Color3, ColorSequence, Content, Double, Faces,
    Float, Int, NumberRange, NumberSequence, PhysicalProperties, Rect, Source,
    String, UDim, UDim2, Vector2, Vector3,
    Ref,   // a reference to another instance; type_arg names its class
    Enum,  // an enum value; type_arg names the enum
};

// Property flags, combined with |.
enum PropFlag : uint8_t {
    ReadOnly = 1,  // scripts may read but not write it
    Hidden = 2,    // not shown in the Properties panel
    NoSave = 4,    // derived from other properties, so not written to files
    NoScript = 8,  // scripts cannot see it at all
    Override = 16, // a subclass's new default for an inherited property; replaces the parent's entry
};

// Class flags, combined with |.
enum ClassFlag : uint8_t {
    Abstract = 1,  // a base class only; Instance.new refuses it
    Service = 2,   // one per DataModel, reached with GetService
    NoCreate = 4,  // made by the engine, never by Instance.new
};

struct EnumItemInfo {
    const char* name;
    int32_t value;  // the number Roblox uses, so files and scripts agree
};

struct EnumInfo {
    const char* name;
    const EnumItemInfo* items;
    uint16_t count;
};

struct PropInfo {
    const char* name;
    ValueType type;
    const char* type_arg;      // class name for Ref, enum name for Enum, else ""
    const char* default_text;  // the default as written in the .gbapi file; nullptr if none
    const char* category;      // the Properties panel group
    uint8_t flags;             // PropFlag values
};

struct ClassInfo {
    const char* name;
    int16_t parent;  // index of the parent class in Reflection::classes(), -1 for Instance
    uint8_t flags;   // ClassFlag values
    const PropInfo* props;  // this class's own properties, not inherited ones
    uint16_t prop_count;
};

enum class GlobalKind : uint8_t { Function, Value, Library, DataType };

// A name in a script's global scope.
struct GlobalInfo {
    const char* name;
    GlobalKind kind;
    bool engine_provided;  // true: GoBlocks provides it; false: Luau itself does
};

// One member of a global library such as `math` or `task`.
struct LibraryMemberInfo {
    const char* library;
    const char* member;
    bool engine_provided;
};

// A global left out on purpose, with the reason scripts are shown.
struct ExcludedGlobalInfo {
    const char* name;
    const char* reason;
};

}  // namespace goblocks::api
