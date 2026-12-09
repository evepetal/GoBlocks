// Copy, cut, paste, duplicate, ungroup and select all. The clipboard lives
// inside the editor (clones of the copied instances), not the system
// clipboard: shortcut: instances cannot be pasted into other programs.
#include "editor.hpp"

#include <algorithm>

namespace goblocks::editor {
namespace {

// The selected objects that are not services and have no selected ancestor:
// a copied Model already carries its selected children.
std::vector<Instance*> top_level(const std::vector<Instance*>& selection, const Instance* game) {
    auto selected = [&](Instance* i) { return std::find(selection.begin(), selection.end(), i) != selection.end(); };
    std::vector<Instance*> roots;
    for (Instance* s : selection) {
        if (s == game || s->parent() == game) continue;
        bool inside = false;
        for (Instance* p = s->parent(); p; p = p->parent()) inside |= selected(p);
        if (!inside) roots.push_back(s);
    }
    return roots;
}

}  // namespace

void Editor::copy_selection() {
    std::vector<std::shared_ptr<Instance>> copies;
    for (Instance* r : top_level(selection_, game_.get()))
        if (auto c = r->clone()) copies.push_back(std::move(c));  // not Archivable: skipped, as for scripts
    if (copies.empty()) return;
    clipboard_ = std::move(copies);
    log(LogLine::Info, "Copied " + std::to_string(clipboard_.size()) + " object(s).");
}

void Editor::cut_selection() {
    copy_selection();
    delete_selection();
}

void Editor::paste(bool into_selection) {
    if (clipboard_.empty()) return;
    Instance* parent = into_selection && !selection_.empty() ? selection_.front() : service("Workspace");
    std::vector<Instance*> pasted;
    for (const auto& c : clipboard_) {  // paste a fresh copy so it can be pasted again
        auto copy = c->clone();
        if (!copy) continue;
        copy->set_parent(parent);
        pasted.push_back(copy.get());
    }
    selection_ = pasted;
    checkpoint("Paste");
}

void Editor::duplicate_selection() {
    std::vector<Instance*> made;
    for (Instance* r : top_level(selection_, game_.get())) {
        auto copy = r->clone();
        if (!copy) continue;
        copy->set_parent(r->parent());
        made.push_back(copy.get());
    }
    if (made.empty()) return;
    selection_ = made;
    checkpoint("Duplicate");
}

void Editor::ungroup_selection() {
    std::vector<Instance*> freed;
    for (Instance* s : std::vector<Instance*>(selection_)) {
        Instance* up = s->parent();
        if (!up || up == game_.get() || !(s->is_a("Model") || s->is_a("Folder"))) continue;
        const auto kids = s->children();  // a copy: set_parent changes the list
        for (const auto& k : kids) {
            k->set_parent(up);
            freed.push_back(k.get());
        }
        s->set_parent(nullptr);  // history keeps it for undo
    }
    if (freed.empty()) return;
    selection_ = freed;
    checkpoint("Ungroup");
}

void Editor::select_all() {
    selection_.clear();
    for (const auto& c : service("Workspace")->children()) selection_.push_back(c.get());
}

}  // namespace goblocks::editor
