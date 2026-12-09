// Output panel: the editor's log, with level and text filters.
#include "editor.hpp"

#include <imgui.h>

#include "style.hpp"

namespace goblocks::editor {

void Editor::draw_output() {
    if (!ImGui::Begin(kOutput, &show_output_)) {
        ImGui::End();
        return;
    }
    ImGui::SetNextItemWidth(140);
    ImGui::Combo("##level", &log_filter_, "All Messages\0Info\0Warnings\0Errors\0");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 40);
    ImGui::InputTextWithHint("##find", "Filter...", log_search_, sizeof log_search_);
    ImGui::SameLine();
    if (icon_button("clear", "panel.clear", "Clear", kText)) log_.clear();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clear (Ctrl+K)");
    ImGui::Separator();
    ImGui::BeginChild("lines");
    for (const LogLine& l : log_) {
        if (log_filter_ == 1 && l.level != LogLine::Info && l.level != LogLine::Input) continue;
        if (log_filter_ == 2 && l.level != LogLine::Warning) continue;
        if (log_filter_ == 3 && l.level != LogLine::Error) continue;
        if (!contains_ci(l.text, log_search_)) continue;
        const ImVec4 col = l.level == LogLine::Warning ? kWarn : l.level == LogLine::Error ? kError
                         : l.level == LogLine::Input   ? kAccentHover : kText;
        const int t = int(l.time);
        ImGui::TextColored(kTextDim, "%02d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
        ImGui::SameLine();
        ImGui::TextColored(col, "%s", l.text.c_str());
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    ImGui::End();
}

}  // namespace goblocks::editor
