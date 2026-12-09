// Toolbox panel: local building blocks only (GoBlocks has no online store).
#include "editor.hpp"

#include <imgui.h>

#include "style.hpp"

namespace goblocks::editor {

void Editor::draw_toolbox() {
    if (!ImGui::Begin(kToolbox, &show_toolbox_)) {
        ImGui::End();
        return;
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##search", "Search this computer", toolbox_search_, sizeof toolbox_search_);
    if (ImGui::BeginTabBar("toolbox")) {
        if (ImGui::BeginTabItem("Parts")) {
            static const struct { const char* name; int shape; } shapes[] = {
                {"Block", 1}, {"Sphere", 0}, {"Cylinder", 2}, {"Wedge", 3}, {"Corner Wedge", 4}};
            const float w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
            int n = 0;
            for (const auto& s : shapes) {
                if (!contains_ci(s.name, toolbox_search_)) continue;
                if (n++ % 2) ImGui::SameLine();
                if (ImGui::Button(s.name, ImVec2(w, 56))) insert_part(s.shape);
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Materials")) {
            const api::EnumInfo* m = Reflection::get().find_enum("Material");
            if (selection_.empty()) ImGui::TextColored(kTextDim, "Select parts, then pick a material.");
            for (uint16_t i = 0; m && i < m->count; ++i)
                if (contains_ci(m->items[i].name, toolbox_search_) && ImGui::Selectable(m->items[i].name))
                    set_on_selection("Material", EnumValue{"Material", m->items[i].value});
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("My Models")) {
            ImGui::TextWrapped("Models and plugins you save on this computer appear here. Saving arrives in M2.");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

}  // namespace goblocks::editor
