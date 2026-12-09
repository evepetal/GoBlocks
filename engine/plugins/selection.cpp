// Selection service. See selection.hpp.
#include "selection.hpp"

#include <algorithm>
#include <unordered_set>

namespace goblocks {

Selection::Selection(std::shared_ptr<Instance> root) : root_(std::move(root)) {}

bool Selection::in_place(const Instance& inst) const {
    for (const Instance* p = &inst; p; p = p->parent())
        if (p == root_.get()) return true;
    return false;
}

std::vector<std::shared_ptr<Instance>> Selection::get() const {
    std::vector<std::shared_ptr<Instance>> out;
    out.reserve(items_.size());
    for (const auto& w : items_)
        if (auto s = w.lock(); s && in_place(*s)) out.push_back(std::move(s));
    return out;
}

bool Selection::contains(const Instance& inst) const {
    if (!in_place(inst)) return false;
    return std::any_of(items_.begin(), items_.end(), [&](const auto& w) { return w.lock().get() == &inst; });
}

void Selection::set(std::span<const std::shared_ptr<Instance>> list) {
    std::vector<std::weak_ptr<Instance>> next;
    std::unordered_set<const Instance*> seen;
    for (const auto& inst : list)
        if (inst && in_place(*inst) && seen.insert(inst.get()).second) next.push_back(inst);

    std::unordered_set<const Instance*> before;
    for (const auto& inst : get()) before.insert(inst.get());
    items_ = std::move(next);
    if (before != seen) selection_changed_.fire();
}

void Selection::add(std::span<const std::shared_ptr<Instance>> list) {
    // A set of what is already selected keeps adding n instances O(n), not
    // O(n²): select-all on a big place passes tens of thousands.
    std::unordered_set<const Instance*> have;
    have.reserve(items_.size() + list.size());
    for (const auto& w : items_)
        if (auto s = w.lock()) have.insert(s.get());
    bool added = false;
    for (const auto& inst : list) {
        if (!inst || !in_place(*inst) || !have.insert(inst.get()).second) continue;
        items_.push_back(inst);
        added = true;
    }
    if (added) selection_changed_.fire();
}

void Selection::remove(std::span<const std::shared_ptr<Instance>> list) {
    std::unordered_set<const Instance*> drop;
    for (const auto& inst : list)
        if (inst) drop.insert(inst.get());
    bool removed = false;
    std::erase_if(items_, [&](const auto& w) {
        auto s = w.lock();
        if (!s || !drop.count(s.get())) return false;
        removed = true;
        return true;
    });
    if (removed) selection_changed_.fire();
}

void Selection::set_one(const std::shared_ptr<Instance>& inst) {
    if (inst) set(std::span(&inst, 1));
    else clear();
}

void Selection::toggle(const std::shared_ptr<Instance>& inst) {
    if (!inst) return;
    if (contains(*inst)) remove(std::span(&inst, 1));
    else add(std::span(&inst, 1));
}

void Selection::prune() {
    const auto before = items_.size();
    std::erase_if(items_, [&](const auto& w) {
        auto s = w.lock();
        return !s || !in_place(*s);
    });
    if (items_.size() != before) selection_changed_.fire();
}

}  // namespace goblocks
