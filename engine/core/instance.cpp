#include "instance.hpp"

#include "brickcolor.hpp"
#include "lighting.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace goblocks {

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

PreservedData& Instance::preserved_data() {
    if (!preserved_) preserved_ = std::make_unique<PreservedData>();
    return *preserved_;
}

Instance::~Instance() {
    // Taking the children out before they die means each one's destructor
    // finds an empty list, so freeing a subtree never recurses.
    std::vector<std::shared_ptr<Instance>> pending = std::exchange(children_, {});
    while (!pending.empty()) {
        std::shared_ptr<Instance> child = std::move(pending.back());
        pending.pop_back();
        child->parent_ = nullptr;  // never leave a pointer to a dead parent
        if (child.use_count() == 1) {  // we hold the last reference: it dies next
            for (auto& grandchild : child->children_) pending.push_back(std::move(grandchild));
            child->children_.clear();
        }
    }
}

InstanceRef::InstanceRef(Instance* p) {
    if (p) weak_ = p->weak_from_this();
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
    int parent_depth = 0;  // ancestors new_parent has
    for (Instance* a = new_parent; a; a = a->parent_) {
        if (a == this)
            throw PropertyError{a == new_parent ? "Attempt to set " + name() + " as its own parent"
                                                : "Attempt to set parent of " + name() +
                                                      " would result in a circular reference"};
        if (a != new_parent) ++parent_depth;
    }
    // Levels from the root down to the deepest node being moved.
    if (new_parent && parent_depth + 2 + subtree_height() > kMaxTreeDepth)
        throw PropertyError{"Cannot parent " + name() + ": the tree would be deeper than " +
                            std::to_string(kMaxTreeDepth) + " levels"};
    std::shared_ptr<Instance> self = shared_from_this();  // keep alive while moving
    // Hold the old parent too: a ChildRemoved handler may release it.
    std::shared_ptr<Instance> old_parent = parent_ ? parent_->shared_from_this() : nullptr;
    std::shared_ptr<Instance> keep_new_parent = new_parent ? new_parent->shared_from_this() : nullptr;
    std::vector<std::shared_ptr<Instance>> old_ancestors = listening_ancestors(parent_, false);
    if (old_parent) {
        auto& sib = old_parent->children_;
        sib.erase(std::remove(sib.begin(), sib.end(), self), sib.end());
    }
    parent_ = new_parent;
    if (new_parent) new_parent->children_.push_back(self);
    // The tree is fully updated before any handler runs, so handlers see a
    // consistent place whatever order they were connected in.
    if (old_parent) old_parent->child_removed_.fire(this);
    // A ChildRemoved handler may have moved this instance again; that
    // nested set_parent already fired the events for where it ended up.
    if (parent_ != new_parent) return;
    announce_subtree(old_ancestors, false);
    if (parent_ != new_parent) return;
    if (new_parent) new_parent->child_added_.fire(this);
    if (parent_ != new_parent) return;
    announce_subtree(listening_ancestors(parent_, true), true);
    if (parent_ != new_parent) return;
    fire_property_changed("Parent");
}

std::vector<std::shared_ptr<Instance>> Instance::listening_ancestors(Instance* from, bool added) {
    // Only ancestors with handlers, held so a handler can't free them. Most
    // have none, which keeps moves in deep trees cheap.
    std::vector<std::shared_ptr<Instance>> out;
    for (Instance* a = from; a; a = a->parent_)
        if ((added ? a->descendant_added_ : a->descendant_removing_).connection_count() > 0)
            out.push_back(a->shared_from_this());
    return out;
}

void Instance::announce_subtree(const std::vector<std::shared_ptr<Instance>>& ancestors, bool added) {
    if (ancestors.empty()) return;
    // The subtree in tree order, held so handlers can't free it mid-walk.
    std::vector<std::shared_ptr<Instance>> subtree{shared_from_this()};
    for (size_t i = 0; i < subtree.size(); ++i)
        for (const auto& c : subtree[i]->children_) subtree.push_back(c);
    for (const auto& d : subtree)
        for (const auto& a : ancestors) (added ? a->descendant_added_ : a->descendant_removing_).fire(d.get());
}

int Instance::subtree_height() const {
    // Level by level instead of recursively, for the same reason as the
    // destructor. Bounded by kMaxTreeDepth because every tree is.
    int height = 0;
    std::vector<const Instance*> level{this}, next;
    for (;;) {
        next.clear();
        for (const Instance* i : level)
            for (const auto& c : i->children_) next.push_back(c.get());
        if (next.empty()) return height;
        ++height;
        level.swap(next);
    }
}

Signal<>& Instance::property_changed_signal(std::string_view prop) {
    if (prop != "Parent" && prop != "ClassName" && !Reflection::get().find_property(*class_, prop))
        throw PropertyError{std::string(prop) + " is not a valid property name."};
    auto it = property_signals_.find(prop);
    if (it == property_signals_.end()) it = property_signals_.try_emplace(std::string(prop)).first;
    return it->second;
}

void Instance::fire_property_changed(const std::string& prop) {
    // A handler may drop the last reference to this instance (for example
    // by unparenting it); hold one until both signals are done.
    std::shared_ptr<Instance> keep_alive = shared_from_this();
    if (auto it = property_signals_.find(prop); it != property_signals_.end()) it->second.fire();
    changed_.fire(prop);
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
        Instance* target = std::get<InstanceRef>(v).get();
        if (target && !target->is_a(p.type_arg))
            throw PropertyError{std::string(p.name) + " must be a " + p.type_arg};
    }
}

void Instance::set(std::string_view prop, Value value, Access access) {
    if (prop == "ClassName") throw PropertyError{"ClassName is read-only"};
    if (prop == "Parent") {
        auto* ref = std::get_if<InstanceRef>(&value);
        if (!ref) throw PropertyError{"Parent must be an Instance or nil"};
        set_parent(ref->get());
        return;
    }
    const api::PropInfo& p = require_prop(prop);
    if (access == Access::Script && (p.flags & (api::ReadOnly | api::NoScript)))
        throw PropertyError{std::string("Unable to assign property ") + p.name + ". Property is read only"};
    // Numbers from Luau arrive as doubles; accept them for int properties.
    if (p.type == api::ValueType::Int)
        if (auto* d = std::get_if<double>(&value)) value = static_cast<int64_t>(*d);
    validate(p, value);
    normalize(p, value);
    Value& slot = values_[p.name];
    bool changed = !values_equal(slot, value);  // no change, no event
    std::string old_tags;
    if (changed && p.name == std::string_view("Tags")) if (auto* t = std::get_if<std::string>(&slot)) old_tags = *t;
    if (changed) slot = std::move(value);
    // The link runs even when this value is unchanged: writing a part's
    // current BrickColor again still resets a custom Color to that entry.
    // Store the linked property before any handler runs, so handlers never
    // see the two halves disagree; then announce what actually changed.
    const char* linked = update_linked_property(p.name);
    const char* pose[2] = {nullptr, nullptr};
    update_pose_links(p.name, pose);
    // A handler of the first event may drop the last reference to this
    // instance; hold one until the second event has fired too.
    std::shared_ptr<Instance> keep_alive = shared_from_this();
    // Studio announces a part's BrickColor before its Color when Color is
    // set; for everything else the property set comes first.
    if (linked && prop == "Color") {
        fire_property_changed(linked);
        if (changed) fire_property_changed(p.name);
        return;
    }
    if (changed) fire_property_changed(p.name);
    if (changed && p.name == std::string_view("Tags")) announce_tag_changes(old_tags);
    if (linked) fire_property_changed(linked);
    for (const char* name : pose)
        if (name) fire_property_changed(name);
}

void Instance::normalize(const api::PropInfo& p, Value& value) const {
    // Values the engine stores differently from what was written, as
    // measured in Studio (research/studio-observations.md).
    std::string_view name = p.name;
    if (auto* bc = std::get_if<BrickColor>(&value)) {
        // An unknown number becomes the default, as BrickColor.new does.
        if (!find_brick_color(bc->number)) bc->number = kDefaultBrickColor;
    } else if (name == "Name") {
        // Cut at a NUL byte and to 100 bytes, without splitting a UTF-8
        // character (continuation bytes are 10xxxxxx).
        auto& s = std::get<std::string>(value);
        if (auto nul = s.find('\0'); nul != std::string::npos) s.resize(nul);
        if (s.size() > 100) {
            // A UTF-8 character is at most 4 bytes, so walk back at most 3;
            // invalid text made only of continuation bytes is cut at 100.
            size_t cut = 100;
            while (cut > 97 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
            if ((static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) cut = 100;
            s.resize(cut);
        }
    } else if (name == "Color" && is_a("BasePart")) {
        if (auto* c = std::get_if<Color3>(&value)) *c = quantize_part_color(*c);
    } else if (name == "ClockTime" && is_a("Lighting")) {
        auto& h = std::get<double>(value);
        h = normalize_clock_time(h);
    } else if (name == "TimeOfDay" && is_a("Lighting")) {
        auto& s = std::get<std::string>(value);
        const auto h = parse_time_of_day(s);
        if (!h) throw PropertyError{"TimeOfDay must be a time such as \"14:30:00\", not \"" + s + "\""};
        s = format_time_of_day(*h);
    }
}

const char* Instance::update_linked_property(std::string_view prop) {
    // A part's BrickColor and Color are two views of one colour. BrickColor
    // sets Color to its exact RGB; Color keeps its (8-bit) value and moves
    // BrickColor to the nearest named colour.
    // Name first: set is a hot path (cameras and physics write CFrame every
    // frame) and the class walk in is_a costs more than a string compare.
    // Lighting's ClockTime (hours) and TimeOfDay ("HH:MM:SS") are two views
    // of one clock; ClockTime is the one saved.
    if ((prop == "ClockTime" || prop == "TimeOfDay") && is_a("Lighting")) {
        const bool from_clock = prop == "ClockTime";
        const char* other = from_clock ? "TimeOfDay" : "ClockTime";
        Value v = from_clock ? Value{format_time_of_day(std::get<double>(values_.at("ClockTime")))}
                             : Value{*parse_time_of_day(std::get<std::string>(values_.at("TimeOfDay")))};
        const api::PropInfo& p = require_prop(other);
        Value& slot = values_[p.name];
        if (values_equal(slot, v)) return nullptr;
        slot = std::move(v);
        return p.name;
    }
    if (prop != "BrickColor" && prop != "Color") return nullptr;
    if (!is_a("BasePart")) return nullptr;
    const char* other = nullptr;
    Value v;
    if (prop == "BrickColor") {
        other = "Color";
        v = brick_color_rgb(std::get<BrickColor>(values_.at("BrickColor")));
    } else if (prop == "Color") {
        other = "BrickColor";
        v = nearest_brick_color(std::get<Color3>(values_.at("Color")));
    } else {
        return nullptr;
    }
    const api::PropInfo& p = require_prop(other);  // gives the stable key
    Value& slot = values_[p.name];
    if (values_equal(slot, v)) return nullptr;
    slot = std::move(v);
    return p.name;
}

namespace {

constexpr float kDegrees = 57.29577951308232f;

// Orientation is the part's rotation as Y, X, Z angles in degrees, applied
// as R = Ry * Rx * Rz (the same order CFrame.fromOrientation uses). The
// matrix is row-major: rot[3 * row + column]. With c and s for the cosine
// and sine of each angle, R is
//
//      cy cz + sy sx sz    -cy sz + sy sx cz     sy cx
//      cx sz                cx cz               -sx
//     -sy cz + cy sx sz     sy sz + cy sx cz     cy cx
//
// Away from X = +-90 the angles read straight off the last column and the
// middle row. At X = +-90 (gimbal lock) cx is 0, so those four entries
// vanish: Y and Z then turn about the same axis and the matrix only holds
// their combination, Y - Z at +90 and Y + Z at -90, in its corners
// (rot[0] is its cosine and -rot[6] its sine). Reading Y and Z from the
// vanished entries there gave angles for a different rotation.
//
// So within kNearLock of +-90, Y comes from the corners instead. Z still
// comes from the middle row while that is above rounding error, and is 0
// below kLock, which is the usual way to split the two at the lock. The
// thresholds were chosen by measurement (tests/test_properties.cpp sweeps
// them): rebuilding the rotation from the angles stays within 1e-4 of the
// matrix everywhere. engine/script/types/math.cpp holds the same maths in
// radians for CFrame:ToOrientation; keep the two in step.
constexpr double kNearLock = 1e-2;  // cos X below this: within about 0.6 degrees of +-90
constexpr double kLock = 1e-5;      // cos X below this: Z is lost in rounding error

Vector3 orientation_of(const CFrame& cf) {
    const auto& m = cf.rot;
    // cos X from the last column rather than asin of the sine: the sine is
    // flat near +-90, so asin alone turned 89.99 degrees into 90.
    double cos_x = std::hypot(double(m[2]), double(m[8]));
    double x = std::atan2(-double(m[5]), cos_x);
    double y, z;
    if (cos_x > kNearLock) {
        y = std::atan2(double(m[2]), double(m[8]));
        z = std::atan2(double(m[3]), double(m[4]));
    } else {
        z = cos_x > kLock ? std::atan2(double(m[3]), double(m[4])) : 0.0;
        double sign = m[5] < 0 ? 1.0 : -1.0;  // +1 at X = +90, -1 at X = -90
        double y_minus_signed_z = std::atan2(-double(m[6]), double(m[0]));
        // remainder brings the sum back into -180..180 degrees.
        y = std::remainder(y_minus_signed_z + sign * z, 2 * 3.14159265358979323846);
    }
    return {float(x * kDegrees), float(y * kDegrees), float(z * kDegrees)};
}

std::array<float, 9> rotation_from_orientation(const Vector3& deg) {
    float rx = deg.x / kDegrees, ry = deg.y / kDegrees, rz = deg.z / kDegrees;
    float cx = std::cos(rx), sx = std::sin(rx), cy = std::cos(ry), sy = std::sin(ry);
    float cz = std::cos(rz), sz = std::sin(rz);
    // Ry * Rx * Rz written out.
    return {cy * cz + sy * sx * sz, -cy * sz + sy * sx * cz, sy * cx,
            cx * sz,                cx * cz,                 -sx,
            -sy * cz + cy * sx * sz, sy * sz + cy * sx * cz, cy * cx};
}

}  // namespace

void Instance::update_pose_links(std::string_view prop, const char* (&changed)[2]) {
    // Name first: CFrame is written every frame by physics and cameras.
    if (prop != "CFrame" && prop != "Position" && prop != "Orientation") return;
    if (!is_a("BasePart") && !is_a("Attachment")) return;
    CFrame cf = std::get<CFrame>(values_.at("CFrame"));
    Value* position = &values_.at("Position");
    Value* orientation = &values_.at("Orientation");
    int n = 0;
    if (prop == "Position") {
        cf.pos = std::get<Vector3>(*position);
        values_["CFrame"] = cf;
        changed[n++] = "CFrame";
    } else if (prop == "Orientation") {
        cf.rot = rotation_from_orientation(std::get<Vector3>(*orientation));
        values_["CFrame"] = cf;
        changed[n++] = "CFrame";
        // Read back the normalised angles, as Studio shows them.
        Value norm = orientation_of(cf);
        if (!values_equal(*orientation, norm, 1e-4)) {
            *orientation = norm;
        }
    } else {  // CFrame
        Value pos = cf.pos, ori = orientation_of(cf);
        if (!values_equal(*position, pos)) { *position = pos; changed[n++] = "Position"; }
        if (!values_equal(*orientation, ori, 1e-4)) { *orientation = ori; changed[n++] = "Orientation"; }
    }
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
        if (!values_equal(it->second, d, 1e-6)) out.push_back(p);
    }
    return out;
}

}  // namespace goblocks
