// Class and property lookup built from the generated API tables.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "error.hpp"
#include "reflection.gen.hpp"  // generated into the build folder
#include "value.hpp"

namespace goblocks {

// Who is asking: scripts may not write read-only properties or read
// editor-only ones; the engine and file loader may.
enum class Access { Engine, Script };

// A bad class, property, value or tree operation. Scripts see its text as
// the error message.
struct PropertyError : Error {
    using Error::Error;
};

class Reflection {
public:
    static const Reflection& get();

    const api::ClassInfo* find_class(std::string_view name) const;
    const api::ClassInfo* parent_of(const api::ClassInfo& c) const;
    bool is_a(const api::ClassInfo& c, std::string_view ancestor) const;
    bool is_excluded(std::string_view class_name) const;

    // Every property of the class, inherited ones first.
    const std::vector<const api::PropInfo*>& properties(const api::ClassInfo& c) const;
    const api::PropInfo* find_property(const api::ClassInfo& c, std::string_view name) const;

    const api::EnumInfo* find_enum(std::string_view name) const;

    // Script environment: names visible to Luau code.
    const api::GlobalInfo* find_global(std::string_view name) const;
    bool library_has(std::string_view library, std::string_view member) const;
    // Reason a global was left out, or nullptr if it is not on that list.
    const char* excluded_global_reason(std::string_view name) const;

    // Value a property starts with in a new instance (Nil if it has none).
    Value default_value(const api::PropInfo& p) const;

    // True when v holds the right C++ type for the property.
    bool type_matches(const api::PropInfo& p, const Value& v) const;

private:
    Reflection();
    std::vector<std::vector<const api::PropInfo*>> props_by_class_;
};

}  // namespace goblocks
