// The object every GoBlocks thing is made of: a named node in a tree whose
// properties come from the generated class database.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "instance_id.hpp"
#include "preserved.hpp"
#include "reflection.hpp"
#include "signal.hpp"

namespace goblocks {

// Deepest a tree may be, in levels: a root is level 1, so an instance can
// have at most kMaxTreeDepth - 1 ancestors. Keeps any recursive code
// (scripts, editor panels, file readers) far from the stack limit. The place
// file reader uses this same constant, so any tree the engine allows can be
// saved and loaded again.
inline constexpr int kMaxTreeDepth = 4096;

// Data another engine module keeps on an instance that has no property type,
// such as the geometry of a union (engine/modeling). Core never looks inside
// it. It is shared, not copied, by clone, so it must never change after it is
// set: replace it with set_engine_data instead.
struct EngineData {
    virtual ~EngineData() = default;
};

class Instance : public std::enable_shared_from_this<Instance> {
public:
    // Frees the subtree without recursion, so a deep tree cannot overflow
    // the stack. Children still referenced elsewhere are detached.
    ~Instance();
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;

    // Creates a new instance of a class. Throws PropertyError for unknown,
    // abstract or offline-excluded classes; Access::Script also refuses
    // classes marked nocreate (services, Player).
    static std::shared_ptr<Instance> create(std::string_view class_name,
                                            Access access = Access::Script);

    const api::ClassInfo& class_info() const { return *class_; }
    std::string_view class_name() const { return class_->name; }
    bool is_a(std::string_view class_name) const;

    std::string name() const;
    Instance* parent() const { return parent_; }
    const std::vector<std::shared_ptr<Instance>>& children() const { return children_; }
    Instance* find_first_child(std::string_view name) const;

    // Moves this instance under new_parent (nullptr detaches it). A parent
    // keeps its children alive. Throws PropertyError on cycles and when the
    // result would be deeper than kMaxTreeDepth.
    void set_parent(Instance* new_parent);

    // Property access by name. "Parent" and "ClassName" are handled here
    // too, so scripts and files see one uniform interface.
    Value get(std::string_view prop, Access access = Access::Script) const;
    void set(std::string_view prop, Value value, Access access = Access::Script);

    // Saved properties whose value differs from the class default: what a
    // place file needs to store.
    std::vector<const api::PropInfo*> modified_properties() const;

    // ---- Copying (Instance:Clone) ----
    // A detached copy of this instance and its descendants: properties,
    // attributes, preserved file data and engine data, but no connections
    // and a new id. References that point inside the copied subtree are
    // moved to the copies (a Model's PrimaryPart points at the copied part).
    // Access::Script follows Archivable as scripts expect: it returns nullptr
    // when this instance is not Archivable and leaves out descendants that
    // are not. Access::Engine copies everything. Implemented in clone.cpp.
    std::shared_ptr<Instance> clone(Access access = Access::Script) const;

    // ---- Engine data (see EngineData) ----
    const std::shared_ptr<const EngineData>& engine_data() const { return engine_data_; }
    void set_engine_data(std::shared_ptr<const EngineData> data) { engine_data_ = std::move(data); }

    // ---- Identity and preserved file data (used by engine/formats) ----
    // Every instance gets a random permanent ID when it is created. File
    // loaders call set_id to restore the saved one; nothing else should.
    InstanceId id() const { return id_; }
    void set_id(InstanceId id) { id_ = id; }
    // Unknown classes and properties read from a file, kept so a save writes
    // them back. Null for almost every instance, so most stay small.
    const PreservedData* preserved() const { return preserved_.get(); }
    PreservedData& preserved_data();

    // ---- Change signals (Instance.Changed, GetPropertyChangedSignal) ----
    // Both fire after the new value is stored, and only when it differs
    // from the old one. Changed passes the property name.
    Signal<const std::string&>& changed() { return changed_; }
    // Throws PropertyError if the class has no such property. Signals are
    // made on first request so instances nobody listens to stay small.
    Signal<>& property_changed_signal(std::string_view prop);

    // ---- Tree signals (ChildAdded, ChildRemoved) ----
    // Fired by set_parent on the old and new parent, after the move and
    // before the child's own Changed("Parent"). Undo history uses ChildAdded
    // to notice instances entering a place it watches. If a ChildRemoved
    // handler moves the child again, the outer move fires nothing more: the
    // inner one already reported where the child really went.
    Signal<Instance*>& child_added() { return child_added_; }
    Signal<Instance*>& child_removed() { return child_removed_; }

    // ---- Attributes (SetAttribute, GetAttribute, GetAttributes) ----
    // Typed custom data any instance can carry. Setting Nil removes the
    // attribute. Throws PropertyError for bad names or unsupported types.
    // Implemented in attributes.cpp.
    void set_attribute(std::string_view name, Value value);
    Value get_attribute(std::string_view name) const;  // Nil if absent
    // Sorted by name so files and the Properties panel list them the same
    // way every time.
    const std::map<std::string, Value, std::less<>>& attributes() const { return attributes_; }
    // AttributeChanged passes the attribute name.
    Signal<const std::string&>& attribute_changed() { return attribute_changed_; }
    // GetAttributeChangedSignal. Throws PropertyError for an invalid name.
    Signal<>& attribute_changed_signal(std::string_view name);

    // ---- Tags (AddTag, RemoveTag, HasTag, GetTags) ----
    // Kept in the hidden Tags property, so saving, Clone and undo carry
    // them. Implemented in tags.cpp. add_tag throws PropertyError for a tag
    // with a line break (the stored separator).
    std::vector<std::string> tags() const;
    bool has_tag(std::string_view tag) const;
    void add_tag(std::string_view tag);
    void remove_tag(std::string_view tag);

    // ---- Tree-wide signals (DescendantAdded, DescendantRemoving) ----
    // Fired on every ancestor of a moved instance, for it and for each of
    // its descendants, after ChildAdded or ChildRemoved. Unlike the
    // reference engine, DescendantRemoving fires after the move, so a
    // handler sees the new Parent.
    Signal<Instance*>& descendant_added() { return descendant_added_; }
    Signal<Instance*>& descendant_removing() { return descendant_removing_; }
    // Fired on an instance and every ancestor when a tag is added to or
    // removed from it (who, tag, added). CollectionService listens at the
    // root.
    Signal<Instance*, const std::string&, bool>& tag_changed_below() { return tag_changed_below_; }

private:
    explicit Instance(const api::ClassInfo& c);
    // Fires tag_changed_below for each tag that differs from old_text.
    void announce_tag_changes(const std::string& old_text);
    // `from` and its ancestors that have descendant_added (or _removing)
    // handlers.
    static std::vector<std::shared_ptr<Instance>> listening_ancestors(Instance* from, bool added);
    // Fires descendant_added or descendant_removing on `ancestors` for this
    // instance and its subtree.
    void announce_subtree(const std::vector<std::shared_ptr<Instance>>& ancestors, bool added);
    const api::PropInfo& require_prop(std::string_view prop) const;
    void validate(const api::PropInfo& p, const Value& v) const;
    // Turns a valid value into what the engine stores (part colours to 8
    // bits, names cut to 100 bytes).
    void normalize(const api::PropInfo& p, Value& value) const;
    void fire_property_changed(const std::string& prop);
    // Keeps properties that mirror each other (BrickColor and Color) in
    // step after `prop` changed. Returns the other property's name if it
    // changed too, so the caller can fire its events.
    const char* update_linked_property(std::string_view prop);
    // Same idea for a part's pose: CFrame, Position and Orientation are
    // three views of one transform. Fills `changed` with the names of the
    // other properties that moved (at most two, then null).
    void update_pose_links(std::string_view prop, const char* (&changed)[2]);
    // A copy of this one instance's own state, with no tree around it.
    std::shared_ptr<Instance> copy_alone() const;
    // Levels below this instance: 0 for a leaf.
    int subtree_height() const;

    const api::ClassInfo* class_;
    Instance* parent_ = nullptr;
    std::vector<std::shared_ptr<Instance>> children_;
    std::unordered_map<std::string_view, Value> values_;  // keys point into the static tables
    std::map<std::string, Value, std::less<>> attributes_;
    InstanceId id_ = InstanceId::generate();
    std::unique_ptr<PreservedData> preserved_;
    std::shared_ptr<const EngineData> engine_data_;

    Signal<const std::string&> changed_;
    Signal<const std::string&> attribute_changed_;
    Signal<Instance*> child_added_;
    Signal<Instance*> child_removed_;
    Signal<Instance*> descendant_added_;
    Signal<Instance*> descendant_removing_;
    Signal<Instance*, const std::string&, bool> tag_changed_below_;
    // Keyed by name; std::map nodes never move, so references stay valid.
    std::map<std::string, Signal<>, std::less<>> property_signals_;
    std::map<std::string, Signal<>, std::less<>> attribute_signals_;
};

}  // namespace goblocks
