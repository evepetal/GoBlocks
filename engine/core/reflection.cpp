#include "reflection.hpp"

#include "reflection.gen.hpp"  // the database's data, generated into the build folder

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <unordered_map>

namespace goblocks {
namespace {

constexpr size_t kClassCount = std::size(api::kClasses);

std::vector<float> numbers(std::string_view text) {
    std::vector<float> out;
    std::string s(text);
    char* p = s.data();
    while (*p) {
        char* end = nullptr;
        out.push_back(std::strtof(p, &end));
        if (end == p) break;
        p = end;
        if (*p == ',') ++p;
    }
    return out;
}

// Each class's properties by name, for find_property: one table per class,
// in the order of api::kClasses. The Reflection constructor fills it once
// and nothing writes to it afterwards. The keys point at the names in the
// generated tables.
//
// find_property used to walk the class's whole list comparing names. Every
// property read and write goes through it, and physics writes several
// properties to every moving part each frame; with many loose parts that
// walk was the largest single cost of writing the results back.
//
// It lives behind this function instead of in the class so that the header
// other modules include stays as it was, and instead of in a plain global
// so that it exists whenever the constructor runs, even if something asks
// for the database before this file's globals are set up.
using PropertyTable = std::unordered_map<std::string_view, const api::PropInfo*>;
std::vector<PropertyTable>& property_tables() {
    static std::vector<PropertyTable> tables;
    return tables;
}

std::string unquote(std::string_view s) {
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return std::string(s);
}

}  // namespace

const Reflection& Reflection::get() {
    static const Reflection instance;
    return instance;
}

Reflection::Reflection() : props_by_class_(kClassCount) {
    // Classes are emitted parents-first, so each parent's list is ready.
    for (size_t i = 0; i < kClassCount; ++i) {
        const auto& c = api::kClasses[i];
        auto& list = props_by_class_[i];
        if (c.parent >= 0) list = props_by_class_[static_cast<size_t>(c.parent)];
        for (uint16_t k = 0; k < c.prop_count; ++k) {
            const api::PropInfo* p = &c.props[k];
            // An override takes the place of the inherited property of the
            // same name, so each name still appears once in the list.
            if (p->flags & api::Override) {
                auto same = std::find_if(list.begin(), list.end(), [&](const api::PropInfo* q) {
                    return std::string_view(q->name) == p->name;
                });
                if (same != list.end()) {
                    *same = p;
                    continue;
                }
            }
            list.push_back(p);
        }
    }
    std::vector<PropertyTable>& tables = property_tables();
    tables.resize(kClassCount);
    for (size_t i = 0; i < kClassCount; ++i)
        // try_emplace keeps the first of two properties with one name, as
        // the walk through the list did (inherited ones come first).
        for (const api::PropInfo* p : props_by_class_[i]) tables[i].try_emplace(p->name, p);
}

std::span<const api::ClassInfo> Reflection::classes() const { return api::kClasses; }
std::span<const api::EnumInfo> Reflection::enums() const { return api::kEnums; }
std::span<const api::GlobalInfo> Reflection::globals() const { return api::kGlobals; }
std::span<const api::LibraryMemberInfo> Reflection::library_members() const { return api::kLibraryMembers; }

const api::ClassInfo* Reflection::find_class(std::string_view name) const {
    for (const auto& c : api::kClasses)
        if (name == c.name) return &c;
    return nullptr;
}

const api::ClassInfo* Reflection::parent_of(const api::ClassInfo& c) const {
    return c.parent >= 0 ? &api::kClasses[static_cast<size_t>(c.parent)] : nullptr;
}

bool Reflection::is_a(const api::ClassInfo& c, std::string_view ancestor) const {
    for (const api::ClassInfo* k = &c; k; k = parent_of(*k))
        if (ancestor == k->name) return true;
    return false;
}

bool Reflection::is_excluded(std::string_view class_name) const {
    for (const char* n : api::kExcludedClasses)
        if (class_name == n) return true;
    return false;
}

const std::vector<const api::PropInfo*>& Reflection::properties(const api::ClassInfo& c) const {
    return props_by_class_[static_cast<size_t>(&c - api::kClasses)];
}

const api::PropInfo* Reflection::find_property(const api::ClassInfo& c, std::string_view name) const {
    const PropertyTable& by_name = property_tables()[static_cast<size_t>(&c - api::kClasses)];
    auto it = by_name.find(name);
    return it == by_name.end() ? nullptr : it->second;
}

const api::EnumInfo* Reflection::find_enum(std::string_view name) const {
    for (const auto& e : api::kEnums)
        if (name == e.name) return &e;
    return nullptr;
}

const api::GlobalInfo* Reflection::find_global(std::string_view name) const {
    for (const auto& g : api::kGlobals)
        if (name == g.name) return &g;
    return nullptr;
}

bool Reflection::library_has(std::string_view library, std::string_view member) const {
    for (const auto& m : api::kLibraryMembers)
        if (library == m.library && member == m.member) return true;
    return false;
}

const char* Reflection::excluded_global_reason(std::string_view name) const {
    for (const auto& g : api::kExcludedGlobals)
        if (name == g.name) return g.reason;
    return nullptr;
}

Value Reflection::default_value(const api::PropInfo& p) const {
    using T = api::ValueType;
    if (!p.default_text) return Nil{};
    std::string_view d = p.default_text;
    if (d == "nil") {
        if (p.type == T::PhysicalProperties) return std::optional<PhysicalProperties>{};
        return InstanceRef{};
    }
    auto n = numbers(d);
    switch (p.type) {
        case T::Bool: return d == "true";
        case T::Int: return static_cast<int64_t>(std::strtoll(std::string(d).c_str(), nullptr, 10));
        case T::Float:
        case T::Double: return static_cast<double>(n.at(0));
        case T::String:
        case T::Source:
        case T::Content: return unquote(d);
        case T::BrickColor: return BrickColor{static_cast<int32_t>(n.at(0))};
        case T::Color3: return Color3{n.at(0) / 255.f, n.at(1) / 255.f, n.at(2) / 255.f};
        case T::Vector2: return Vector2{n.at(0), n.at(1)};
        case T::Vector3: return Vector3{n.at(0), n.at(1), n.at(2)};
        case T::UDim: return UDim{n.at(0), static_cast<int32_t>(n.at(1))};
        case T::UDim2:
            return UDim2{{n.at(0), static_cast<int32_t>(n.at(1))},
                         {n.at(2), static_cast<int32_t>(n.at(3))}};
        case T::Rect: return Rect{{n.at(0), n.at(1)}, {n.at(2), n.at(3)}};
        // Sequence defaults are one constant value from time 0 to 1.
        case T::NumberRange: return NumberRange{n.at(0), n.at(1)};
        case T::NumberSequence: return NumberSequence{{{0, n.at(0), 0}, {1, n.at(0), 0}}};
        case T::ColorSequence: {
            Color3 c{n.at(0) / 255.f, n.at(1) / 255.f, n.at(2) / 255.f};
            return ColorSequence{{{0, c}, {1, c}}};
        }
        case T::CFrame: return CFrame{};
        case T::Enum: {
            const api::EnumInfo* e = find_enum(p.type_arg);
            for (uint16_t i = 0; e && i < e->count; ++i)
                if (d == e->items[i].name) return EnumValue{e->name, e->items[i].value};
            return Nil{};
        }
        default: return Nil{};
    }
}

bool Reflection::type_matches(const api::PropInfo& p, const Value& v) const {
    using T = api::ValueType;
    switch (p.type) {
        case T::Bool: return std::holds_alternative<bool>(v);
        case T::Int: return std::holds_alternative<int64_t>(v);
        case T::Float:
        case T::Double: return std::holds_alternative<double>(v);
        case T::String:
        case T::Source:
        case T::Content: return std::holds_alternative<std::string>(v);
        case T::Color3: return std::holds_alternative<Color3>(v);
        case T::BrickColor: return std::holds_alternative<BrickColor>(v);
        case T::Vector2: return std::holds_alternative<Vector2>(v);
        case T::Vector3: return std::holds_alternative<Vector3>(v);
        case T::CFrame: return std::holds_alternative<CFrame>(v);
        case T::UDim: return std::holds_alternative<UDim>(v);
        case T::UDim2: return std::holds_alternative<UDim2>(v);
        case T::Rect: return std::holds_alternative<Rect>(v);
        case T::Faces: return std::holds_alternative<Faces>(v);
        case T::NumberRange: return std::holds_alternative<NumberRange>(v);
        case T::NumberSequence: return std::holds_alternative<NumberSequence>(v);
        case T::ColorSequence: return std::holds_alternative<ColorSequence>(v);
        case T::PhysicalProperties:
            return std::holds_alternative<std::optional<PhysicalProperties>>(v);
        case T::Ref: return std::holds_alternative<InstanceRef>(v);
        case T::Enum: {
            auto* e = std::get_if<EnumValue>(&v);
            return e && e->enum_name && std::strcmp(e->enum_name, p.type_arg) == 0;
        }
    }
    return false;
}

}  // namespace goblocks
