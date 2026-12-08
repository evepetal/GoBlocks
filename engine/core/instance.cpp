#include "instance.hpp"

#include <algorithm>
#include <cmath>

namespace goblocks {
namespace {

bool values_equal(const Value& a, const Value& b) {
    if (a.index() != b.index()) return false;
    return std::visit(
        [&](const auto& x) -> bool {
            using X = std::decay_t<decltype(x)>;
            const auto& y = std::get<X>(b);
            if constexpr (std::is_same_v<X, Nil>) return true;
            else if constexpr (std::is_same_v<X, bool> || std::is_same_v<X, int64_t> ||
                               std::is_same_v<X, std::string>) return x == y;
            else if constexpr (std::is_same_v<X, double>) return std::fabs(x - y) < 1e-6;
            else if constexpr (std::is_same_v<X, Color3>) return x.r == y.r && x.g == y.g && x.b == y.b;
            else if constexpr (std::is_same_v<X, Vector2>) return x.x == y.x && x.y == y.y;
            else if constexpr (std::is_same_v<X, Vector3>) return x.x == y.x && x.y == y.y && x.z == y.z;
            else if constexpr (std::is_same_v<X, UDim>) return x.scale == y.scale && x.offset == y.offset;
            else if constexpr (std::is_same_v<X, UDim2>)
                return x.x.scale == y.x.scale && x.x.offset == y.x.offset &&
                       x.y.scale == y.y.scale && x.y.offset == y.y.offset;
            else if constexpr (std::is_same_v<X, Rect>)
                return x.min.x == y.min.x && x.min.y == y.min.y && x.max.x == y.max.x && x.max.y == y.max.y;
            else if constexpr (std::is_same_v<X, BrickColor>) return x.number == y.number;
            else if constexpr (std::is_same_v<X, Faces>) return x.mask == y.mask;
            else if constexpr (std::is_same_v<X, CFrame>)
                return x.pos.x == y.pos.x && x.pos.y == y.pos.y && x.pos.z == y.pos.z && x.rot == y.rot;
            else if constexpr (std::is_same_v<X, std::optional<PhysicalProperties>>)
                return x.has_value() == y.has_value() &&
                       (!x || (x->density == y->density && x->friction == y->friction &&
                               x->elasticity == y->elasticity));
            else if constexpr (std::is_same_v<X, EnumValue>) return x.value == y.value;
            else if constexpr (std::is_same_v<X, InstanceRef>) return x.ptr == y.ptr;
            else return false;
        },
        a);
}

}  // namespace

std::shared_ptr<Instance> Instance::create(std::string_view class_name, Access access) {
    const Reflection& r = Reflection::get();
    if (r.is_excluded(class_name))
        throw PropertyError{std::string(class_name) + " is not available in GoBlocks (offline engine)"};
    const api::ClassInfo* c = r.find_class(class_name);
    if (!c) throw PropertyError{"Unable to create an Instance of type \"" + std::string(class_name) + "\""};
    if (c->flags & api::Abstract)
        throw PropertyError{std::string(class_name) + " cannot be created: it is an abstract class"};
    if (access == Access::Script && (c->flags & api::NoCreate))
        throw PropertyError{std::string(class_name) + " cannot be created by scripts"};
    return std::shared_ptr<Instance>(new Instance(*c));
}

Instance::Instance(const api::ClassInfo& c) : class_(&c) {
    const Reflection& r = Reflection::get();
    for (const api::PropInfo* p : r.properties(c)) {
        Value v = r.default_value(*p);
        if (!std::holds_alternative<Nil>(v)) values_.emplace(p->name, std::move(v));
    }
    // A new instance is named after its class, as scripts expect.
    values_["Name"] = std::string(c.name);
}

bool Instance::is_a(std::string_view name) const { return Reflection::get().is_a(*class_, name); }

std::string Instance::name() const { return std::get<std::string>(values_.at("Name")); }

Instance* Instance::find_first_child(std::string_view n) const {
    for (const auto& c : children_)
        if (c->name() == n) return c.get();
    return nullptr;
}

void Instance::set_parent(Instance* new_parent) {
    if (new_parent == parent_) return;
    for (Instance* a = new_parent; a; a = a->parent_)
        if (a == this) throw PropertyError{"Attempt to set parent of " + name() + " would result in a circular reference"};
    std::shared_ptr<Instance> self = shared_from_this();  // keep alive while moving
    if (parent_) {
        auto& sib = parent_->children_;
        sib.erase(std::remove(sib.begin(), sib.end(), self), sib.end());
    }
    parent_ = new_parent;
    if (new_parent) new_parent->children_.push_back(self);
}

const api::PropInfo& Instance::require_prop(std::string_view prop) const {
    const api::PropInfo* p = Reflection::get().find_property(*class_, prop);
    if (!p) throw PropertyError{std::string(prop) + " is not a valid member of " + std::string(class_->name)};
    return *p;
}

Value Instance::get(std::string_view prop, Access access) const {
    if (prop == "ClassName") return std::string(class_->name);
    if (prop == "Parent") return InstanceRef{parent_};
    const api::PropInfo& p = require_prop(prop);
    if (access == Access::Script && (p.flags & api::NoScript))
        throw PropertyError{std::string(prop) + " is not a valid member of " + std::string(class_->name)};
    auto it = values_.find(p.name);
    return it == values_.end() ? Value{Nil{}} : it->second;
}

void Instance::validate(const api::PropInfo& p, const Value& v) const {
    const Reflection& r = Reflection::get();
    if (!r.type_matches(p, v))
        throw PropertyError{std::string("Invalid value for ") + class_->name + "." + p.name};
    using T = api::ValueType;
    if (p.type == T::Enum) {
        const auto& e = std::get<EnumValue>(v);
        const api::EnumInfo* info = r.find_enum(p.type_arg);
        bool ok = false;
        for (uint16_t i = 0; info && i < info->count; ++i) ok |= info->items[i].value == e.value;
        if (!ok) throw PropertyError{std::string("Invalid Enum.") + p.type_arg + " value for " + p.name};
    }
    if (p.type == T::Ref) {
        const auto& ref = std::get<InstanceRef>(v);
        if (ref.ptr && !ref.ptr->is_a(p.type_arg))
            throw PropertyError{std::string(p.name) + " must be a " + p.type_arg};
    }
}

void Instance::set(std::string_view prop, Value value, Access access) {
    if (prop == "ClassName") throw PropertyError{"ClassName is read-only"};
    if (prop == "Parent") {
        auto* ref = std::get_if<InstanceRef>(&value);
        if (!ref) throw PropertyError{"Parent must be an Instance or nil"};
        set_parent(ref->ptr);
        return;
    }
    const api::PropInfo& p = require_prop(prop);
    if (access == Access::Script && (p.flags & (api::ReadOnly | api::NoScript)))
        throw PropertyError{std::string("Unable to assign property ") + p.name + ". Property is read only"};
    // Numbers from Luau arrive as doubles; accept them for int properties.
    if (p.type == api::ValueType::Int)
        if (auto* d = std::get_if<double>(&value)) value = static_cast<int64_t>(*d);
    validate(p, value);
    values_[p.name] = std::move(value);
}

std::vector<const api::PropInfo*> Instance::modified_properties() const {
    const Reflection& r = Reflection::get();
    std::vector<const api::PropInfo*> out;
    for (const api::PropInfo* p : r.properties(*class_)) {
        if (p->flags & api::NoSave) continue;
        auto it = values_.find(p->name);
        if (it == values_.end()) continue;
        Value d = r.default_value(*p);
        if (std::string_view(p->name) == "Name") d = std::string(class_->name);
        if (!values_equal(it->second, d)) out.push_back(p);
    }
    return out;
}

}  // namespace goblocks
