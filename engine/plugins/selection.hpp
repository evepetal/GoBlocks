// The Selection service: which instances the user has selected. The editor
// (Explorer, viewport, Properties) and plugins share this one list, so a
// plugin that calls Selection:Set() changes what the Explorer highlights and
// a click in the viewport fires the plugin's SelectionChanged.
//
// Behaviour follows the Selection reference page: Get returns the selected
// instances in the order they were selected, Set replaces the list, Add and
// Remove change it in place, and SelectionChanged fires only when the set of
// selected instances really changed. It carries no arguments; handlers call
// get().
#pragma once

#include <memory>
#include <span>
#include <vector>

#include "engine/core/instance.hpp"

namespace goblocks {

class Selection {
public:
    // Only instances under `root` (the place's DataModel) can stay selected.
    explicit Selection(std::shared_ptr<Instance> root);

    // The selected instances that are still in the place, oldest first.
    std::vector<std::shared_ptr<Instance>> get() const;
    std::size_t size() const { return get().size(); }
    bool empty() const { return size() == 0; }
    bool contains(const Instance& inst) const;

    // Replaces the selection. Duplicates and instances outside the place are
    // dropped. Fires SelectionChanged unless the same instances were already
    // selected, whatever their order.
    void set(std::span<const std::shared_ptr<Instance>> list);
    // Appends instances not yet selected. Fires if any were added.
    void add(std::span<const std::shared_ptr<Instance>> list);
    // Unselects these. Fires if any were selected.
    void remove(std::span<const std::shared_ptr<Instance>> list);
    void clear() { set({}); }

    // Single-instance helpers for editor clicks. toggle() is Ctrl+click.
    void set_one(const std::shared_ptr<Instance>& inst);
    void toggle(const std::shared_ptr<Instance>& inst);

    // Drops instances that left the place (deleted, or moved out of the
    // DataModel) and fires SelectionChanged if any did. get() already hides
    // them, so this only matters for the event: the editor calls it once a
    // frame so plugins hear about deselection by delete. Watching every
    // ancestor of every selected instance for reparents would do the same
    // without polling, but costs a connection per ancestor and is easy to
    // get wrong; a once-a-frame walk up a few parents is cheap.
    void prune();

    Signal<>& selection_changed() { return selection_changed_; }

private:
    bool in_place(const Instance& inst) const;

    std::shared_ptr<Instance> root_;
    // Weak, so selecting something never keeps it alive. Undo history keeps
    // deleted instances alive anyway, which is why in_place() is the real
    // test and expiry is only a second one.
    std::vector<std::weak_ptr<Instance>> items_;
    Signal<> selection_changed_;
};

}  // namespace goblocks
