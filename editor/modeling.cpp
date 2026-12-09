// The Model tab's solid modelling: Union, Intersect, Negate and Separate.
// engine/modeling builds the new instances without touching the place; this
// file swaps them in for the selected parts as one undo step each.
#include "editor.hpp"

#include <algorithm>

#include "engine/modeling/solid_modeling.hpp"

namespace goblocks::editor {
namespace {

// The selected parts, leaving out any part inside another selected part.
// Parts can hold parts; a nested one goes away with its ancestor, and
// detaching it on its own as well would lose it on undo (undo would put the
// ancestor back without it).
std::vector<Instance*> selected_parts(const std::vector<Instance*>& selection) {
    auto selected = [&](Instance* i) { return std::find(selection.begin(), selection.end(), i) != selection.end(); };
    auto ancestor_selected = [&](Instance* i) {
        for (Instance* p = i->parent(); p; p = p->parent())
            if (selected(p)) return true;
        return false;
    };
    std::vector<Instance*> parts;
    for (Instance* s : selection)
        if (s->is_a("BasePart") && !ancestor_selected(s)) parts.push_back(s);
    return parts;
}

}  // namespace

void Editor::combine_selection(bool intersect) {
    const char* step = intersect ? "Intersect" : "Union";
    std::vector<Instance*> parts = selected_parts(selection_);
    if (parts.size() < 2) {
        log(LogLine::Warning, std::string(step) + " needs at least two parts selected.");
        return;
    }
    modeling::OperationResult r = intersect ? modeling::intersect_parts(parts) : modeling::union_parts(parts);
    if (!r.result) {
        log(LogLine::Error, std::string(step) + " failed: " + r.error);
        return;
    }
    // Parent the result first: removing the parts could empty a Model that
    // the result belongs in.
    r.result->set_parent(r.main_part->parent());
    for (Instance* p : parts) p->set_parent(nullptr);  // history keeps them for undo
    selection_ = {r.result.get()};
    checkpoint(step);
}

void Editor::negate_selection() {
    std::vector<Instance*> parts = selected_parts(selection_);
    if (parts.empty()) {
        log(LogLine::Warning, "Negate needs a part selected.");
        return;
    }
    std::vector<Instance*> results;
    for (Instance* p : parts) {
        modeling::OperationResult r = modeling::negate(*p);
        if (!r.result) {
            log(LogLine::Error, "Negate failed on " + p->name() + ": " + r.error);
            continue;
        }
        r.result->set_parent(p->parent());
        p->set_parent(nullptr);
        results.push_back(r.result.get());
    }
    selection_ = results;
    checkpoint("Negate");
}

void Editor::separate_selection() {
    std::vector<Instance*> results;
    bool any = false;
    for (Instance* s : std::vector<Instance*>(selection_)) {
        if (!s->is_a("UnionOperation") && !s->is_a("IntersectOperation")) continue;
        any = true;
        modeling::SeparateResult r = modeling::separate(*s);
        if (!r.error.empty() || r.parts.empty()) {
            log(LogLine::Error, "Separate failed on " + s->name() + ": " + r.error);
            continue;
        }
        for (const auto& part : r.parts) {
            part->set_parent(s->parent());
            results.push_back(part.get());
        }
        s->set_parent(nullptr);
    }
    if (!any) {
        log(LogLine::Warning, "Separate needs a union or intersection selected.");
        return;
    }
    selection_ = results;
    checkpoint("Separate");
}

}  // namespace goblocks::editor
