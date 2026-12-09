// Instance attributes: named, typed custom values that any instance can
// carry, plus the AttributeChanged signals. Kept apart from instance.cpp
// because attributes have their own naming and type rules.
#include "instance.hpp"

namespace goblocks {
namespace {

// Same limits as Studio (research/studio-observations.md): 1-100
// characters; letters, digits, '_', '-' and '.'; may start with a digit; the
// RBX prefix (case-sensitive) is reserved for the engine.
void check_attribute_name(std::string_view name) {
    if (name.empty() || name.size() > 100)
        throw PropertyError{"Attribute name must be between 1 and 100 characters long"};
    // Plain ASCII test rather than std::isalnum, which follows the C locale
    // and could accept different names on different machines.
    auto allowed = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
               c == '-' || c == '.';
    };
    for (char c : name)
        if (!allowed(c))
            throw PropertyError{"Attribute name \"" + std::string(name) +
                                "\" may only contain letters, digits, '_', '-' and '.'"};
    if (name.starts_with("RBX"))
        throw PropertyError{"Attribute name \"" + std::string(name) + "\" is reserved"};
}

// The value types an attribute can hold. PhysicalProperties is refused, as
// in Studio, and so is Faces (not an attribute type there). Studio accepts
// instance references, but the file formats cannot save them in attributes
// yet, so they stay refused until they can. Integers become numbers because Luau has only one
// number type and attributes round-trip through scripts.
Value check_attribute_value(std::string_view name, Value v) {
    if (auto* i = std::get_if<int64_t>(&v)) return static_cast<double>(*i);
    bool supported = std::visit(
        [](const auto& x) {
            using X = std::decay_t<decltype(x)>;
            return !(std::is_same_v<X, InstanceRef> || std::is_same_v<X, Faces> ||
                     std::is_same_v<X, std::optional<PhysicalProperties>>);
        },
        v);
    if (!supported)
        throw PropertyError{"Attribute \"" + std::string(name) + "\" cannot hold a value of this type"};
    return v;
}

}  // namespace

void Instance::set_attribute(std::string_view name, Value value) {
    check_attribute_name(name);
    bool removing = std::holds_alternative<Nil>(value);
    auto it = attributes_.find(name);
    if (removing) {
        if (it == attributes_.end()) return;  // nothing to remove, no event
        attributes_.erase(it);
    } else {
        value = check_attribute_value(name, std::move(value));
        if (it == attributes_.end()) {
            it = attributes_.emplace(std::string(name), std::move(value)).first;
        } else {
            if (values_equal(it->second, value)) return;  // no change, no event
            it->second = std::move(value);
        }
    }
    // Same order as property changes: the specific signal, then the general
    // one. Hold a reference in case a handler releases this instance.
    std::shared_ptr<Instance> keep_alive = shared_from_this();
    std::string key(name);
    if (auto s = attribute_signals_.find(key); s != attribute_signals_.end()) s->second.fire();
    attribute_changed_.fire(key);
}

Value Instance::get_attribute(std::string_view name) const {
    auto it = attributes_.find(name);
    return it == attributes_.end() ? Value{Nil{}} : it->second;
}

Signal<>& Instance::attribute_changed_signal(std::string_view name) {
    check_attribute_name(name);
    auto it = attribute_signals_.find(name);
    if (it == attribute_signals_.end()) it = attribute_signals_.try_emplace(std::string(name)).first;
    return it->second;
}

}  // namespace goblocks
