// The bars around the dock space: menu bar, ribbon, command bar and status
// bar. Ribbon buttons are keyed by action ids from assets/icons/icons.map.
#include "editor.hpp"

#include <imgui.h>
#include <imgui_internal.h>  // BeginViewportSideBar

#include <algorithm>
#include <optional>
#include <string>

#include "style.hpp"

#ifndef GOBLOCKS_VERSION
#define GOBLOCKS_VERSION "0.0.0-dev"
#endif

namespace goblocks::editor {

bool Editor::icon_button(const char* id, const char* action, const char* fallback, const ImVec4& tint) {
    if (ImTextureID tex = icons_.get(action))
        return ImGui::ImageButton(id, ImTextureRef(tex), ImVec2(16, 16), ImVec2(0, 0), ImVec2(1, 1),
                                  ImVec4(0, 0, 0, 0), tint);
    ImGui::PushID(id);
    bool pressed = ImGui::Button(fallback);
    ImGui::PopID();
    return pressed;
}

void Editor::draw_menu_bar() {
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New Place", "Ctrl+N")) leave_place(Leave::NewPlace);
        if (ImGui::MenuItem("Open...", "Ctrl+O")) leave_place(Leave::OpenDialog);
        if (ImGui::MenuItem("Save", "Ctrl+S")) save();
        if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S")) save_dialog();
        ImGui::Separator();
        if (ImGui::MenuItem("Settings...", "Alt+S")) show_settings_ = true;
        ImGui::Separator();
        if (ImGui::MenuItem("Quit", "Ctrl+Q")) leave_place(Leave::Quit);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        // can_undo() names the step; unnamed steps show as "Edit".
        auto label = [](const char* verb, const std::optional<std::string>& step) {
            return step ? std::string(verb) + " " + (step->empty() ? "Edit" : *step) : std::string(verb);
        };
        const auto undo_step = history_->pending().empty() ? history_->can_undo()
                                                           : std::optional<std::string>(pending_step_);
        const auto redo_step = history_->can_redo();
        if (ImGui::MenuItem(label("Undo", undo_step).c_str(), "Ctrl+Z", false, undo_step.has_value())) undo();
        if (ImGui::MenuItem(label("Redo", redo_step).c_str(), "Ctrl+Y", false, redo_step.has_value())) redo();
        ImGui::Separator();
        const bool has_sel = !selection_.empty();
        if (ImGui::MenuItem("Cut", "Ctrl+X", false, has_sel)) cut_selection();
        if (ImGui::MenuItem("Copy", "Ctrl+C", false, has_sel)) copy_selection();
        if (ImGui::MenuItem("Paste", "Ctrl+V", false, !clipboard_.empty())) paste(false);
        if (ImGui::MenuItem("Paste Into", "Ctrl+Shift+V", false, !clipboard_.empty() && has_sel)) paste(true);
        if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, has_sel)) duplicate_selection();
        if (ImGui::MenuItem("Select All", "Ctrl+A")) select_all();
        ImGui::Separator();
        if (ImGui::MenuItem("Group", "Ctrl+G", false, has_sel)) group_selection();
        if (ImGui::MenuItem("Group as Folder", "Ctrl+Alt+G", false, has_sel)) group_selection("Folder");
        if (ImGui::MenuItem("Ungroup", "Ctrl+U", false, has_sel)) ungroup_selection();
        ImGui::Separator();
        if (ImGui::MenuItem("Insert Object...", "Ctrl+I")) insert_object_requested_ = true;
        if (ImGui::MenuItem("Delete", "Del", false, !selection_.empty())) delete_selection();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem(kExplorer, nullptr, &show_explorer_);
        ImGui::MenuItem(kProperties, nullptr, &show_properties_);
        ImGui::MenuItem(kToolbox, nullptr, &show_toolbox_);
        ImGui::MenuItem(kOutput, nullptr, &show_output_);
        ImGui::MenuItem(kProfiler, "Ctrl+Alt+F6", &show_profiler_);
        ImGui::Separator();
        // Outlines only show while playing; nothing is awake while editing.
        ImGui::MenuItem(kAwakeParts, nullptr, &show_awake_parts_);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Plugins")) {
        ImGui::MenuItem("Manage Plugins", nullptr, &show_plugins_);
        if (ImGui::MenuItem("Reload Plugins", nullptr, false, plugins_ != nullptr)) plugins_->rescan();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Test")) {
        if (ImGui::MenuItem("Play", "F5")) start_play();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        if (ImGui::MenuItem("Reset Layout")) {
            first_layout_ = true;
            show_explorer_ = show_properties_ = show_toolbox_ = show_output_ = true;
        }
        ImGui::MenuItem("UI Demo (developer)", nullptr, &show_demo_);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        if (ImGui::MenuItem("About GoBlocks")) show_about_ = true;
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

bool Editor::ribbon_button(const char* action, const char* label, bool active, bool enabled, const char* id) {
    const float icon = 26.0f * ImGui::GetStyle().FontScaleDpi;
    const float width = std::max(icon + 18.0f, ImGui::CalcTextSize(label).x + 10.0f);
    ImGui::BeginGroup();
    ImGui::PushID(id ? id : action);
    ImGui::BeginDisabled(!enabled);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton("##b", ImVec2(width, icon + ImGui::GetTextLineHeight() + 14));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool hovered = ImGui::IsItemHovered();
    if (active || hovered)
        dl->AddRectFilled(start, ImVec2(start.x + width, start.y + icon + ImGui::GetTextLineHeight() + 14),
                          ImGui::GetColorU32(active ? rgb(38, 166, 154, 0.30f) : rgb(255, 255, 255, 0.06f)), 4);
    ImU32 tint = ImGui::GetColorU32(enabled ? (active ? kAccentHover : kText) : kTextDim);
    if (ImTextureID tex = icons_.get(action))
        dl->AddImage(ImTextureRef(tex), ImVec2(start.x + (width - icon) / 2, start.y + 4),
                     ImVec2(start.x + (width + icon) / 2, start.y + 4 + icon), ImVec2(0, 0), ImVec2(1, 1), tint);
    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(start.x + (width - ts.x) / 2, start.y + icon + 8), tint, label);
    ImGui::EndDisabled();
    ImGui::PopID();
    ImGui::EndGroup();
    ImGui::SameLine();
    return pressed;
}

void Editor::draw_ribbon() {
    const float line = ImGui::GetFrameHeight();
    const float icon = 26.0f * ImGui::GetStyle().FontScaleDpi;
    const float height = line + 10 + icon + ImGui::GetTextLineHeight() + 22;
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kBarBg);
    if (!ImGui::BeginViewportSideBar("##Ribbon", ImGui::GetMainViewport(), ImGuiDir_Up, height, flags)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return;
    }
    // Row 1: play controls on the left, tabs centred.
    if (icon_button("play", "play.start", "Play", kAccentHover))
        start_play();
    ImGui::SameLine();
    if (icon_button("pause", "play.pause", "Pause", kText))
        pause_play();
    ImGui::SameLine();
    if (icon_button("stop", "play.stop", "Stop", kError))
        stop_play();
    if (playing()) {
        // Which world the view, Explorer and command bar show while playing.
        ImGui::SameLine();
        if (ImGui::Button(show_server_ ? "Current: Server" : "Current: Client")) show_play_side(!show_server_);
    }
    static const char* tabs[] = {"Home", "Model", "Avatar", "UI", "Script", "Plugins"};
    float tabs_w = 0;
    for (const char* t : tabs) tabs_w += ImGui::CalcTextSize(t).x + 28;
    ImGui::SameLine((ImGui::GetWindowWidth() - tabs_w) / 2);
    for (int i = 0; i < 6; ++i) {
        const bool on = ribbon_tab_ == i;
        ImGui::PushStyleColor(ImGuiCol_Button, on ? rgb(42, 46, 54) : rgb(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, on ? kText : kTextDim);
        if (ImGui::Button(tabs[i], ImVec2(ImGui::CalcTextSize(tabs[i]).x + 20, 0))) ribbon_tab_ = i;
        ImGui::PopStyleColor(2);
        ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::Separator();

    auto divider = [&] {
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x + 2, p.y + 4), ImVec2(p.x + 2, p.y + icon + 24),
                                            ImGui::GetColorU32(ImGuiCol_Border));
        ImGui::Dummy(ImVec2(6, 1));
        ImGui::SameLine();
    };
    const bool has_sel = !selection_.empty();
    switch (ribbon_tab_) {
        case 0: {  // Home
            if (ribbon_button("home.select", "Select", tool_on(Tool::Select))) pick_tool(Tool::Select);
            if (ribbon_button("home.move", "Move", tool_on(Tool::Move))) pick_tool(Tool::Move);
            if (ribbon_button("home.scale", "Scale", tool_on(Tool::Scale))) pick_tool(Tool::Scale);
            if (ribbon_button("home.rotate", "Rotate", tool_on(Tool::Rotate))) pick_tool(Tool::Rotate);
            if (ribbon_button("home.transform", "Transform", tool_on(Tool::Transform))) pick_tool(Tool::Transform);
            // Snap settings, stacked like the reference layout.
            ImGui::BeginGroup();
            ImGui::PushItemWidth(80);
            ImGui::Checkbox("##snapmove", &snap_move_);
            ImGui::SameLine();
            ImGui::DragFloat("##movestep", &move_step_, 0.05f, 0.01f, 64.0f, "%.2f studs");
            ImGui::Checkbox("##snaprot", &snap_rotate_);
            ImGui::SameLine();
            ImGui::DragFloat("##rotstep", &rotate_step_, 1.0f, 1.0f, 180.0f, "%.0f deg");
            // Which axes Move and Rotate handles follow (Ctrl+L). It sits
            // beside the angle so the ribbon stays two rows tall.
            ImGui::SameLine();
            if (ImGui::Button(tool_local_ ? "Local##space" : "World##space")) tool_local_ = !tool_local_;
            ImGui::SetItemTooltip("Handles follow the %s axes (Ctrl+L)", tool_local_ ? "part's" : "world's");
            ImGui::PopItemWidth();
            ImGui::EndGroup();
            ImGui::SameLine();
            divider();
            if (ribbon_button("home.part", "Part")) insert_part(1);
            if (ribbon_button("home.terrain", "Terrain")) later("Terrain editing", "a later release");
            if (ribbon_button("home.character", "Character")) later("Characters", "M3");
            if (ribbon_button("home.gui", "GUI")) insert_gui("Frame");
            if (ribbon_button("home.script", "Script")) {
                Instance* parent = has_sel ? selection_.front() : service("ServerScriptService");
                insert("Script", parent);
            }
            if (ribbon_button("home.import", "Import")) later("Importing local model files", "M4");
            divider();
            if (ribbon_button("home.material", "Material", false, has_sel)) ImGui::OpenPopup("material");
            if (ribbon_button("home.color", "Color", false, has_sel)) ImGui::OpenPopup("color");
            if (ribbon_button("home.group", "Group", false, has_sel)) group_selection();
            if (ribbon_button("home.lock", "Lock", false, has_sel)) toggle_on_selection("Locked");
            if (ribbon_button("home.anchor", "Anchor", false, has_sel)) toggle_on_selection("Anchored");
            divider();
            if (ribbon_button("home.explorer", "Explorer", show_explorer_)) show_explorer_ = !show_explorer_;
            if (ribbon_button("home.properties", "Properties", show_properties_)) show_properties_ = !show_properties_;
            if (ribbon_button("home.toolbox", "Toolbox", show_toolbox_)) show_toolbox_ = !show_toolbox_;
            if (ribbon_button("home.assets", "Assets")) later("The asset manager", "M2");
            if (ImGui::BeginPopup("material")) {
                const api::EnumInfo* m = Reflection::get().find_enum("Material");
                for (uint16_t i = 0; m && i < m->count; ++i)
                    if (ImGui::Selectable(m->items[i].name))
                        set_on_selection("Material", EnumValue{"Material", m->items[i].value});
                ImGui::EndPopup();
            }
            if (ImGui::BeginPopup("color")) {
                static float col[3] = {0.64f, 0.64f, 0.65f};
                if (ImGui::ColorPicker3("##pick", col, ImGuiColorEditFlags_NoSidePreview))
                    set_on_selection("Color", Color3{col[0], col[1], col[2]});
                ImGui::EndPopup();
            }
            break;
        }
        case 1:  // Model
            if (ribbon_button("home.select", "Select", tool_on(Tool::Select))) pick_tool(Tool::Select);
            if (ribbon_button("home.move", "Move", tool_on(Tool::Move))) pick_tool(Tool::Move);
            if (ribbon_button("home.scale", "Scale", tool_on(Tool::Scale))) pick_tool(Tool::Scale);
            if (ribbon_button("home.rotate", "Rotate", tool_on(Tool::Rotate))) pick_tool(Tool::Rotate);
            divider();
            if (ribbon_button("model.union", "Union", false, has_sel)) combine_selection(false);
            if (ribbon_button("model.intersect", "Intersect", false, has_sel)) combine_selection(true);
            if (ribbon_button("model.negate", "Negate", false, has_sel)) negate_selection();
            if (ribbon_button("model.separate", "Separate", false, has_sel)) separate_selection();
            divider();
            if (ribbon_button("model.pivot", "Pivot")) later("Pivot editing", "M2");
            if (ribbon_button("model.align", "Align", false, has_sel)) later("The align tool", "M2");
            if (ribbon_button("model.constraints", "Constraints")) insert("WeldConstraint", has_sel ? selection_.front() : service("Workspace"));
            divider();
            if (ribbon_button("home.group", "Group", false, has_sel)) group_selection();
            if (ribbon_button("home.anchor", "Anchor", false, has_sel)) toggle_on_selection("Anchored");
            break;
        case 2:  // Avatar
            if (ribbon_button("avatar.settings", "Settings")) show_avatar_ = true;
            if (ribbon_button("home.character", "Character")) later("Characters", "M3");
            if (ribbon_button("avatar.setup", "Setup")) later("Rig setup", "a release after 0.1");
            divider();
            if (ribbon_button("avatar.clip_editor", "Clip Editor")) later("Animation editing", "a release after 0.1");
            if (ribbon_button("avatar.graph_editor", "Graph Editor")) later("Animation editing", "a release after 0.1");
            break;
        case 3:  // UI
            if (ribbon_button("ui.gui", "GUI")) insert_gui("ScreenGui");
            if (ribbon_button("ui.frame", "Frame")) insert_gui("Frame");
            if (ribbon_button("ui.label", "Label")) insert_gui("TextLabel");
            if (ribbon_button("ui.input", "Input")) insert_gui("TextBox");
            divider();
            if (ribbon_button("ui.appearance", "Appearance")) insert_gui("UICorner");
            if (ribbon_button("ui.layout", "Layout")) insert_gui("UIListLayout");
            if (ribbon_button("ui.constraint", "Constraint")) insert_gui("UIPadding");
            divider();
            if (ribbon_button("ui.style_editor", "Style Editor")) later("The style editor", "M6");
            break;
        case 4:  // Script
            if (ribbon_button("script.back", "Back", false, false)) {}
            if (ribbon_button("script.forward", "Fwd", false, false)) {}
            divider();
            if (ribbon_button("script.new", "Script")) insert("Script", has_sel ? selection_.front() : service("ServerScriptService"));
            if (ribbon_button("script.format", "Format")) later("The script editor", "M3");
            if (ribbon_button("script.find", "Find")) later("The script editor", "M3");
            if (ribbon_button("script.goto_line", "Go to Line")) later("The script editor", "M3");
            divider();
            if (ribbon_button("script.command", "Command")) ImGui::SetKeyboardFocusHere();
            if (ribbon_button("script.output", "Output", show_output_)) show_output_ = !show_output_;
            divider();
            if (ribbon_button("script.breakpoints", "Breakpoints")) later("The debugger", "a release after 0.1");
            if (ribbon_button("script.call_stack", "Call Stack")) later("The debugger", "a release after 0.1");
            if (ribbon_button("script.watch", "Watch")) later("The debugger", "a release after 0.1");
            divider();
            if (ribbon_button("script.analysis", "Analysis")) later("Script analysis", "M3");
            break;
        case 5:  // Plugins
            draw_plugin_toolbars();
            break;
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void Editor::run_command(const std::string& source) {
    auto sink = [this](script::OutputKind kind, std::string_view text) {
        const LogLine::Level level = kind == script::OutputKind::Warning ? LogLine::Warning
                                     : kind == script::OutputKind::Error ? LogLine::Error
                                                                         : LogLine::Info;
        log(level, std::string(text));
    };
    if (playing()) {
        shown_scripts().vm().run_source(source);  // errors reach the Output through the runner's sink
        return;
    }
    if (!command_vm_) {
        command_vm_ = std::make_unique<script::ScriptVM>(game_, sink);
        command_clock_ = 0;
    }
    command_vm_->run_source(source);
    // What the command changed is one undo step, and may have removed
    // something that was selected.
    checkpoint("Run command");
    prune_selection();
}

void Editor::draw_command_bar() {
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kBarBg);
    if (ImGui::BeginViewportSideBar("##CommandBar", ImGui::GetMainViewport(), ImGuiDir_Down,
                                    ImGui::GetFrameHeight() + 8, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings)) {
        static int hist = -1;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 60);
        ImGuiInputTextFlags f = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory;
        auto cb = [](ImGuiInputTextCallbackData* d) -> int {
            auto* self = static_cast<Editor*>(d->UserData);
            if (self->command_history_.empty()) return 0;
            if (d->EventKey == ImGuiKey_UpArrow) hist = hist < 0 ? int(self->command_history_.size()) - 1 : std::max(0, hist - 1);
            if (d->EventKey == ImGuiKey_DownArrow) hist = hist < 0 ? -1 : std::min(int(self->command_history_.size()) - 1, hist + 1);
            if (hist >= 0) {
                d->DeleteChars(0, d->BufTextLen);
                d->InsertChars(0, self->command_history_[size_t(hist)].c_str());
            }
            return 0;
        };
        bool run = ImGui::InputTextWithHint("##cmd", "Run Luau on the place; Up and Down for history",
                                            command_, sizeof command_, f, cb, this);
        ImGui::SameLine();
        run |= ImGui::Button("Run");
        if (run && command_[0]) {
            command_history_.emplace_back(command_);
            hist = -1;
            log(LogLine::Input, std::string("> ") + command_);
            run_command(command_);
            command_[0] = 0;
            ImGui::SetKeyboardFocusHere(-1);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void Editor::draw_status_bar() {
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kBarBg);
    if (ImGui::BeginViewportSideBar("##StatusBar", ImGui::GetMainViewport(), ImGuiDir_Down,
                                    ImGui::GetTextLineHeight() + 6, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextColored(kTextDim, "%zu selected", selection_.size());
        const char* right = "Offline  |  GoBlocks " GOBLOCKS_VERSION;
        ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(right).x - 12);
        ImGui::TextColored(kTextDim, "%s", right);
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

}  // namespace goblocks::editor
