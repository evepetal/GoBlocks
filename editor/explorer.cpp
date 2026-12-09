// Explorer panel: the place's instance tree, with search, selection and
// drag-and-drop reparenting.
#include "editor.hpp"

#include <imgui.h>

#include <algorithm>

#include "style.hpp"

namespace goblocks::editor {

namespace {
bool subtree_matches(Instance* inst, const char* search) {
    if (contains_ci(inst->name(), search)) return true;
    for (const auto& c : inst->children())
        if (subtree_matches(c.get(), search)) return true;
    return false;
}

// True when `ancestor` is `inst` or one of its parents.
bool is_self_or_ancestor(const Instance* ancestor, const Instance* inst) {
    for (; inst; inst = inst->parent())
        if (inst == ancestor) return true;
    return false;
}
// True when `target` is somewhere under `root`. Compares pointers only and
// never follows `target`, so it is safe for one that may have been destroyed.
bool tree_contains(const Instance* root, const Instance* target) {
    if (root == target) return true;
    for (const auto& c : root->children())
        if (tree_contains(c.get(), target)) return true;
    return false;
}
}  // namespace

// What a drop moves: the whole selection when the dragged row is part of it,
// otherwise only the dragged row. Leaves out services (they cannot move),
// anything that would end up inside itself, anything already under `target`,
// and rows whose ancestor is also moving (they travel with it).
std::vector<Instance*> Editor::drag_movers(Instance* dragged, Instance* target) const {
    std::vector<Instance*> wanted = is_selected(dragged) ? selection_ : std::vector<Instance*>{dragged};
    auto travels_with_ancestor = [&](Instance* i) {
        for (Instance* p = i->parent(); p; p = p->parent())
            if (std::find(wanted.begin(), wanted.end(), p) != wanted.end()) return true;
        return false;
    };
    std::vector<Instance*> movers;
    for (Instance* i : wanted) {
        if (i == game_.get() || i->parent() == game_.get()) continue;  // services stay
        if (is_self_or_ancestor(i, target)) continue;                   // would become its own child
        if (i->parent() == target || travels_with_ancestor(i)) continue;
        movers.push_back(i);
    }
    return movers;
}

void Editor::draw_explorer_node(Instance* inst) {
    if (explorer_search_[0] && !subtree_matches(inst, explorer_search_)) return;
    explorer_rows_.push_back(inst);
    ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
                           ImGuiTreeNodeFlags_OpenOnDoubleClick;
    if (inst->children().empty()) f |= ImGuiTreeNodeFlags_Leaf;
    if (is_selected(inst)) f |= ImGuiTreeNodeFlags_Selected;
    // Searching opens every match; so does selecting something from outside
    // the Explorer (a click in the 3D view), so the row can be seen.
    if (explorer_search_[0] || (explorer_reveal_ && explorer_reveal_ != inst && is_self_or_ancestor(inst, explorer_reveal_)))
        ImGui::SetNextItemOpen(true);
    const bool open = ImGui::TreeNodeEx(inst, f, "%s", inst->name().c_str());
    if (inst == explorer_reveal_) {
        if (!ImGui::IsItemVisible()) ImGui::SetScrollHereY();
        explorer_reveal_ = nullptr;
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !is_selected(inst)) select(inst, false);
    if (ImGui::BeginPopupContextItem()) {
        draw_object_menu_items();
        ImGui::EndPopup();
    }
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        if (ImGui::GetIO().KeyShift && explorer_anchor_) explorer_range_to_ = inst;  // resolved once all rows are known
        else {
            select(inst, ImGui::GetIO().KeyCtrl);
            explorer_anchor_ = inst;
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", std::string(inst->class_name()).c_str());
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) open_script(inst);  // scripts only
    if (inst->parent() != game_.get() && ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload("GB_INSTANCE", &inst, sizeof inst);
        const size_t n = is_selected(inst) ? selection_.size() : 1;
        if (n > 1) ImGui::Text("Move %zu objects", n);
        else ImGui::Text("Move %s", inst->name().c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        // The payload is only a pointer: it is read after the mouse is
        // released, so an undo or a plugin may have removed the object in
        // the meantime. Ignore the drop unless it is still in the place.
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("GB_INSTANCE")) {
            Instance* dragged = *static_cast<Instance* const*>(p->Data);
            const auto movers = tree_contains(game_.get(), dragged) ? drag_movers(dragged, inst)
                                                                    : std::vector<Instance*>{};
            size_t moved = 0;
            try {
                for (Instance* m : movers) {
                    m->set_parent(inst);
                    ++moved;
                }
            } catch (const PropertyError& e) {
                log(LogLine::Error, e.message);
            }
            // Also after a failure part-way: whatever moved must be undoable.
            if (moved > 0)
                checkpoint(moved == 1 ? "Move " + movers[0]->name() : "Move " + std::to_string(moved) + " objects");
        }
        ImGui::EndDragDropTarget();
    }
    if (open) {
        // Copy: a drop inside this loop can change the child list.
        auto kids = inst->children();
        for (const auto& c : kids) draw_explorer_node(c.get());
        ImGui::TreePop();
    }
}

void Editor::draw_explorer() {
    if (ImGui::Begin(kExplorer, &show_explorer_)) {
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##search", "Search", explorer_search_, sizeof explorer_search_);
        // A selection changed somewhere else (the 3D view, a plugin): show it.
        if (selection_ != explorer_seen_selection_ && !selection_.empty()) explorer_reveal_ = selection_.back();
        explorer_seen_selection_ = selection_;
        explorer_rows_.clear();
        explorer_range_to_ = nullptr;
        ImGui::BeginChild("tree");
        auto services = game_->children();
        for (const auto& s : services) {
            // Services the editor adds for plugins (Selection,
            // ChangeHistoryService) are not part of the place: hidden, as in Studio.
            if (s->class_name() == "Selection" || s->class_name() == "ChangeHistoryService") continue;
            draw_explorer_node(s.get());
        }
        ImGui::EndChild();
        explorer_reveal_ = nullptr;  // its row was hidden by a search, or is gone
        // Shift-click: select every visible row between the anchor and the click.
        if (explorer_range_to_) {
            auto a = std::find(explorer_rows_.begin(), explorer_rows_.end(), explorer_anchor_);
            auto b = std::find(explorer_rows_.begin(), explorer_rows_.end(), explorer_range_to_);
            if (a != explorer_rows_.end() && b != explorer_rows_.end()) {
                if (a > b) std::swap(a, b);
                selection_.assign(a, b + 1);
            }
            explorer_seen_selection_ = selection_;
        }
    }
    ImGui::End();
}

}  // namespace goblocks::editor
