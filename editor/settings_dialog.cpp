// The Settings window (File > Settings, Alt+S): pages on the left, rows on
// the right. What the rows are lives in settings/settings.cpp; this file
// only draws them and keeps the file on disk up to date.
#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "editor.hpp"
#include "paths.hpp"
#include "style.hpp"

namespace goblocks::editor {

namespace {

int count_instances(const Instance& inst) {
    int n = 1;
    for (const auto& c : inst.children()) n += count_instances(*c);
    return n;
}

}  // namespace

void Editor::draw_settings() {
    // Save once a change is finished (not while a slider is still dragged).
    if (!settings_path_.empty() && settings_.changes() != settings_saved_ && !ImGui::IsAnyMouseDown()) {
        settings_.save(settings_path_);
        settings_saved_ = settings_.changes();
    }
    if (!show_settings_) return;

    settings_.set_info("path.settings", settings_path_.empty() ? "(not saved in this run)" : settings_path_.string());
    settings_.set_info("path.plugins", (config_dir() / "plugins").string());
    settings_.set_info("path.models", models_dir().string());
    settings_.set_info("diag.version", GOBLOCKS_VERSION);
    settings_.set_info("diag.instances", game_ ? std::to_string(count_instances(*game_)) : "0");

    const ImVec2 centre = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(760, 520), ImGuiCond_Appearing);
    if (!ImGui::Begin(kSettings, &show_settings_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        return;
    }

    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##settings_search", "Search settings...", settings_search_, sizeof settings_search_);
    const std::string filter = settings_search_;

    // Pages in the order they first appear in the list.
    std::vector<std::string> pages;
    for (const SettingDef& d : settings_.defs())
        if (std::find(pages.begin(), pages.end(), d.page) == pages.end()) pages.push_back(d.page);
    settings_page_ = std::clamp(settings_page_, 0, int(pages.size()) - 1);

    const float footer = ImGui::GetFrameHeightWithSpacing() + 6;
    ImGui::BeginChild("##settings_pages", ImVec2(170, -footer), ImGuiChildFlags_Borders);
    for (int i = 0; i < int(pages.size()); ++i)
        if (ImGui::Selectable(pages[i].c_str(), i == settings_page_ && filter.empty())) settings_page_ = i;
    ImGui::EndChild();
    ImGui::SameLine();

    ImGui::BeginChild("##settings_rows", ImVec2(0, -footer), ImGuiChildFlags_Borders);
    // With a search, rows from every page match; otherwise just this page.
    std::vector<std::string> categories;
    for (const SettingDef& d : settings_.defs()) {
        const bool shown = filter.empty() ? d.page == pages[settings_page_] : Settings::matches(d, filter);
        if (shown && std::find(categories.begin(), categories.end(), d.category) == categories.end())
            categories.push_back(d.category);
    }
    if (categories.empty()) ImGui::TextColored(kTextDim, "No settings match.");
    for (const std::string& cat : categories) {
        if (!ImGui::CollapsingHeader(cat.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) continue;
        if (!ImGui::BeginTable(("##rows" + cat).c_str(), 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) continue;
        ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 0.55f);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.45f);
        for (const SettingDef& d : settings_.defs()) {
            const bool shown = filter.empty() ? d.page == pages[settings_page_] : Settings::matches(d, filter);
            if (!shown || d.category != cat) continue;
            ImGui::PushID(d.id.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const bool changed = !settings_.is_default(d.id);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(changed ? kText : kTextDim, "%s", d.label.c_str());
            if (ImGui::IsItemHovered() && !d.tip.empty()) ImGui::SetTooltip("%s", d.tip.c_str());
            if (d.kind != SettingKind::Info && ImGui::BeginPopupContextItem("##reset")) {
                if (ImGui::MenuItem("Reset to default", nullptr, false, changed)) settings_.reset(d.id);
                ImGui::EndPopup();
            }
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1);
            if (d.kind == SettingKind::Bool) {
                bool on = settings_.boolean(d.id);
                if (ImGui::Checkbox("##v", &on)) settings_.set(d.id, on);
            } else if (d.kind == SettingKind::Number) {
                // Ctrl+click on a slider types a value; the store clamps it.
                float v = float(settings_.number(d.id));
                std::string fmt = d.integer ? "%.0f" : "%.2f";
                if (!d.unit.empty()) fmt += " " + d.unit;
                if (ImGui::SliderFloat("##v", &v, float(d.min), float(d.max), fmt.c_str())) settings_.set(d.id, v);
            } else {
                ImGui::TextWrapped("%s", settings_.info(d.id).c_str());
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();

    if (ImGui::Button("Reset all settings")) settings_.reset_all();
    ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - 70);
    if (ImGui::Button("Close", ImVec2(70, 0))) show_settings_ = false;
    ImGui::End();
}

}  // namespace goblocks::editor
