// Toolbox panel: local building blocks only (GoBlocks has no online store).
#include "editor.hpp"

#include <imgui.h>

#include <algorithm>
#include <filesystem>

#include "engine/formats/files.hpp"
#include "paths.hpp"
#include "style.hpp"

namespace goblocks::editor {

namespace fs = std::filesystem;

// Models live as plain .gbm files in one folder, so people can copy, back up
// or share them by hand. Nothing here talks to a network.
fs::path Editor::models_dir() const {
    return models_dir_override_.empty() ? config_dir() / "Models" : models_dir_override_;
}

void Editor::refresh_models() {
    models_stale_ = false;
    model_files_.clear();
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(models_dir(), ec))
        if (e.is_regular_file(ec) && e.path().extension() == ".gbm") model_files_.push_back(e.path());
    std::sort(model_files_.begin(), model_files_.end());
}

bool Editor::save_selection_as_model(const std::string& name) {
    // Keep only characters safe in a file name on every platform.
    std::string stem;
    for (char c : name) stem += (isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_') ? c : '_';
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    if (stem.empty()) {
        log(LogLine::Warning, "Give the model a name first.");
        return false;
    }
    // Objects whose ancestor is also selected travel inside that ancestor.
    std::vector<Instance*> roots;
    for (Instance* s : selection_) {
        bool inside = false;
        for (Instance* p = s->parent(); p; p = p->parent()) inside |= is_selected(p);
        if (!inside && s != game_.get() && s->parent() != game_.get()) roots.push_back(s);
    }
    if (roots.empty()) {
        log(LogLine::Warning, "Select one or more parts or models to save.");
        return false;
    }
    const fs::path path = models_dir() / (stem + ".gbm");
    try {
        std::error_code ec;
        fs::create_directories(models_dir(), ec);
        std::vector<std::string> warnings;
        formats::save_file(path, roots, &warnings);
        for (const std::string& w : warnings) log(LogLine::Warning, w);
    } catch (const std::exception& e) {
        log(LogLine::Error, "Could not save model " + stem + ": " + e.what());
        return false;
    }
    models_stale_ = true;
    log(LogLine::Info, "Saved " + std::to_string(roots.size()) + " object(s) to My Models as " + stem + ".");
    return true;
}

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
            if (models_stale_) refresh_models();
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 80);
            ImGui::InputTextWithHint("##modelname", "Name for selection", model_name_, sizeof model_name_);
            ImGui::SameLine();
            if (ImGui::Button("Save") && save_selection_as_model(model_name_)) model_name_[0] = 0;
            int shown = 0;
            for (const fs::path& f : model_files_) {
                const std::string stem = f.stem().string();
                if (!contains_ci(stem, toolbox_search_)) continue;
                ++shown;
                ImGui::PushID(stem.c_str());
                if (ImGui::Selectable(stem.c_str())) open_path(f);  // a model file inserts
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Delete")) model_to_delete_ = f;
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            if (!model_to_delete_.empty()) {
                std::error_code ec;
                fs::remove(model_to_delete_, ec);
                log(ec ? LogLine::Error : LogLine::Info,
                    (ec ? "Could not delete " : "Deleted ") + model_to_delete_.stem().string() + ".");
                model_to_delete_.clear();
                models_stale_ = true;
            }
            if (!shown)
                ImGui::TextWrapped("Select parts, type a name and press Save. Click a model to insert it; right-click to delete.");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

}  // namespace goblocks::editor
