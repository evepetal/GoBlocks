// Editor lifecycle: opens the window and GPU device, runs the frame loop,
// and lays out the panels. Each panel is drawn by its own file.
#include "editor.hpp"

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>
#include <imgui_internal.h>

#include <filesystem>

#include "engine/profile/profiler.hpp"
#include "paths.hpp"
#include "style.hpp"

#ifndef GOBLOCKS_VERSION
#define GOBLOCKS_VERSION "0.0.0-dev"
#endif

namespace goblocks::editor {

int Editor::run(const std::filesystem::path& file) {
    if (!init()) return 1;
    if (!file.empty()) open_path(file);
    while (running_) frame();
    shutdown();
    return 0;
}

bool Editor::init() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("GoBlocks: SDL_Init failed: %s", SDL_GetError());
        return false;
    }
    // Gamepads are optional: without them (no udev in a sandbox) play
    // input still has the keyboard and mouse.
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) SDL_Log("GoBlocks: no gamepad support: %s", SDL_GetError());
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
        no_gpu_ = true;
        return false;
    }
    SDL_SetGPUSwapchainParameters(device_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                  test_mode_ ? SDL_GPU_PRESENTMODE_IMMEDIATE : SDL_GPU_PRESENTMODE_VSYNC);
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_ShowWindow(window_);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    if (test_mode_) {
        io.IniFilename = nullptr;  // always the default layout, never touch the user's
        first_layout_ = true;
    } else {
        layout_path_ = (config_dir() / "layout.ini").string();
        first_layout_ = !std::filesystem::exists(layout_path_);
        io.IniFilename = layout_path_.c_str();
        settings_path_ = config_dir() / "settings.ini";
        settings_.load(settings_path_);
    }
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

    std::string render_error;
    if (!renderer_.init(device_, &render_error))
        log(LogLine::Warning, "3D view unavailable: " + render_error);

    start_plugins();
    build_place();
    log(LogLine::Info, std::string("GoBlocks ") + GOBLOCKS_VERSION + " started. Offline engine: no online services.");
    plugins_->load_all();
    log(LogLine::Info, std::string("GPU driver: ") + SDL_GetGPUDeviceDriver(device_));
    return true;
}

void Editor::shutdown() {
    stop_plugins();  // before the place, history and selection it points at
    selection_service_.reset();
    SDL_WaitForGPUIdle(device_);
    icons_.release();
    renderer_.release();
    ImGui_ImplSDL3_Shutdown();
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui::DestroyContext();
    selection_.clear();
    game_.reset();
    for (SDL_Gamepad*& pad : gamepads_) {
        if (pad) SDL_CloseGamepad(pad);
        pad = nullptr;
    }
    SDL_ReleaseWindowFromGPUDevice(device_, window_);
    SDL_DestroyGPUDevice(device_);
    SDL_DestroyWindow(window_);
    SDL_Quit();
}

void Editor::frame() {
    profile::Profiler& prof = profile::Profiler::get();
    // The frame starts here so the timeline shows event handling too. A
    // minimised window returns below and its frame is filed by the next
    // begin_frame, which ends an open frame first.
    prof.begin_frame();
    prof.begin_zone("Events");
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        ImGui_ImplSDL3_ProcessEvent(&e);
        // Pick up plugins added or edited while the editor was in the background.
        if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED && plugins_) plugins_->rescan();
        if (e.type >= SDL_EVENT_GAMEPAD_AXIS_MOTION && e.type <= SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED) gamepad_event(e);
        if (e.type == SDL_EVENT_QUIT ||
            (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e.window.windowID == SDL_GetWindowID(window_)))
            leave_place(Leave::Quit);
    }
    prof.end_zone();
    if (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) {
        prof.end_frame();
        SDL_Delay(10);
        return;
    }

    poll_dialogs();

    sync_selection(true);  // take what plugins selected

    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    // Keyboard shortcuts that work anywhere outside text fields.
    ImGuiIO& io = ImGui::GetIO();
    // No shortcuts mid-drag: a Delete or Group would land inside the
    // drag's undo recording, and cancelling the drag would undo it too.
    if (!io.WantTextInput && !tools_.dragging()) {
        if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) delete_selection();
        // Keys from Studio's shortcut list.
        const bool ctrl_only = io.KeyCtrl && !io.KeyShift && !io.KeyAlt;
        if (ctrl_only && ImGui::IsKeyPressed(ImGuiKey_C)) copy_selection();
        if (ctrl_only && ImGui::IsKeyPressed(ImGuiKey_X)) cut_selection();
        if (io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_V)) paste(io.KeyShift);
        if (ctrl_only && ImGui::IsKeyPressed(ImGuiKey_D)) duplicate_selection();
        if (ctrl_only && ImGui::IsKeyPressed(ImGuiKey_A)) select_all();
        if (ctrl_only && ImGui::IsKeyPressed(ImGuiKey_U)) ungroup_selection();
        if (ctrl_only && ImGui::IsKeyPressed(ImGuiKey_I, false)) insert_object_requested_ = true;
        if (io.KeyCtrl && io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_G)) group_selection("Folder");
        if (io.KeyAlt && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) toggle_on_selection("Anchored");
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
            selection_.clear();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K)) log_.clear();
        if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_N)) leave_place(Leave::NewPlace);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O)) leave_place(Leave::OpenDialog);
        if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S)) save();
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S)) save_dialog();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Q)) leave_place(Leave::Quit);
        if (io.KeyAlt && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) show_settings_ = true;
        if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z)) undo();
        if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Y) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z)))) redo();
        if (ctrl_only && ImGui::IsKeyPressed(ImGuiKey_G)) group_selection();
        // Studio's solid modelling shortcuts.
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_G)) combine_selection(false);
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_I)) combine_selection(true);
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_N)) negate_selection();
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_U)) separate_selection();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_1)) pick_tool(Tool::Select);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_2)) pick_tool(Tool::Move);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_3)) pick_tool(Tool::Scale);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_4)) pick_tool(Tool::Rotate);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_L, false)) tool_local_ = !tool_local_;
        // F5 plays (or resumes when paused), Shift+F5 stops, as in Studio.
        if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
            if (io.KeyShift) stop_play();
            else start_play();
        }
        if (io.KeyCtrl && io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_F6, false)) show_profiler_ = !show_profiler_;
    }

    {
        GOBLOCKS_PROFILE_ZONE("Play step");
        step_play(io.DeltaTime);  // physics before anything draws this frame's place
    }
    {
        // Plugins run task.wait and Heartbeat-style loops in edit mode too.
        GOBLOCKS_PROFILE_ZONE("Plugins");
        if (plugin_runner_) plugin_runner_->step(SDL_GetTicks() / 1000.0);
    }
    prof.begin_zone("Panels");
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
    draw_script_tabs();
    if (show_profiler_) draw_profiler();
    if (show_demo_) ImGui::ShowDemoWindow(&show_demo_);
    draw_unsaved_prompt();
    draw_insert_object();
    draw_plugin_manager();
    draw_settings();
    draw_avatar_settings();
    if (show_about_) {
        ImGui::OpenPopup("About GoBlocks");
        show_about_ = false;
    }
    if (ImGui::BeginPopupModal("About GoBlocks", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("GoBlocks %s", GOBLOCKS_VERSION);
        ImGui::TextColored(kTextDim, "Copyright 2026 The GoBlocks Authors. Apache License 2.0.");
        ImGui::Separator();
        ImGui::TextUnformatted("Built with SDL3, Dear ImGui, Luau, NanoSVG and Lucide icons.");
        ImGui::TextUnformatted("Their licences are installed with GoBlocks in THIRD_PARTY_NOTICES.md.");
        if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // Property edits are written while the user drags or types; once no
    // widget is held any more, they become one undo step.
    if (!history_->pending().empty()) set_dirty(true);  // edits from any source, tools included
    // Typing in a script tab is one step too, closed once the tab lets go.
    if (!ImGui::IsAnyItemActive() && !script_typing() && !history_->pending().empty()) checkpoint(pending_step_);
    sync_selection(false);  // give plugins what the editor selected
    prof.end_zone();  // Panels

    prof.begin_zone("Render");
    ImGui::Render();
    ImDrawData* draw = ImGui::GetDrawData();
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    render_viewport(cmd);  // the 3D pass, into the texture the Viewport panel shows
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
    prof.end_zone();  // Render
    {
        // Includes waiting for the GPU when it is behind, which is often
        // where a slow frame's time really goes.
        GOBLOCKS_PROFILE_ZONE("Submit");
        SDL_SubmitGPUCommandBuffer(cmd);
    }
    prof.end_frame();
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
    ImGui::DockBuilderDockWindow(kProfiler, bottom);  // a tab beside Output
    ImGui::DockBuilderFinish(dockspace);
}

}  // namespace goblocks::editor
