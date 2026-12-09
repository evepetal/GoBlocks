// How the native XML form writes each property value as text. One place
// for this so the writer, the reader and the format spec stay in step
// (docs/file-format.md, "Value encodings").
//
// Instance references are not handled here: they need the file's ID table,
// which only native_xml.cpp has.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "../core/reflection.hpp"
#include "xml.hpp"

namespace goblocks::formats {

// The element name for a property of this type: the type names used in
// api/classes.gbapi ("Vector3", "Enum", "Ref"…).
const char* type_tag(api::ValueType type);

// Writes a property value as <Tag name="...">text</Tag>.
XmlNode encode_property(const api::PropInfo& prop, const Value& value);
// Reads a property element. Returns nothing if the element's tag or text
// does not fit the property (the caller then keeps it as a raw value).
std::optional<Value> decode_property(const XmlNode& element, const api::PropInfo& prop);

// Attributes carry their type in the element, since there is no database
// entry to say what it is. Refs, Faces and PhysicalProperties never appear.
XmlNode encode_attribute(const std::string& name, const Value& value);
std::optional<Value> decode_attribute(const XmlNode& element);

// Range and sequence text as Roblox XML files write it, also used by the
// native XML form: "min max" for a range, "time value envelope" per
// NumberSequence keypoint, "time r g b 0" per ColorSequence keypoint.
// Sequences give nothing unless the keypoints are at least two, in time
// order, from 0 to 1.
std::optional<NumberRange> parse_number_range(std::string_view text);
std::optional<NumberSequence> parse_number_sequence(std::string_view text);
std::optional<ColorSequence> parse_color_sequence(std::string_view text);
bool keypoints_valid(const NumberSequence& q);
bool keypoints_valid(const ColorSequence& q);

// Number formatting shared with the Roblox importer: shortest text that
// reads back to exactly the same float or double.
std::string format_number(double v);
std::string format_number(float v);
std::optional<double> parse_double(std::string_view text);
std::optional<int64_t> parse_int(std::string_view text);

// Narrowing that is defined for every input, since file numbers are
// untrusted: casting an out-of-range double to float or int is undefined
// behaviour in C++. Too-large floats become infinity (what a float parser
// would give); integers that do not fit return nothing, so the caller
// keeps the value raw instead of inventing one.
float to_float(double v);
std::optional<int32_t> to_int32(double v);
std::optional<int32_t> to_int32(int64_t v);

}  // namespace goblocks::formats
