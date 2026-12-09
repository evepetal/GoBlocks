#include "value_text.hpp"

#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#include "base64.hpp"

namespace goblocks::formats {
namespace {

using T = api::ValueType;

const char* const kFaceNames[] = {"Right", "Top", "Back", "Left", "Bottom", "Front"};  // NormalId order

template <class F>
std::string format_float(F v) {
    if (std::isnan(v)) return "nan";
    if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, v);  // shortest round-trip form
    return std::string(buf, r.ptr);
}

// Splits on spaces. Empty pieces are skipped so extra spacing is harmless.
std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) ++i;
        size_t start = i;
        while (i < s.size() && !(s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) ++i;
        if (i > start) out.push_back(s.substr(start, i - start));
    }
    return out;
}

// Reads exactly n numbers, or nothing.
std::optional<std::vector<float>> floats(std::string_view s, size_t n) {
    auto w = words(s);
    if (w.size() != n) return std::nullopt;
    std::vector<float> out;
    for (auto piece : w) {
        auto d = parse_double(piece);
        if (!d) return std::nullopt;
        out.push_back(to_float(*d));
    }
    return out;
}

std::string join(std::initializer_list<float> values) {
    std::string out;
    for (float v : values) {
        if (!out.empty()) out += ' ';
        out += format_float(v);
    }
    return out;
}

const api::EnumInfo* enum_info(const char* name) { return name ? Reflection::get().find_enum(name) : nullptr; }

std::string enum_text(const EnumValue& e) {
    if (const api::EnumInfo* info = enum_info(e.enum_name))
        for (uint16_t i = 0; i < info->count; ++i)
            if (info->items[i].value == e.value) return info->items[i].name;
    return std::to_string(e.value);  // a number the database has no name for
}

std::optional<EnumValue> parse_enum(const api::EnumInfo* info, std::string_view text) {
    if (!info) return std::nullopt;
    for (uint16_t i = 0; i < info->count; ++i)
        if (text == info->items[i].name) return EnumValue{info->name, info->items[i].value};
    if (auto n = parse_int(text)) {
        for (uint16_t i = 0; i < info->count; ++i)
            if (info->items[i].value == *n) return EnumValue{info->name, info->items[i].value};
    }
    return std::nullopt;
}

// Text for every value type except Ref.
std::string value_text(const Value& v) {
    return std::visit(
        [](const auto& x) -> std::string {
            using X = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<X, bool>) return x ? "true" : "false";
            else if constexpr (std::is_same_v<X, int64_t>) return std::to_string(x);
            else if constexpr (std::is_same_v<X, double>) return format_float(x);
            else if constexpr (std::is_same_v<X, std::string>) return x;
            else if constexpr (std::is_same_v<X, Color3>) return join({x.r, x.g, x.b});
            else if constexpr (std::is_same_v<X, Vector2>) return join({x.x, x.y});
            else if constexpr (std::is_same_v<X, Vector3>) return join({x.x, x.y, x.z});
            else if constexpr (std::is_same_v<X, UDim>) return format_float(x.scale) + " " + std::to_string(x.offset);
            else if constexpr (std::is_same_v<X, UDim2>)
                return format_float(x.x.scale) + " " + std::to_string(x.x.offset) + " " +
                       format_float(x.y.scale) + " " + std::to_string(x.y.offset);
            else if constexpr (std::is_same_v<X, Rect>) return join({x.min.x, x.min.y, x.max.x, x.max.y});
            else if constexpr (std::is_same_v<X, BrickColor>) return std::to_string(x.number);
            else if constexpr (std::is_same_v<X, Faces>) {
                std::string out;
                for (int i = 0; i < 6; ++i)
                    if (x.mask & (1 << i)) {
                        if (!out.empty()) out += ' ';
                        out += kFaceNames[i];
                    }
                return out;
            } else if constexpr (std::is_same_v<X, CFrame>) {
                std::string out = join({x.pos.x, x.pos.y, x.pos.z});
                for (float r : x.rot) out += " " + format_float(r);
                return out;
            } else if constexpr (std::is_same_v<X, std::optional<PhysicalProperties>>) {
                if (!x) return "default";
                return join({x->density, x->friction, x->elasticity, x->friction_weight, x->elasticity_weight});
            } else if constexpr (std::is_same_v<X, EnumValue>) return enum_text(x);
            else if constexpr (std::is_same_v<X, NumberRange>) return join({x.min, x.max});
            else if constexpr (std::is_same_v<X, NumberSequence>) {
                std::string out;
                for (const auto& k : x.keys) out += (out.empty() ? "" : " ") + join({k.time, k.value, k.envelope});
                return out;
            } else if constexpr (std::is_same_v<X, ColorSequence>) {
                // Five numbers a keypoint, the last always 0, as Roblox files write it.
                std::string out;
                for (const auto& k : x.keys)
                    out += (out.empty() ? "" : " ") + join({k.time, k.value.r, k.value.g, k.value.b, 0.f});
                return out;
            } else return "";  // Nil and InstanceRef are written by the caller
        },
        v);
}

// Reads text as the given type (not Ref, not Enum).
std::optional<Value> parse_as(T type, std::string_view s) {
    switch (type) {
        case T::Bool:
            if (s == "true") return Value{true};
            if (s == "false") return Value{false};
            return std::nullopt;
        case T::Int:
            if (auto n = parse_int(s)) return Value{*n};
            return std::nullopt;
        case T::Float:
        case T::Double:
            if (auto d = parse_double(s)) return Value{*d};
            return std::nullopt;
        case T::String:
        case T::Source:
        case T::Content: return Value{std::string(s)};
        case T::Color3:
            if (auto f = floats(s, 3)) return Value{Color3{(*f)[0], (*f)[1], (*f)[2]}};
            return std::nullopt;
        case T::Vector2:
            if (auto f = floats(s, 2)) return Value{Vector2{(*f)[0], (*f)[1]}};
            return std::nullopt;
        case T::Vector3:
            if (auto f = floats(s, 3)) return Value{Vector3{(*f)[0], (*f)[1], (*f)[2]}};
            return std::nullopt;
        case T::UDim: {
            auto w = words(s);
            if (w.size() != 2) return std::nullopt;
            auto sc = parse_double(w[0]);
            auto off = parse_int(w[1]);
            auto off32 = off ? to_int32(*off) : std::nullopt;
            if (!sc || !off32) return std::nullopt;
            return Value{UDim{to_float(*sc), *off32}};
        }
        case T::UDim2: {
            auto w = words(s);
            if (w.size() != 4) return std::nullopt;
            auto xs = parse_double(w[0]), ys = parse_double(w[2]);
            auto xo = parse_int(w[1]), yo = parse_int(w[3]);
            auto xo32 = xo ? to_int32(*xo) : std::nullopt, yo32 = yo ? to_int32(*yo) : std::nullopt;
            if (!xs || !ys || !xo32 || !yo32) return std::nullopt;
            return Value{UDim2{{to_float(*xs), *xo32}, {to_float(*ys), *yo32}}};
        }
        case T::Rect:
            if (auto f = floats(s, 4)) return Value{Rect{{(*f)[0], (*f)[1]}, {(*f)[2], (*f)[3]}}};
            return std::nullopt;
        case T::BrickColor:
            if (auto n = parse_int(s))
                if (auto n32 = to_int32(*n)) return Value{BrickColor{*n32}};
            return std::nullopt;
        case T::Faces: {
            Faces f;
            for (auto w : words(s)) {
                int bit = -1;
                for (int i = 0; i < 6; ++i)
                    if (w == kFaceNames[i]) bit = i;
                if (bit < 0) return std::nullopt;
                f.mask = static_cast<uint8_t>(f.mask | (1 << bit));
            }
            return Value{f};
        }
        case T::CFrame: {
            auto f = floats(s, 12);
            if (!f) return std::nullopt;
            CFrame c;
            c.pos = {(*f)[0], (*f)[1], (*f)[2]};
            for (size_t i = 0; i < 9; ++i) c.rot[i] = (*f)[3 + i];
            return Value{c};
        }
        case T::PhysicalProperties: {
            if (s == "default") return Value{std::optional<PhysicalProperties>{}};
            auto f = floats(s, 5);
            if (!f) return std::nullopt;
            return Value{std::optional<PhysicalProperties>{PhysicalProperties{(*f)[0], (*f)[1], (*f)[2], (*f)[3], (*f)[4]}}};
        }
        case T::NumberRange:
            if (auto q = parse_number_range(s)) return Value{*q};
            return std::nullopt;
        case T::NumberSequence:
            if (auto q = parse_number_sequence(s)) return Value{*q};
            return std::nullopt;
        case T::ColorSequence:
            if (auto q = parse_color_sequence(s)) return Value{*q};
            return std::nullopt;
        case T::Ref:
        case T::Enum: return std::nullopt;
    }
    return std::nullopt;
}

// Strings that XML cannot hold (control characters, broken UTF-8) are
// written as Base64 and marked, so any byte string survives.
void set_text(XmlNode& node, std::string text) {
    if (xml_safe(text)) {
        node.text = std::move(text);
    } else {
        node.set_attribute("encoding", "base64");
        node.text = base64_encode(text);
    }
}

std::optional<std::string> get_text(const XmlNode& node) {
    const std::string* enc = node.attribute("encoding");
    if (!enc) return node.text;
    if (*enc == "base64") return base64_decode(node.text);
    return std::nullopt;  // an encoding this version does not know
}

// Which tags a property of a given type accepts. Exact matches, plus the
// widenings that lose nothing (an int file value for a float property).
bool tag_fits(std::string_view tag, T type) {
    if (tag == type_tag(type)) return true;
    switch (type) {
        case T::Float:
        case T::Double: return tag == "float" || tag == "double" || tag == "int";
        case T::String:
        case T::Source:
        case T::Content: return tag == "string" || tag == "Source" || tag == "Content";
        default: return false;
    }
}

// Keypoints are untrusted file data: the renderer relies on at least two,
// in time order, from 0 to 1 (the rule scripts are held to as well).
template <class Key>
bool keys_valid_impl(const std::vector<Key>& keys) {
    if (keys.size() < 2 || keys.front().time != 0 || keys.back().time != 1) return false;
    for (size_t i = 1; i < keys.size(); ++i)
        if (!(keys[i].time >= keys[i - 1].time)) return false;
    return true;
}

std::optional<std::vector<float>> float_list(std::string_view s, size_t group) {
    auto w = words(s);
    if (w.size() % group != 0) return std::nullopt;
    return floats(s, w.size());
}

}  // namespace

bool keypoints_valid(const NumberSequence& q) { return keys_valid_impl(q.keys); }
bool keypoints_valid(const ColorSequence& q) { return keys_valid_impl(q.keys); }

std::optional<NumberRange> parse_number_range(std::string_view text) {
    if (auto f = floats(text, 2)) return NumberRange{(*f)[0], (*f)[1]};
    return std::nullopt;
}

std::optional<NumberSequence> parse_number_sequence(std::string_view text) {
    auto f = float_list(text, 3);
    if (!f) return std::nullopt;
    NumberSequence q;
    for (size_t i = 0; i < f->size(); i += 3) q.keys.push_back({(*f)[i], (*f)[i + 1], (*f)[i + 2]});
    if (!keypoints_valid(q)) return std::nullopt;
    return q;
}

std::optional<ColorSequence> parse_color_sequence(std::string_view text) {
    auto f = float_list(text, 5);
    if (!f) return std::nullopt;
    ColorSequence q;
    for (size_t i = 0; i < f->size(); i += 5) q.keys.push_back({(*f)[i], {(*f)[i + 1], (*f)[i + 2], (*f)[i + 3]}});
    if (!keypoints_valid(q)) return std::nullopt;
    return q;
}

std::string format_number(double v) { return format_float(v); }
std::string format_number(float v) { return format_float(v); }

std::optional<double> parse_double(std::string_view text) {
    if (text == "inf" || text == "INF" || text == "+inf") return HUGE_VAL;
    if (text == "-inf" || text == "-INF") return -HUGE_VAL;
    if (text == "nan" || text == "NAN" || text == "NaN") return std::nan("");
    if (!text.empty() && text[0] == '+') text.remove_prefix(1);
    double d = 0;
    auto r = std::from_chars(text.data(), text.data() + text.size(), d);
    if (r.ec != std::errc() || r.ptr != text.data() + text.size()) return std::nullopt;
    return d;
}

std::optional<int64_t> parse_int(std::string_view text) {
    if (!text.empty() && text[0] == '+') text.remove_prefix(1);
    int64_t n = 0;
    auto r = std::from_chars(text.data(), text.data() + text.size(), n);
    if (r.ec != std::errc() || r.ptr != text.data() + text.size()) return std::nullopt;
    return n;
}

float to_float(double v) {
    if (std::isnan(v)) return std::numeric_limits<float>::quiet_NaN();
    if (v > std::numeric_limits<float>::max()) return std::numeric_limits<float>::infinity();
    if (v < -std::numeric_limits<float>::max()) return -std::numeric_limits<float>::infinity();
    return static_cast<float>(v);
}

std::optional<int32_t> to_int32(double v) {
    // Whole numbers only: an offset of 2.5 is not a valid UDim offset.
    if (!std::isfinite(v) || v != std::trunc(v)) return std::nullopt;
    if (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max()) return std::nullopt;
    return static_cast<int32_t>(v);
}

std::optional<int32_t> to_int32(int64_t v) {
    if (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max()) return std::nullopt;
    return static_cast<int32_t>(v);
}

const char* type_tag(T type) {
    switch (type) {
        case T::Bool: return "bool";
        case T::BrickColor: return "BrickColor";
        case T::CFrame: return "CFrame";
        case T::Color3: return "Color3";
        case T::ColorSequence: return "ColorSequence";
        case T::Content: return "Content";
        case T::Double: return "double";
        case T::Faces: return "Faces";
        case T::Float: return "float";
        case T::Int: return "int";
        case T::NumberRange: return "NumberRange";
        case T::NumberSequence: return "NumberSequence";
        case T::PhysicalProperties: return "PhysicalProperties";
        case T::Rect: return "Rect";
        case T::Source: return "Source";
        case T::String: return "string";
        case T::UDim: return "UDim";
        case T::UDim2: return "UDim2";
        case T::Vector2: return "Vector2";
        case T::Vector3: return "Vector3";
        case T::Ref: return "Ref";
        case T::Enum: return "Enum";
    }
    return "unknown";
}

XmlNode encode_property(const api::PropInfo& prop, const Value& value) {
    XmlNode node;
    node.name = type_tag(prop.type);
    node.set_attribute("name", prop.name);
    set_text(node, value_text(value));
    return node;
}

std::optional<Value> decode_property(const XmlNode& element, const api::PropInfo& prop) {
    if (!tag_fits(element.name, prop.type)) return std::nullopt;
    auto text = get_text(element);
    if (!text) return std::nullopt;
    if (prop.type == T::Enum) {
        if (auto e = parse_enum(enum_info(prop.type_arg), *text)) return Value{*e};
        return std::nullopt;
    }
    if (prop.type == T::Int && element.name != "int") return std::nullopt;
    return parse_as(prop.type, *text);
}

XmlNode encode_attribute(const std::string& name, const Value& value) {
    XmlNode node;
    node.name = std::visit(
        [](const auto& x) -> const char* {
            using X = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<X, bool>) return "bool";
            else if constexpr (std::is_same_v<X, int64_t>) return "int";
            else if constexpr (std::is_same_v<X, double>) return "double";
            else if constexpr (std::is_same_v<X, std::string>) return "string";
            else if constexpr (std::is_same_v<X, Color3>) return "Color3";
            else if constexpr (std::is_same_v<X, Vector2>) return "Vector2";
            else if constexpr (std::is_same_v<X, Vector3>) return "Vector3";
            else if constexpr (std::is_same_v<X, UDim>) return "UDim";
            else if constexpr (std::is_same_v<X, UDim2>) return "UDim2";
            else if constexpr (std::is_same_v<X, Rect>) return "Rect";
            else if constexpr (std::is_same_v<X, BrickColor>) return "BrickColor";
            else if constexpr (std::is_same_v<X, Faces>) return "Faces";
            else if constexpr (std::is_same_v<X, CFrame>) return "CFrame";
            else if constexpr (std::is_same_v<X, std::optional<PhysicalProperties>>) return "PhysicalProperties";
            else if constexpr (std::is_same_v<X, EnumValue>) return "Enum";
            else if constexpr (std::is_same_v<X, InstanceRef>) return "Ref";
            else return "nil";
        },
        value);
    node.set_attribute("name", name);
    if (auto* e = std::get_if<EnumValue>(&value)) node.set_attribute("enum", e->enum_name ? e->enum_name : "");
    set_text(node, value_text(value));
    return node;
}

std::optional<Value> decode_attribute(const XmlNode& element) {
    auto text = get_text(element);
    if (!text) return std::nullopt;
    const std::string& tag = element.name;
    if (tag == "Enum") {
        const std::string* e = element.attribute("enum");
        if (!e) return std::nullopt;
        if (auto v = parse_enum(Reflection::get().find_enum(*e), *text)) return Value{*v};
        return std::nullopt;
    }
    static const std::pair<const char*, T> kTags[] = {
        {"bool", T::Bool}, {"int", T::Int}, {"double", T::Double}, {"string", T::String},
        {"Color3", T::Color3}, {"Vector2", T::Vector2}, {"Vector3", T::Vector3}, {"UDim", T::UDim},
        {"UDim2", T::UDim2}, {"Rect", T::Rect}, {"BrickColor", T::BrickColor}, {"CFrame", T::CFrame}};
    for (const auto& [name, type] : kTags)
        if (tag == name) return parse_as(type, *text);
    return std::nullopt;
}

}  // namespace goblocks::formats
