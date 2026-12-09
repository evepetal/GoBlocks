#include "editor.hpp"

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>

#include "paths.hpp"

#ifndef GOBLOCKS_VERSION
#define GOBLOCKS_VERSION "0.0.0-dev"
#endif

namespace goblocks::editor {
namespace {

constexpr const char* kExplorer = "Explorer";
constexpr const char* kProperties = "Properties";
constexpr const char* kToolbox = "Toolbox";
constexpr const char* kOutput = "Output";
constexpr const char* kViewport = "Place1";

// GoBlocks palette: deep slate panels with a teal accent.
ImVec4 rgb(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.f, g / 255.f, b / 255.f, a); }
const ImVec4 kAccent = rgb(38, 166, 154);
const ImVec4 kAccentHover = rgb(56, 190, 176);
const ImVec4 kText = rgb(226, 230, 236);
const ImVec4 kTextDim = rgb(140, 148, 160);
const ImVec4 kWarn = rgb(240, 190, 80);
const ImVec4 kError = rgb(240, 100, 96);

bool contains_ci(std::string_view hay, const char* needle) {
    if (!*needle) return true;
    std::string h(hay), n(needle);
    std::transform(h.begin(), h.end(), h.begin(), ::tolower);
    std::transform(n.begin(), n.end(), n.begin(), ::tolower);
    return h.find(n) != std::string::npos;
}

bool subtree_matches(Instance* inst, const char* search) {
    if (contains_ci(inst->name(), search)) return true;
    for (const auto& c : inst->children())
        if (subtree_matches(c.get(), search)) return true;
    return false;
}

const char* enum_item_name(const api::EnumInfo* e, int32_t value) {
    for (uint16_t i = 0; e && i < e->count; ++i)
        if (e->items[i].value == value) return e->items[i].name;
    return "?";
}

}  // namespace

bool Editor::icon_button(const char* id, const char* action, const char* fallback, const ImVec4& tint) {
    if (ImTextureID tex = icons_.get(action))
        return ImGui::ImageButton(id, ImTextureRef(tex), ImVec2(16, 16), ImVec2(0, 0), ImVec2(1, 1),
                                  ImVec4(0, 0, 0, 0), tint);
    ImGui::PushID(id);
    bool pressed = ImGui::Button(fallback);
    ImGui::PopID();
    return pressed;
}

// ------------------------------------------------------------------ lifecycle

int Editor::run() {
    if (!init()) return 1;
    while (running_) frame();
    shutdown();
    return 0;
}

bool Editor::init() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("GoBlocks: SDL_Init failed: %s", SDL_GetError());
        return false;
    }
    start_ticks_ = SDL_GetTicks();
    const float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    window_ = SDL_CreateWindow("GoBlocks", int(1600 * scale), int(900 * scale),
                               SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window_) {
        SDL_Log("GoBlocks: could not open a window: %s", SDL_GetError());
        return false;
    }
    device_ = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL |
                                      SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_METALLIB,
                                  false, nullptr);
    if (!device_ || !SDL_ClaimWindowForGPUDevice(device_, window_)) {
        SDL_Log("GoBlocks: no usable GPU (Vulkan, Metal or D3D12): %s", SDL_GetError());
        return false;
    }
    SDL_SetGPUSwapchainParameters(device_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                  SDL_GPU_PRESENTMODE_VSYNC);
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_ShowWindow(window_);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    layout_path_ = (config_dir() / "layout.ini").string();
    first_layout_ = !std::filesystem::exists(layout_path_);
    io.IniFilename = layout_path_.c_str();
    apply_theme(scale);

    ImGui_ImplSDL3_InitForSDLGPU(window_);
    ImGui_ImplSDLGPU3_InitInfo info{};
    info.Device = device_;
    info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    ImGui_ImplSDLGPU3_Init(&info);

    std::vector<std::string> problems;
    icons_.load(device_, data_dir() / "icons", 48, problems);
    for (auto& p : problems) log(LogLine::Warning, p);

    build_place();
    log(LogLine::Info, std::string("GoBlocks ") + GOBLOCKS_VERSION + " started. Offline engine: no online services.");
    log(LogLine::Info, std::string("GPU driver: ") + SDL_GetGPUDeviceDriver(device_));
    return true;
}

void Editor::shutdown() {
    SDL_WaitForGPUIdle(device_);
    icons_.release();
    ImGui_ImplSDL3_Shutdown();
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui::DestroyContext();
    selection_.clear();
    game_.reset();
    SDL_ReleaseWindowFromGPUDevice(device_, window_);
    SDL_DestroyGPUDevice(device_);
    SDL_DestroyWindow(window_);
    SDL_Quit();
}

void Editor::frame() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        ImGui_ImplSDL3_ProcessEvent(&e);
        if (e.type == SDL_EVENT_QUIT ||
            (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e.window.windowID == SDL_GetWindowID(window_)))
            running_ = false;
    }
    if (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) {
        SDL_Delay(10);
        return;
    }

    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    // Keyboard shortcuts that work anywhere outside text fields.
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Delete)) delete_selection();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K)) log_.clear();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_G)) group_selection();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_1)) tool_ = Tool::Select;
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_2)) tool_ = Tool::Move;
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_3)) tool_ = Tool::Scale;
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_4)) tool_ = Tool::Rotate;
    }

    draw_menu_bar();
    draw_ribbon();
    draw_status_bar();  // outermost: the very bottom row
    draw_command_bar();

    ImGuiID dock = ImGui::DockSpaceOverViewport(ImGui::GetID("GoBlocksDock"), ImGui::GetMainViewport());
    if (first_layout_) {
        default_layout(dock);
        first_layout_ = false;
    }
    draw_viewport();
    if (show_toolbox_) draw_toolbox();
    if (show_explorer_) draw_explorer();
    if (show_properties_) draw_properties();
    if (show_output_) draw_output();
    if (show_demo_) ImGui::ShowDemoWindow(&show_demo_);
    if (show_about_) {
        ImGui::OpenPopup("About GoBlocks");
        show_about_ = false;
    }
    if (ImGui::BeginPopupModal("About GoBlocks", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("GoBlocks %s", GOBLOCKS_VERSION);
        ImGui::TextColored(kTextDim, "Copyright (c) 2026 evepetal. All rights reserved.");
        ImGui::Separator();
        ImGui::TextUnformatted("Built with SDL3, Dear ImGui, Luau, NanoSVG and Lucide icons.");
        ImGui::TextUnformatted("Their licences are installed with GoBlocks in THIRD_PARTY_NOTICES.md.");
        if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ImGui::Render();
    ImDrawData* draw = ImGui::GetDrawData();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    SDL_GPUTexture* swap = nullptr;
    SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window_, &swap, nullptr, nullptr);
    if (swap && draw->DisplaySize.x > 0 && draw->DisplaySize.y > 0) {
        ImGui_ImplSDLGPU3_PrepareDrawData(draw, cmd);
        SDL_GPUColorTargetInfo target{};
        target.texture = swap;
        target.clear_color = SDL_FColor{0.09f, 0.10f, 0.12f, 1.0f};
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
        ImGui_ImplSDLGPU3_RenderDrawData(draw, cmd, pass);
        SDL_EndGPURenderPass(pass);
    }
    SDL_SubmitGPUCommandBuffer(cmd);
}

void Editor::apply_theme(float scale) {
    ImGuiStyle& s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 0;
    s.FrameRounding = 4;
    s.TabRounding = 4;
    s.GrabRounding = 4;
    s.PopupRounding = 6;
    s.WindowBorderSize = 1;
    s.FramePadding = ImVec2(6, 4);
    s.ItemSpacing = ImVec2(8, 5);
    s.WindowPadding = ImVec2(8, 8);
    s.IndentSpacing = 14;
    s.FontSizeBase = 15.0f;
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kTextDim;
    c[ImGuiCol_WindowBg] = rgb(30, 33, 39);
    c[ImGuiCol_ChildBg] = rgb(30, 33, 39);
    c[ImGuiCol_PopupBg] = rgb(36, 40, 47);
    c[ImGuiCol_Border] = rgb(52, 57, 66);
    c[ImGuiCol_FrameBg] = rgb(42, 46, 54);
    c[ImGuiCol_FrameBgHovered] = rgb(52, 57, 66);
    c[ImGuiCol_FrameBgActive] = rgb(60, 66, 76);
    c[ImGuiCol_TitleBg] = rgb(24, 26, 31);
    c[ImGuiCol_TitleBgActive] = rgb(24, 26, 31);
    c[ImGuiCol_MenuBarBg] = rgb(22, 24, 28);
    c[ImGuiCol_Header] = rgb(38, 166, 154, 0.35f);
    c[ImGuiCol_HeaderHovered] = rgb(38, 166, 154, 0.25f);
    c[ImGuiCol_HeaderActive] = rgb(38, 166, 154, 0.50f);
    c[ImGuiCol_Button] = rgb(42, 46, 54);
    c[ImGuiCol_ButtonHovered] = rgb(56, 62, 72);
    c[ImGuiCol_ButtonActive] = kAccent;
    c[ImGuiCol_CheckMark] = kAccentHover;
    c[ImGuiCol_SliderGrab] = kAccent;
    c[ImGuiCol_SliderGrabActive] = kAccentHover;
    c[ImGuiCol_Tab] = rgb(30, 33, 39);
    c[ImGuiCol_TabHovered] = rgb(56, 62, 72);
    c[ImGuiCol_TabSelected] = rgb(42, 46, 54);
    c[ImGuiCol_TabSelectedOverline] = kAccent;
    c[ImGuiCol_TabDimmed] = rgb(26, 28, 33);
    c[ImGuiCol_TabDimmedSelected] = rgb(36, 40, 47);
    c[ImGuiCol_DockingPreview] = rgb(38, 166, 154, 0.6f);
    c[ImGuiCol_SeparatorHovered] = kAccent;
    c[ImGuiCol_SeparatorActive] = kAccentHover;
    c[ImGuiCol_ResizeGrip] = rgb(0, 0, 0, 0);
    c[ImGuiCol_NavCursor] = kAccent;
    s.ScaleAllSizes(scale);
    s.FontScaleDpi = scale;
}

void Editor::default_layout(unsigned dockspace) {
    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, ImGui::GetMainViewport()->WorkSize);
    ImGuiID center = dockspace;
    ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.20f, nullptr, &center);
    ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.18f, nullptr, &center);
    ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.24f, nullptr, &center);
    ImGuiID right_bottom = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.55f, nullptr, &right);
    ImGui::DockBuilderDockWindow(kViewport, center);
    ImGui::DockBuilderDockWindow(kToolbox, left);
    ImGui::DockBuilderDockWindow(kExplorer, right);
    ImGui::DockBuilderDockWindow(kProperties, right_bottom);
    ImGui::DockBuilderDockWindow(kOutput, bottom);
    ImGui::DockBuilderFinish(dockspace);
}

// ------------------------------------------------------------------ place

void Editor::build_place() {
    game_ = Instance::create("DataModel", Access::Engine);
    game_->set("Name", std::string("Place1"), Access::Engine);
    auto add = [&](const char* cls, Instance* parent) {
        auto inst = Instance::create(cls, Access::Engine);
        inst->set_parent(parent);
        return inst.get();
    };
    Instance* ws = add("Workspace", game_.get());
    add("Camera", ws);
    Instance* base = add("Part", ws);
    base->set("Name", std::string("Baseplate"));
    base->set("Size", Vector3{512, 16, 512});
    CFrame at;
    at.pos = Vector3{0, -8, 0};
    base->set("CFrame", at);
    base->set("Anchored", true);
    base->set("Locked", true);
    base->set("Color", Color3{91 / 255.f, 93 / 255.f, 105 / 255.f});
    Instance* spawn = add("SpawnLocation", ws);
    spawn->set("Size", Vector3{12, 1, 12});
    at.pos = Vector3{0, 0.5f, 0};
    spawn->set("CFrame", at);
    spawn->set("Anchored", true);
    for (const char* s : {"Players", "Lighting", "ReplicatedStorage", "ServerScriptService",
                          "ServerStorage", "StarterGui", "StarterPack"})
        add(s, game_.get());
    Instance* sp = add("StarterPlayer", game_.get());
    add("StarterPlayerScripts", sp);
    add("StarterCharacterScripts", sp);
    add("Teams", game_.get());
    add("SoundService", game_.get());
}

Instance* Editor::service(const char* name) const { return game_->find_first_child(name); }

bool Editor::is_selected(Instance* inst) const {
    return std::find(selection_.begin(), selection_.end(), inst) != selection_.end();
}

void Editor::select(Instance* inst, bool additive) {
    if (!additive) selection_.clear();
    auto it = std::find(selection_.begin(), selection_.end(), inst);
    if (it != selection_.end()) selection_.erase(it);
    else selection_.push_back(inst);
}

void Editor::log(LogLine::Level level, std::string text) {
    log_.push_back({level, (SDL_GetTicks() - start_ticks_) / 1000.0, std::move(text)});
}

void Editor::later(const char* what, const char* milestone) {
    log(LogLine::Info, std::string(what) + " arrives in " + milestone + ".");
}

Instance* Editor::insert(const char* class_name, Instance* parent, bool sel) {
    try {
        auto inst = Instance::create(class_name);
        inst->set_parent(parent);
        if (sel) select(inst.get(), false);
        log(LogLine::Info, std::string("Inserted ") + class_name + " into " + parent->name() + ".");
        return inst.get();
    } catch (const PropertyError& e) {
        log(LogLine::Error, e.message);
        return nullptr;
    }
}

void Editor::insert_part(int shape) {
    Instance* p = insert("Part", service("Workspace"));
    if (!p) return;
    p->set("Shape", EnumValue{"PartType", shape});
    CFrame at;
    at.pos = Vector3{0, 4, 0};
    p->set("CFrame", at);
}

void Editor::insert_gui(const char* class_name) {
    Instance* parent = nullptr;
    for (Instance* s : selection_)
        if (s->is_a("GuiBase2d")) { parent = s; break; }
    if (!parent) {
        Instance* sg = service("StarterGui");
        parent = sg->find_first_child("ScreenGui");
        if (!parent) parent = insert("ScreenGui", sg, false);
    }
    if (Instance* g = insert(class_name, parent)) {
        if (g->is_a("GuiObject")) {
            g->set("Size", UDim2{{0, 200}, {0, 50}});
            g->set("Position", UDim2{{0.5f, -100}, {0.5f, -25}});
        }
    }
}

void Editor::delete_selection() {
    std::vector<Instance*> doomed;
    for (Instance* s : selection_)
        if (s != game_.get() && s->parent() != game_.get()) doomed.push_back(s);  // services stay
        else log(LogLine::Warning, s->name() + " cannot be deleted.");
    selection_.clear();
    for (Instance* d : doomed) d->set_parent(nullptr);  // the tree held the last reference
}

void Editor::group_selection() {
    std::vector<Instance*> parts;
    for (Instance* s : selection_)
        if (s->parent() && s->parent() != game_.get()) parts.push_back(s);
    if (parts.empty()) return;
    Instance* model = insert("Model", parts.front()->parent(), false);
    if (!model) return;
    for (Instance* p : parts) p->set_parent(model);
    selection_ = {model};
}

void Editor::set_on_selection(const char* prop, const Value& v) {
    for (Instance* s : selection_)
        if (Reflection::get().find_property(s->class_info(), prop)) s->set(prop, v);
}

void Editor::toggle_on_selection(const char* prop) {
    bool any_off = false;
    for (Instance* s : selection_)
        if (Reflection::get().find_property(s->class_info(), prop))
            any_off |= !std::get<bool>(s->get(prop));
    set_on_selection(prop, any_off);
}

// ------------------------------------------------------------------ bars

void Editor::draw_menu_bar() {
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New Place", "Ctrl+N")) {
            selection_.clear();
            build_place();
            log(LogLine::Info, "New place created.");
        }
        ImGui::MenuItem("Open Place...", "Ctrl+O", false, false);
        ImGui::MenuItem("Save Place", "Ctrl+S", false, false);
        ImGui::Separator();
        if (ImGui::MenuItem("Quit", "Ctrl+Q")) running_ = false;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        ImGui::MenuItem("Undo", "Ctrl+Z", false, false);
        ImGui::MenuItem("Redo", "Ctrl+Y", false, false);
        ImGui::Separator();
        if (ImGui::MenuItem("Group", "Ctrl+G", false, !selection_.empty())) group_selection();
        if (ImGui::MenuItem("Delete", "Del", false, !selection_.empty())) delete_selection();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem(kExplorer, nullptr, &show_explorer_);
        ImGui::MenuItem(kProperties, nullptr, &show_properties_);
        ImGui::MenuItem(kToolbox, nullptr, &show_toolbox_);
        ImGui::MenuItem(kOutput, nullptr, &show_output_);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Plugins")) {
        ImGui::MenuItem("Manage Plugins", nullptr, false, false);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Test")) {
        if (ImGui::MenuItem("Play", "F5")) later("Play mode", "M3");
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

bool Editor::ribbon_button(const char* action, const char* label, bool active, bool enabled) {
    const float icon = 26.0f * ImGui::GetStyle().FontScaleDpi;
    const float width = std::max(icon + 18.0f, ImGui::CalcTextSize(label).x + 10.0f);
    ImGui::BeginGroup();
    ImGui::PushID(action);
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
    ImGui::PushStyleColor(ImGuiCol_WindowBg, rgb(22, 24, 28));
    if (!ImGui::BeginViewportSideBar("##Ribbon", ImGui::GetMainViewport(), ImGuiDir_Up, height, flags)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return;
    }
    // Row 1: play controls on the left, tabs centred.
    if (icon_button("play", "play.start", "Play", kAccentHover))
        later("Play mode", "M3");
    ImGui::SameLine();
    if (icon_button("pause", "play.pause", "Pause", kText))
        later("Play mode", "M3");
    ImGui::SameLine();
    if (icon_button("stop", "play.stop", "Stop", kError))
        later("Play mode", "M3");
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
            if (ribbon_button("home.select", "Select", tool_ == Tool::Select)) tool_ = Tool::Select;
            if (ribbon_button("home.move", "Move", tool_ == Tool::Move)) tool_ = Tool::Move;
            if (ribbon_button("home.scale", "Scale", tool_ == Tool::Scale)) tool_ = Tool::Scale;
            if (ribbon_button("home.rotate", "Rotate", tool_ == Tool::Rotate)) tool_ = Tool::Rotate;
            if (ribbon_button("home.transform", "Transform", tool_ == Tool::Transform)) tool_ = Tool::Transform;
            // Snap settings, stacked like the reference layout.
            ImGui::BeginGroup();
            ImGui::PushItemWidth(80);
            ImGui::Checkbox("##snapmove", &snap_move_);
            ImGui::SameLine();
            ImGui::DragFloat("##movestep", &move_step_, 0.05f, 0.01f, 64.0f, "%.2f studs");
            ImGui::Checkbox("##snaprot", &snap_rotate_);
            ImGui::SameLine();
            ImGui::DragFloat("##rotstep", &rotate_step_, 1.0f, 1.0f, 180.0f, "%.0f deg");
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
            if (ribbon_button("home.select", "Select", tool_ == Tool::Select)) tool_ = Tool::Select;
            if (ribbon_button("home.move", "Move", tool_ == Tool::Move)) tool_ = Tool::Move;
            if (ribbon_button("home.scale", "Scale", tool_ == Tool::Scale)) tool_ = Tool::Scale;
            if (ribbon_button("home.rotate", "Rotate", tool_ == Tool::Rotate)) tool_ = Tool::Rotate;
            divider();
            if (ribbon_button("model.union", "Union", false, has_sel)) later("Union", "M4");
            if (ribbon_button("model.intersect", "Intersect", false, has_sel)) later("Intersect", "M4");
            if (ribbon_button("model.negate", "Negate", false, has_sel)) later("Negate", "M4");
            if (ribbon_button("model.separate", "Separate", false, has_sel)) later("Separate", "M4");
            divider();
            if (ribbon_button("model.pivot", "Pivot")) later("Pivot editing", "M2");
            if (ribbon_button("model.align", "Align", false, has_sel)) later("The align tool", "M2");
            if (ribbon_button("model.constraints", "Constraints")) insert("WeldConstraint", has_sel ? selection_.front() : service("Workspace"));
            divider();
            if (ribbon_button("home.group", "Group", false, has_sel)) group_selection();
            if (ribbon_button("home.anchor", "Anchor", false, has_sel)) toggle_on_selection("Anchored");
            break;
        case 2:  // Avatar
            if (ribbon_button("avatar.settings", "Settings")) later("Avatar settings", "a release after 0.1");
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
            if (ribbon_button("plugins.manage", "Manage")) later("Plugins", "M5");
            ImGui::TextColored(kTextDim, "Installed plugins add their buttons here (M5).");
            break;
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void Editor::draw_command_bar() {
    ImGui::PushStyleColor(ImGuiCol_WindowBg, rgb(22, 24, 28));
    if (ImGui::BeginViewportSideBar("##CommandBar", ImGui::GetMainViewport(), ImGuiDir_Down,
                                    ImGui::GetFrameHeight() + 8, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings)) {
        static int hist = -1;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 60);
        ImGuiInputTextFlags f = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory;
        auto cb = [](ImGuiInputTextCallbackData* d) -> int {
            auto* self = static_cast<Editor*>(d->UserData);
            if (self->history_.empty()) return 0;
            if (d->EventKey == ImGuiKey_UpArrow) hist = hist < 0 ? int(self->history_.size()) - 1 : std::max(0, hist - 1);
            if (d->EventKey == ImGuiKey_DownArrow) hist = hist < 0 ? -1 : std::min(int(self->history_.size()) - 1, hist + 1);
            if (hist >= 0) {
                d->DeleteChars(0, d->BufTextLen);
                d->InsertChars(0, self->history_[size_t(hist)].c_str());
            }
            return 0;
        };
        bool run = ImGui::InputTextWithHint("##cmd", "Run a command (Luau arrives in M3); Up and Down for history",
                                            command_, sizeof command_, f, cb, this);
        ImGui::SameLine();
        run |= ImGui::Button("Run");
        if (run && command_[0]) {
            history_.emplace_back(command_);
            hist = -1;
            log(LogLine::Input, std::string("> ") + command_);
            later("Running Luau from the command bar", "M3");
            command_[0] = 0;
            ImGui::SetKeyboardFocusHere(-1);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void Editor::draw_status_bar() {
    ImGui::PushStyleColor(ImGuiCol_WindowBg, rgb(22, 24, 28));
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

// ------------------------------------------------------------------ panels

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
        for (const auto& s : services) draw_explorer_node(s.get());
        ImGui::EndChild();
    }
    ImGui::End();
}

void Editor::draw_properties() {
    std::string title = selection_.size() == 1
                            ? std::string(kProperties) + " - " + std::string(selection_[0]->class_name()) + " \"" +
                                  selection_[0]->name() + "\"###" + kProperties
                            : std::string(kProperties) + "###" + kProperties;
    if (!ImGui::Begin(title.c_str(), &show_properties_)) {
        ImGui::End();
        return;
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "Filter Properties", properties_search_, sizeof properties_search_);
    if (selection_.size() != 1) {
        ImGui::TextColored(kTextDim, selection_.empty() ? "Select an object to see its properties."
                                                        : "Editing several objects at once arrives in M2.");
        ImGui::End();
        return;
    }
    Instance* inst = selection_[0];
    const Reflection& r = Reflection::get();

    // Group properties by category in the order the database lists them.
    std::vector<std::string> order;
    std::map<std::string, std::vector<const api::PropInfo*>> groups;
    for (const api::PropInfo* p : r.properties(inst->class_info())) {
        if ((p->flags & api::Hidden) || !contains_ci(p->name, properties_search_)) continue;
        if (!groups.count(p->category)) order.push_back(p->category);
        groups[p->category].push_back(p);
    }
    ImGui::PushStyleColor(ImGuiCol_Header, rgb(42, 46, 54));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, rgb(52, 57, 66));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, rgb(60, 66, 76));
    for (const std::string& cat : order) {
        if (!ImGui::CollapsingHeader(cat.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) continue;
        if (!ImGui::BeginTable(cat.c_str(), 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) continue;
        ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 0.45f);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.55f);
        for (const api::PropInfo* p : groups[cat]) {
            const bool ro = (p->flags & api::ReadOnly) || std::string_view(p->name) == "Parent" ||
                            std::string_view(p->name) == "ClassName";
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(ro ? kTextDim : kText, "%s", p->name);
            ImGui::TableSetColumnIndex(1);
            ImGui::PushID(p->name);
            ImGui::SetNextItemWidth(-1);
            ImGui::BeginDisabled(ro);
            Value v = inst->get(p->name, Access::Engine);
            bool changed = false;
            std::visit(
                [&](auto& x) {
                    using X = std::decay_t<decltype(x)>;
                    if constexpr (std::is_same_v<X, bool>) changed = ImGui::Checkbox("##v", &x);
                    else if constexpr (std::is_same_v<X, int64_t>) changed = ImGui::DragScalar("##v", ImGuiDataType_S64, &x, 1.0f);
                    else if constexpr (std::is_same_v<X, double>) changed = ImGui::DragScalar("##v", ImGuiDataType_Double, &x, 0.05f, nullptr, nullptr, "%.3f");
                    else if constexpr (std::is_same_v<X, std::string>) changed = ImGui::InputText("##v", &x, ImGuiInputTextFlags_EnterReturnsTrue);
                    else if constexpr (std::is_same_v<X, Color3>) changed = ImGui::ColorEdit3("##v", &x.r, ImGuiColorEditFlags_Uint8);
                    else if constexpr (std::is_same_v<X, Vector3>) changed = ImGui::DragFloat3("##v", &x.x, 0.1f);
                    else if constexpr (std::is_same_v<X, Vector2>) changed = ImGui::DragFloat2("##v", &x.x, 0.1f);
                    else if constexpr (std::is_same_v<X, CFrame>) changed = ImGui::DragFloat3("##v", &x.pos.x, 0.1f);
                    else if constexpr (std::is_same_v<X, UDim>) {
                        float s[2] = {x.scale, float(x.offset)};
                        if ((changed = ImGui::DragFloat2("##v", s, 0.01f))) x = UDim{s[0], int32_t(s[1])};
                    } else if constexpr (std::is_same_v<X, UDim2>) {
                        float s[4] = {x.x.scale, float(x.x.offset), x.y.scale, float(x.y.offset)};
                        if ((changed = ImGui::DragFloat4("##v", s, 0.01f)))
                            x = UDim2{{s[0], int32_t(s[1])}, {s[2], int32_t(s[3])}};
                    } else if constexpr (std::is_same_v<X, Rect>) changed = ImGui::DragFloat4("##v", &x.min.x, 0.5f);
                    else if constexpr (std::is_same_v<X, BrickColor>) changed = ImGui::DragInt("##v", &x.number, 1.0f, 1, 1032);
                    else if constexpr (std::is_same_v<X, EnumValue>) {
                        const api::EnumInfo* e = r.find_enum(p->type_arg);
                        if (ImGui::BeginCombo("##v", enum_item_name(e, x.value))) {
                            for (uint16_t i = 0; e && i < e->count; ++i)
                                if (ImGui::Selectable(e->items[i].name, e->items[i].value == x.value)) {
                                    x.value = e->items[i].value;
                                    changed = true;
                                }
                            ImGui::EndCombo();
                        }
                    } else if constexpr (std::is_same_v<X, InstanceRef>) {
                        ImGui::TextUnformatted(x.ptr ? x.ptr->name().c_str() : "nil");
                    } else if constexpr (std::is_same_v<X, std::optional<PhysicalProperties>>) {
                        ImGui::TextUnformatted(x ? "Custom" : "Default");
                    } else {
                        ImGui::TextColored(kTextDim, "-");
                    }
                },
                v);
            ImGui::EndDisabled();
            if (changed && !ro) {
                try {
                    inst->set(p->name, v, Access::Engine);
                } catch (const PropertyError& e) {
                    log(LogLine::Error, e.message);
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleColor(3);
    ImGui::End();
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
            ImGui::TextWrapped("Models and plugins you save on this computer appear here. Saving arrives in M2.");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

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

void Editor::draw_viewport() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (ImGui::Begin(kViewport, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse)) {
        // Placeholder until the 3D renderer lands in M1: a sky and a stud
        // grid in perspective, drawn in 2D.
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::GetContentRegionAvail();
        const ImVec2 b(a.x + size.x, a.y + size.y);
        const float horizon = a.y + size.y * 0.36f;
        dl->AddRectFilledMultiColor(a, ImVec2(b.x, horizon), IM_COL32(110, 170, 225, 255), IM_COL32(110, 170, 225, 255),
                                    IM_COL32(196, 222, 240, 255), IM_COL32(196, 222, 240, 255));
        dl->AddRectFilledMultiColor(ImVec2(a.x, horizon), b, IM_COL32(120, 126, 140, 255), IM_COL32(120, 126, 140, 255),
                                    IM_COL32(78, 84, 98, 255), IM_COL32(78, 84, 98, 255));
        const float cx = a.x + size.x / 2;
        const ImU32 grid = IM_COL32(60, 64, 76, 160);
        for (int i = -40; i <= 40; ++i) {  // lines running away from the camera
            const float x_far = cx + i * size.x * 0.012f, x_near = cx + i * size.x * 0.12f;
            dl->AddLine(ImVec2(x_far, horizon), ImVec2(x_near, b.y), grid);
        }
        for (int j = 1; j < 40; ++j) {  // lines across, closer together near the horizon
            const float y = horizon + (b.y - horizon) * (1.0f / (1.0f + (40 - j) * 0.25f));
            dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), grid);
        }
        int parts = 0;
        std::vector<Instance*> stack{service("Workspace")};
        while (!stack.empty()) {
            Instance* i = stack.back();
            stack.pop_back();
            parts += i->is_a("BasePart");
            for (auto& c : i->children()) stack.push_back(c.get());
        }
        char note[160];
        std::snprintf(note, sizeof note, "3D view arrives in M1  |  Workspace has %d part%s", parts, parts == 1 ? "" : "s");
        dl->AddText(ImVec2(a.x + 12, b.y - ImGui::GetTextLineHeight() - 10), IM_COL32(255, 255, 255, 220), note);
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

}  // namespace goblocks::editor
