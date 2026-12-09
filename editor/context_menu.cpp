// Right-click menus (3D view and Explorer rows) and the Insert Object
// picker. Both menus show the same items, so one function draws them.
#include <imgui.h>

#include <algorithm>

#include "editor.hpp"
#include "style.hpp"

namespace goblocks::editor {

void Editor::focus_selection() {
    render::Vec3 centre;
    float radius = 0;
    std::vector<const Instance*> sel(selection_.begin(), selection_.end());
    if (render::bounding_sphere(sel, &centre, &radius)) camera_.focus_on(centre, radius);
}

void Editor::select_parents() {
    std::vector<Instance*> up;
    for (Instance* s : selection_)
        if (s->parent() && s->parent() != game_.get() && std::find(up.begin(), up.end(), s->parent()) == up.end())
            up.push_back(s->parent());
    if (!up.empty()) selection_ = up;
}

void Editor::select_children() {
    std::vector<Instance*> down;
    for (Instance* s : selection_)
        for (const auto& c : s->children()) down.push_back(c.get());
    if (!down.empty()) selection_ = down;
}

void Editor::draw_object_menu_items() {
    const bool has_sel = !selection_.empty();
    if (ImGui::MenuItem("Cut", "Ctrl+X", false, has_sel)) cut_selection();
    if (ImGui::MenuItem("Copy", "Ctrl+C", false, has_sel)) copy_selection();
    if (ImGui::MenuItem("Paste", "Ctrl+V", false, !clipboard_.empty())) paste(false);
    if (ImGui::MenuItem("Paste Into", "Ctrl+Shift+V", false, !clipboard_.empty() && has_sel)) paste(true);
    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, has_sel)) duplicate_selection();
    if (ImGui::MenuItem("Delete", "Del", false, has_sel)) delete_selection();
    ImGui::Separator();
    if (ImGui::MenuItem("Group as Model", "Ctrl+G", false, has_sel)) group_selection();
    if (ImGui::MenuItem("Group as Folder", "Ctrl+Alt+G", false, has_sel)) group_selection("Folder");
    if (ImGui::MenuItem("Ungroup", "Ctrl+U", false, has_sel)) ungroup_selection();
    if (ImGui::MenuItem("Union", "Ctrl+Shift+G", false, has_sel)) combine_selection(false);
    if (ImGui::MenuItem("Intersect", "Ctrl+Shift+I", false, has_sel)) combine_selection(true);
    if (ImGui::MenuItem("Negate", "Ctrl+Shift+N", false, has_sel)) negate_selection();
    if (ImGui::MenuItem("Separate", "Ctrl+Shift+U", false, has_sel)) separate_selection();
    ImGui::Separator();
    if (ImGui::MenuItem("Select Parent", nullptr, false, has_sel)) select_parents();
    if (ImGui::MenuItem("Select Children", nullptr, false, has_sel)) select_children();
    if (ImGui::MenuItem("Zoom to", "F", false, has_sel)) focus_selection();
    ImGui::Separator();
    if (ImGui::MenuItem("Insert Part")) insert_part(1);
    if (ImGui::MenuItem("Insert Object...", "Ctrl+I")) insert_object_requested_ = true;
}

// The picker is a small popup with a search box over every class a person
// can create. Enter inserts the first match. The new object goes under the
// selected object, or Workspace when nothing is selected.
void Editor::draw_insert_object() {
    if (insert_object_requested_) {
        insert_object_requested_ = false;
        insert_object_search_[0] = 0;
        ImGui::SetNextWindowPos(ImGui::GetIO().MousePos, ImGuiCond_Appearing);
        ImGui::OpenPopup("Insert Object");
    }
    ImGui::SetNextWindowSize(ImVec2(260, 320), ImGuiCond_Appearing);
    if (!ImGui::BeginPopup("Insert Object")) return;
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##find", "Search object", insert_object_search_, sizeof insert_object_search_);
    std::vector<const char*> names;
    for (const api::ClassInfo& c : Reflection::get().classes())
        if (!(c.flags & (api::Abstract | api::Service | api::NoCreate)) && contains_ci(c.name, insert_object_search_))
            names.push_back(c.name);
    std::sort(names.begin(), names.end(), [](const char* a, const char* b) { return std::string_view(a) < b; });
    const char* chosen = nullptr;
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) && !names.empty()) chosen = names.front();
    ImGui::BeginChild("classes");
    for (const char* n : names)
        if (ImGui::Selectable(n)) chosen = n;
    ImGui::EndChild();
    if (chosen) {
        insert(chosen, selection_.empty() ? service("Workspace") : selection_.front());
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

}  // namespace goblocks::editor
