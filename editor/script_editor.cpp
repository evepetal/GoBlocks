// Script tabs: each open Script, LocalScript or ModuleScript gets a tab
// beside the 3D view, where its Source is edited (design note 0021).
//
// The tab writes Source back to the instance as you type, so saving, Play
// and the Properties panel always see the current text. Everything typed
// while the tab has the keyboard becomes one place undo step ("Edit
// <name>"), closed when you click away; Ctrl+Z inside the tab undoes text.
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>

#include "code_view.hpp"
#include "editor.hpp"
#include "paths.hpp"
#include "style.hpp"

namespace goblocks::editor {

namespace {

std::string source_of(const Instance& s) { return std::get<std::string>(s.get("Source", Access::Engine)); }

bool is_inside(const Instance* inst, const Instance* root) {
    for (; inst; inst = inst->parent())
        if (inst == root) return true;
    return false;
}

}  // namespace

void Editor::open_script(Instance* script) {
    if (!script || !script->is_a("LuaSourceContainer")) return;
    for (auto& t : script_tabs_)
        if (t->script.lock().get() == script) {
            t->just_opened = true;  // already open: bring it to the front
            return;
        }
    if (!script_types_tried_) {
        script_types_tried_ = true;
        const std::filesystem::path file = data_dir() / "luau" / "members.d.luau";
        std::ifstream in(file);
        if (!in) {
            log(LogLine::Warning, "Script type checking is off: " + file.string() + " is missing.");
        } else {
            std::stringstream text;
            text << in.rdbuf();
            script_types_ = std::make_unique<codeedit::ScriptAnalysis>(text.str());
            for (const std::string& e : script_types_->load_errors())
                log(LogLine::Warning, "Script type definitions: " + e);
        }
    }
    auto tab = std::make_unique<ScriptTab>();
    tab->script = script->shared_from_this();
    tab->source = source_of(*script);
    tab->view.buffer.reset(tab->source);
    tab->view.types = script_types_.get();
    tab->view.focused = true;  // ready to type, as after a double-click in Studio
    script_tabs_.push_back(std::move(tab));
}

bool Editor::script_typing() const {
    return std::any_of(script_tabs_.begin(), script_tabs_.end(), [](auto& t) { return t->view.focused; });
}

void Editor::draw_script_tabs() {
    // Scripts edited are the place's own, never the copies Play runs.
    const Instance* place = playing() ? edit_game_.get() : game_.get();
    ImGuiWindow* viewport = ImGui::FindWindowByName(kViewport);

    for (auto& tab : script_tabs_) {
        std::shared_ptr<Instance> script = tab->script.lock();
        // Deleted, or the place was closed: the tab goes too.
        if (!script || !is_inside(script.get(), place)) {
            tab->open = false;
            continue;
        }
        // Source changed from outside (undo, a plugin, the command bar):
        // show the new text.
        if (std::string now = source_of(*script); now != tab->source) {
            tab->source = std::move(now);
            tab->view.buffer.reset(tab->source);
        }

        if (tab->just_opened) {
            if (viewport && viewport->DockId) ImGui::SetNextWindowDockID(viewport->DockId);
            ImGui::SetNextWindowFocus();
            tab->just_opened = false;
        }
        char title[256];
        std::snprintf(title, sizeof title, "%s###script%p", script->name().c_str(), static_cast<void*>(tab.get()));
        ImGui::SetNextWindowSize(ImVec2(700, 500), ImGuiCond_FirstUseEver);
        if (ImGui::Begin(title, &tab->open)) {
            if (playing())
                ImGui::TextColored(kTextDim, "Read-only while playing: Stop to edit this script.");
            const bool changed = draw_code_view("##code", tab->view, playing(), script.get());
            if (changed) {
                tab->source = tab->view.buffer.text();
                script->set("Source", tab->source, Access::Engine);
                pending_step_ = "Edit " + script->name();
            }
        }
        ImGui::End();
    }
    std::erase_if(script_tabs_, [](auto& t) { return !t->open; });
}

}  // namespace goblocks::editor
