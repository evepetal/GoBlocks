// Plugins in the editor: the plugin host, the Selection service the editor
// shares with plugins, plugin toolbars on the Plugins ribbon tab, and the
// Manage Plugins window. Loading and running plugins is engine/plugins' job.
//
// The editor's own code keeps using selection_ (a plain list of pointers),
// so panels and tools did not have to change. sync_selection() keeps it and
// the Selection service in step: once at the start of a frame (taking what
// plugins changed) and once at the end (giving plugins what the editor
// changed).
//
// During Play, plugins stay attached to the edit place and see an empty
// selection: what the editor selects then lives in the throwaway play copy,
// which plugins must never hold, and a plugin's Selection:Set is ignored
// until Stop. Syncing resumes from an empty selection after Stop. For the
// same reason a plugin's mouse has no Target during Play (plugin_input.cpp).
#include "editor.hpp"

#include <imgui.h>

#include <algorithm>
#include <filesystem>
#include <random>

#include "paths.hpp"
#include "style.hpp"

namespace goblocks::editor {

// Random, but the same for the whole process: every caller gets one folder.
std::filesystem::path Editor::test_scratch_dir() {
    static const std::filesystem::path dir = [] {
        std::random_device rd;
        const std::filesystem::path d =
            std::filesystem::temp_directory_path() / ("goblocks-editor-test-" + std::to_string(rd()) + std::to_string(rd()));
        std::filesystem::create_directories(d);
        return d;
    }();
    return dir;
}

void Editor::start_plugins() {
    // Test mode never runs the user's plugins.
    const std::filesystem::path base =
        test_mode_ ? test_scratch_dir() / "plugins-root" : config_dir();
    // The runner gives each plugin its own sandboxed Luau VM; its print()
    // and errors go to Output. It must outlive the host (see stop_plugins).
    plugin_runner_ = std::make_unique<LuauPluginRunner>([this](script::OutputKind kind, std::string_view text) {
        log(kind == script::OutputKind::Error ? LogLine::Error
            : kind == script::OutputKind::Warning ? LogLine::Warning : LogLine::Info,
            std::string(text));
    });
    plugins_ = std::make_unique<PluginHost>(base / "plugins", base / "plugin-state");
    plugins_->set_runner(plugin_runner_.get());
    // A plugin activating takes over from the editor's tool: drop any drag
    // in progress. Its handles stop drawing while the plugin is active.
    plugins_->active_changed().connect([this](Plugin* now) {
        if (now) tools_.cancel();
    });
    plugins_->output().connect([this](const std::string& text, PluginHost::MessageKind kind) {
        log(kind == PluginHost::MessageKind::Error     ? LogLine::Error
            : kind == PluginHost::MessageKind::Warning ? LogLine::Warning
                                                       : LogLine::Info,
            std::string(text));
    });
}

void Editor::stop_plugins() {
    if (!plugins_) return;
    plugins_->attach_place(nullptr, nullptr, nullptr);
    plugins_->set_runner(nullptr);  // unloads every plugin while the runner still exists
    plugins_.reset();
    plugin_runner_.reset();
}

void Editor::attach_plugins_to_place() {
    // Called by set_place() once the new History exists.
    selection_service_ = std::make_unique<Selection>(game_);
    selection_service_->selection_changed().connect([this] {
        if (!pushing_selection_) selection_from_plugins_ = true;
    });
    synced_selection_.clear();
    selection_from_plugins_ = false;
    if (plugins_) plugins_->attach_place(game_, history_.get(), selection_service_.get());
}

void Editor::detach_plugins_from_place() {
    // Called by set_place() before the old History and Selection go away.
    if (plugins_) plugins_->attach_place(nullptr, nullptr, nullptr);
    selection_service_.reset();
}

void Editor::sync_selection(bool frame_start) {
    if (!selection_service_) return;
    if (playing()) {
        selection_from_plugins_ = false;
        synced_selection_.clear();
        if (!frame_start && !selection_service_->empty()) {
            pushing_selection_ = true;
            selection_service_->clear();
            pushing_selection_ = false;
        }
        return;
    }
    if (frame_start) {
        selection_service_->prune();  // tells plugins about deselection by delete
        // When the editor changed its own selection since the last push (a
        // Separate between frames, say), the editor wins: prune() above can
        // otherwise report the old, removed selection as a plugin change and
        // wipe the new one. The frame end pushes the editor's choice.
        if (selection_from_plugins_ && selection_ != synced_selection_) selection_from_plugins_ = false;
        if (selection_from_plugins_) {
            selection_.clear();
            for (const auto& inst : selection_service_->get()) selection_.push_back(inst.get());
            synced_selection_ = selection_;
            selection_from_plugins_ = false;
        }
        return;
    }
    if (selection_ == synced_selection_) return;
    std::vector<std::shared_ptr<Instance>> list;
    for (Instance* i : selection_) list.push_back(i->shared_from_this());
    pushing_selection_ = true;
    selection_service_->set(list);
    pushing_selection_ = false;
    synced_selection_ = selection_;
}

void Editor::draw_plugin_toolbars() {
    if (ribbon_button("plugins.manage", "Manage", show_plugins_)) show_plugins_ = !show_plugins_;
    bool any = false;
    // Pressed after the loops: a Click handler runs at once and may create
    // toolbars or buttons, growing the vectors being walked here.
    PluginToolbarButton* pressed = nullptr;
    static const std::vector<std::unique_ptr<PluginHost::Entry>> kNone;
    for (const auto& entry : plugins_ ? plugins_->plugins() : kNone) {
        if (entry->state != PluginHost::State::Running || !entry->plugin) continue;
        for (const auto& toolbar : entry->plugin->toolbars()) {
            ImGui::PushID(toolbar.get());
            ImGui::BeginGroup();
            for (const auto& button : toolbar->buttons()) {
                ImGui::PushID(button.get());
                // Plugin icons are asset ids or files; until local images
                // load (M5), every plugin button shows the plugin icon.
                if (ribbon_button("plugins.manage", button->text().c_str(), button->active(), button->enabled(),
                                  "button") ||
                    test_click_ == button.get())
                    pressed = button.get();
                if (ImGui::IsItemHovered() && !button->tooltip().empty())
                    ImGui::SetTooltip("%s", button->tooltip().c_str());
                ImGui::PopID();
            }
            ImGui::NewLine();
            ImGui::TextColored(kTextDim, "%s", toolbar->name().c_str());
            ImGui::EndGroup();
            ImGui::SameLine();
            ImGui::PopID();
            any = true;
        }
    }
    if (!any) {
        ImGui::BeginGroup();
        ImGui::TextColored(kTextDim, "No plugin toolbars.");
        ImGui::TextColored(kTextDim, "Plugins in the plugins folder add their buttons here.");
        ImGui::EndGroup();
    }
    test_click_ = nullptr;
    if (pressed) pressed->press();
}

void Editor::draw_plugin_manager() {
    if (!show_plugins_) return;
    ImGui::SetNextWindowSize(ImVec2(520, 320), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Manage Plugins", &show_plugins_)) {
        ImGui::End();
        return;
    }
    if (!plugins_) {
        ImGui::TextUnformatted("Plugins are not available.");
        ImGui::End();
        return;
    }
    ImGui::TextColored(kTextDim, "Folder: %s", plugins_->plugins_dir().string().c_str());
    if (ImGui::Button("Reload all")) plugins_->rescan();
    ImGui::Separator();
    if (plugins_->plugins().empty()) ImGui::TextWrapped("No plugins found. Put .lua or .gbmx plugin files in the folder above.");
    if (ImGui::BeginTable("plugins", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        std::string toggle;  // changed after the loop: set_enabled reloads the list
        bool toggle_to = false;
        for (const auto& e : plugins_->plugins()) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            bool on = e->state != PluginHost::State::Disabled;
            ImGui::PushID(e->id.c_str());
            if (ImGui::Checkbox("##on", &on)) {
                toggle = e->id;
                toggle_to = on;
            }
            ImGui::PopID();
            ImGui::SameLine();
            ImGui::TextUnformatted(e->id.c_str());
            ImGui::TableSetColumnIndex(1);
            static const char* names[] = {"Not running", "Running", "Failed", "Off"};
            const ImVec4 col = e->state == PluginHost::State::Failed ? kError
                             : e->state == PluginHost::State::Running ? kAccentHover : kTextDim;
            ImGui::TextColored(col, "%s", names[int(e->state)]);
            ImGui::TableSetColumnIndex(2);
            ImGui::TextWrapped("%s", e->error.c_str());
        }
        ImGui::EndTable();
        if (!toggle.empty()) plugins_->set_enabled(toggle, toggle_to);
    }
    ImGui::End();
}

}  // namespace goblocks::editor
