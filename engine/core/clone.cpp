// Instance::clone: copying an instance and its descendants. Kept apart from
// instance.cpp because it has its own rules (Archivable, moving references
// that point inside the copy).
#include <unordered_map>
#include <utility>

#include "instance.hpp"

namespace goblocks {
namespace {

bool archivable(const Instance& i) {
    Value v = i.get("Archivable", Access::Engine);
    auto* b = std::get_if<bool>(&v);
    return !b || *b;
}

}  // namespace

std::shared_ptr<Instance> Instance::copy_alone() const {
    std::shared_ptr<Instance> copy(new Instance(*class_));  // new id
    copy->values_ = values_;
    copy->attributes_ = attributes_;
    if (preserved_) copy->preserved_ = std::make_unique<PreservedData>(*preserved_);
    copy->engine_data_ = engine_data_;  // immutable, so shared
    return copy;
}

std::shared_ptr<Instance> Instance::clone(Access access) const {
    const bool follow_archivable = access == Access::Script;
    if (follow_archivable && !archivable(*this)) return nullptr;

    std::shared_ptr<Instance> root = copy_alone();
    std::unordered_map<const Instance*, Instance*> copy_of{{this, root.get()}};
    // A work list instead of recursion, like the destructor. The copy is no
    // deeper than the original, so kMaxTreeDepth still holds; children are
    // linked directly because a detached copy has nobody to notify yet.
    std::vector<std::pair<const Instance*, Instance*>> pending{{this, root.get()}};
    while (!pending.empty()) {
        auto [original, copy] = pending.back();
        pending.pop_back();
        for (const auto& child : original->children_) {
            if (follow_archivable && !archivable(*child)) continue;
            std::shared_ptr<Instance> child_copy = child->copy_alone();
            child_copy->parent_ = copy;
            copy->children_.push_back(child_copy);
            copy_of.emplace(child.get(), child_copy.get());
            pending.emplace_back(child.get(), child_copy.get());
        }
    }

    // A reference to something inside the copied subtree now points at its
    // copy; one to anything outside keeps pointing where it did.
    for (auto& [original, copy] : copy_of)
        for (auto& [name, value] : copy->values_)
            if (auto* ref = std::get_if<InstanceRef>(&value))
                if (auto it = copy_of.find(ref->get()); it != copy_of.end()) *ref = InstanceRef{it->second};
    return root;
}

}  // namespace goblocks
