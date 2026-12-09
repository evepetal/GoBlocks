// Explorer panel: the place's instance tree, with search, selection and
// drag-and-drop reparenting.
#include "editor.hpp"

#include <imgui.h>

#include "style.hpp"

namespace goblocks::editor {

namespace {
bool subtree_matches(Instance* inst, const char* search) {
    if (contains_ci(inst->name(), search)) return true;
    for (const auto& c : inst->children())
        if (subtree_matches(c.get(), search)) return true;
    return false;
}
}  // namespace

void Editor::draw_explorer_node(Instance* inst) {
    if (explorer_search_[0] && !subtree_matches(inst, explorer_search_)) return;
    ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
                           ImGuiTreeNodeFlags_OpenOnDoubleClick;
    if (inst->children().empty()) f |= ImGuiTreeNodeFlags_Leaf;
    if (is_selected(inst)) f |= ImGuiTreeNodeFlags_Selected;
    if (explorer_search_[0]) ImGui::SetNextItemOpen(true);
    const bool open = ImGui::TreeNodeEx(inst, f, "%s", inst->name().c_str());
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) select(inst, ImGui::GetIO().KeyCtrl);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", std::string(inst->class_name()).c_str());
    if (inst->parent() != game_.get() && ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload("GB_INSTANCE", &inst, sizeof inst);
        ImGui::Text("Move %s", inst->name().c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("GB_INSTANCE")) {
            Instance* moved = *static_cast<Instance* const*>(p->Data);
            try {
                moved->set_parent(inst);
                checkpoint("Move " + moved->name());
            } catch (const PropertyError& e) {
                log(LogLine::Error, e.message);
            }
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
        ImGui::BeginChild("tree");
        auto services = game_->children();
        for (const auto& s : services) {
            // Services the editor adds for plugins (Selection,
            // ChangeHistoryService) are not part of the place: hidden, as in Studio.
            if (s->class_name() == "Selection" || s->class_name() == "ChangeHistoryService") continue;
            draw_explorer_node(s.get());
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

}  // namespace goblocks::editor
