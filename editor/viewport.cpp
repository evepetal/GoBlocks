// Viewport panel: the 3D view of Workspace.
//
// Each frame draw_viewport() shows the renderer's texture as an image,
// turns mouse and keyboard input into camera moves and clicks into
// selection, and later render_viewport() records the 3D pass that fills
// the texture. The drawing itself lives in engine/render.
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "editor.hpp"
#include "engine/gui/gui_layout.hpp"
#include "engine/render/scene.hpp"
#include "style.hpp"

namespace goblocks::editor {

namespace {

Instance* place_camera(Instance* workspace) {
    if (!workspace) return nullptr;
    Value v = workspace->get("CurrentCamera", Access::Engine);
    if (auto* ref = std::get_if<InstanceRef>(&v); ref && ref->get()) return ref->get();
    for (auto& c : workspace->children())
        if (c->is_a("Camera")) return c.get();
    return nullptr;
}

// Which interface the viewport shows: the local player's PlayerGui while
// playing, otherwise StarterGui (as Studio shows it while editing) when
// its ShowDevelopmentGui is on. Null when there is nothing to show.
const Instance* interface_root(Instance* players, Instance* starter_gui) {
    if (players) {
        Value v = players->get("LocalPlayer", Access::Engine);
        if (auto* ref = std::get_if<InstanceRef>(&v); ref && ref->get())
            for (auto& c : ref->get()->children())
                if (c->is_a("PlayerGui")) return c.get();
    }
    if (!starter_gui) return nullptr;
    Value show = starter_gui->get("ShowDevelopmentGui", Access::Engine);
    auto* on = std::get_if<bool>(&show);
    return (!on || *on) ? starter_gui : nullptr;
}

bool is_locked(const Instance* inst) {
    Value v = inst->get("Locked", Access::Engine);
    auto* b = std::get_if<bool>(&v);
    return b && *b;
}

}  // namespace

void Editor::draw_viewport() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoCollapse;
    if (ImGui::Begin(kViewport, nullptr, flags)) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::GetContentRegionAvail();
        const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
        view_width_ = int(size.x * scale.x);
        view_height_ = int(size.y * scale.y);
        view_scale_ = scale.y > 0 ? scale.y : 1;

        Instance* ws = service("Workspace");
        scene_.attach(ws);  // free when it is the same Workspace as last frame
        scene_.set_detail_origin(camera_.position());  // far unions get simpler meshes (RenderFidelity)
        scene_.update();
        // Particles run in Edit too, as in Studio, so emitters can be tuned
        // without playing; a paused Play freezes them.
        const Uint64 now = SDL_GetTicks();
        const float dt = particle_ticks_ ? std::min(float(now - particle_ticks_) / 1000.0f, 0.1f) : 0.0f;
        particle_ticks_ = now;
        particles_.step(playing() && play_paused_ ? 0.0f : dt, scene_.emitters());

        if (SDL_GPUTexture* tex = renderer_.prepare(view_width_, view_height_)) {
            ImGui::Image(ImTextureRef(ImTextureID(tex)), size);
            viewport_input(size.x, size.y, origin.x, origin.y);
        } else {
            // No 3D (no Vulkan driver, or the panel is too small): say why
            // instead of leaving a blank panel.
            ImGui::Dummy(size);
            if (!renderer_.ready()) {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(60, 66, 78, 255));
                dl->AddText(ImVec2(origin.x + 12, origin.y + 12), IM_COL32(255, 255, 255, 220),
                            "The 3D view needs a Vulkan GPU driver. See the Output panel.");
            }
        }

        // View settings gear in the top right corner, as in Studio.
        ImGui::SetCursorScreenPos(ImVec2(origin.x + size.x - 34, origin.y + 6));
        if (icon_button("view_settings", "panel.settings", "View", kText)) ImGui::OpenPopup("ViewSettings");
        if (ImGui::BeginPopup("ViewSettings")) {
            // These edit the same settings the Settings window shows.
            bool grid = settings_.boolean("view.grid");
            if (ImGui::Checkbox("Show stud grid", &grid)) settings_.set("view.grid", grid);
            float speed = float(settings_.number("camera.speed")), fov = float(settings_.number("camera.fov"));
            ImGui::SetNextItemWidth(160);
            if (ImGui::SliderFloat("Camera speed", &speed, 4, 256, "%.0f studs/s", ImGuiSliderFlags_Logarithmic))
                settings_.set("camera.speed", speed);
            ImGui::SetNextItemWidth(160);
            if (ImGui::SliderFloat("Field of view", &fov, 20, 120, "%.0f deg")) settings_.set("camera.fov", fov);
            if (ImGui::MenuItem("More settings...", "Alt+S")) show_settings_ = true;
            ImGui::EndPopup();
        }
    } else {
        // Panel hidden behind another tab: skip the 3D pass until it shows.
        view_width_ = view_height_ = 0;
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void Editor::viewport_input(float width, float height, float origin_x, float origin_y) {
    ImGuiIO& io = ImGui::GetIO();
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    // The hotbar draws over the view; a press on it is not a press in the world.
    const bool over_view = ImGui::IsItemHovered();
    const bool over_bar = playing() && play_hotbar(width, height, origin_x, origin_y, over_view, focused);
    const bool hovered = over_view && !over_bar;
    const float aspect = width / std::max(height, 1.0f);
    auto pointer_ray = [&] {
        const float nx = (io.MousePos.x - origin_x) / width * 2 - 1;
        const float ny = 1 - (io.MousePos.y - origin_y) / height * 2;
        return camera_.ray(nx, ny, aspect);
    };

    // An active plugin tool sees the pointer first (plugin_input.cpp) and
    // replaces the editor's handles. Otherwise the transform tools do:
    // while one is over a handle or dragging, the press is theirs, not the
    // camera's or a click.
    const bool plugin_exclusive = plugin_mouse_input(width, height, origin_x, origin_y, hovered);
    const bool plugin_tool = plugins_ && plugins_->active_plugin();
    const bool used = plugin_exclusive || (!plugin_tool && run_tools(width, height, origin_x, origin_y, hovered).captured);

    // Drags belong to the view only if they start there, and keep going if
    // the pointer leaves it mid-drag.
    if (hovered && !used && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) looking_ = true;
    if (hovered && !used && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) panning_ = true;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) looking_ = false;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) panning_ = false;
    if (looking_ || panning_) ImGui::SetWindowFocus();

    // Settings reach the camera here, so a change takes effect next frame.
    camera_.move_speed = float(settings_.number("camera.speed"));
    camera_.fov_y_degrees = float(settings_.number("camera.fov"));
    camera_.look_speed = 0.005f * float(settings_.number("camera.look"));

    render::CameraInput in;
    in.dt = io.DeltaTime;
    in.viewport_height = height;
    if (looking_) {
        in.look_dx = io.MouseDelta.x;
        in.look_dy = io.MouseDelta.y;
    }
    if (panning_) {
        in.pan_dx = io.MouseDelta.x;
        in.pan_dy = io.MouseDelta.y;
    }
    // While playing, the wheel scrolls a ScrollingFrame under the pointer
    // (last frame's layout; GUI pixels are ImGui's units here) before it
    // zooms. Zooming stays possible while merely hovering a handle.
    const bool gui_scrolled = hovered && playing() && io.MouseWheel != 0 &&
                              gui::scroll_at(gui_, {io.MousePos.x - origin_x, io.MousePos.y - origin_y}, io.MouseWheel);
    if (hovered && !gui_scrolled && !tools_.dragging() && io.MouseWheel != 0) {
        in.zoom = io.MouseWheel;
        if (settings_.boolean("camera.zoom_to_cursor")) in.zoom_direction = pointer_ray().direction;
    }
    // Keys move the camera while the view has focus, but never while typing
    // or holding Ctrl or Alt (Ctrl+S and friends are editor shortcuts).
    if ((focused || looking_) && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt) {
        in.forward = ImGui::IsKeyDown(ImGuiKey_W);
        in.back = ImGui::IsKeyDown(ImGuiKey_S);
        in.left = ImGui::IsKeyDown(ImGuiKey_A);
        in.right = ImGui::IsKeyDown(ImGuiKey_D);
        in.down = ImGui::IsKeyDown(ImGuiKey_Q);
        in.up = ImGui::IsKeyDown(ImGuiKey_E);
        in.slow = io.KeyShift;
        if (ImGui::IsKeyPressed(ImGuiKey_Comma)) in.turn = -1;
        if (ImGui::IsKeyPressed(ImGuiKey_Period)) in.turn = 1;
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) focus_selection();
    }
    if (!update_follow_camera(in, (focused || looking_) && !io.WantTextInput && !io.KeyCtrl)) camera_.update(in);
    if (playing()) play_input(origin_x, origin_y, hovered, focused);

    // A right click that did not turn the camera opens the object menu; it
    // selects the part under the pointer first, unless that is already selected.
    if (hovered && !used && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4)) {
        const Instance* hit = render::pick_part(scene_.parts(), pointer_ray());
        if (hit && !is_locked(hit) && !is_selected(const_cast<Instance*>(hit))) select(const_cast<Instance*>(hit), false);
        ImGui::OpenPopup("##object_menu");
    }
    if (ImGui::BeginPopup("##object_menu")) {
        draw_object_menu_items();
        ImGui::EndPopup();
    }

    // A left click that did not drag picks the part under the pointer, as
    // in Studio: locked parts (the baseplate) cannot be clicked, and Shift
    // or Ctrl adds to the selection. Clicking empty space clears it.
    if (hovered && !used && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
        ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x == 0 &&
        ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y == 0) {
        const Instance* hit = render::pick_part(scene_.parts(), pointer_ray());
        const bool additive = io.KeyShift || io.KeyCtrl;
        if (hit && !is_locked(hit)) {
            // Clicking a part inside a Model selects the whole Model, unless
            // Alt is held, matching Studio's default.
            Instance* target = const_cast<Instance*>(hit);
            if (!io.KeyAlt) {
                Instance* ws = service("Workspace");
                for (Instance* p = target->parent(); p && p != ws; p = p->parent())
                    if (p->is_a("Model")) target = p;
            }
            select(target, additive);
        } else if (!additive) {
            selection_.clear();
        }
    }

    // Keep the place's Camera object in step, so scripts and plugins (and
    // saved places) see where the editor is looking.
    // When undo history is wired into the editor, these writes must not be
    // recorded: camera moves are not edits, and recording them would fill
    // undo and clear redo on every mouse move. Pause recording around them
    // (or have History ignore Workspace.CurrentCamera).
    if (Instance* cam = place_camera(service("Workspace"))) {
        CFrame cf;
        const render::Vec3 p = camera_.position(), f = camera_.focus();
        cf.pos = {p.x, p.y, p.z};
        cf.rot = camera_.rotation_rows();
        cam->set("CFrame", cf, Access::Engine);
        CFrame focus;
        focus.pos = {f.x, f.y, f.z};
        cam->set("Focus", focus, Access::Engine);
        cam->set("FieldOfView", double(camera_.fov_y_degrees), Access::Engine);
    }
}

bool Editor::update_follow_camera(const render::CameraInput& in, bool keys_active) {
    if (!playing()) return false;
    Instance* cam = place_camera(service("Workspace"));
    if (!cam) return false;
    const Value type = cam->get("CameraType", Access::Engine);
    const EnumValue* type_value = std::get_if<EnumValue>(&type);
    Instance* humanoid = std::get<InstanceRef>(cam->get("CameraSubject", Access::Engine)).get();
    if (!type_value || type_value->value != 5 /* Custom */ || !humanoid || !humanoid->is_a("Humanoid")) return false;
    Instance* root = std::get<InstanceRef>(humanoid->get("RootPart", Access::Engine)).get();
    if (!root) return false;

    const CFrame root_cf = std::get<CFrame>(root->get("CFrame", Access::Engine));
    if (!following_) {
        follow_camera_.face(std::atan2(root_cf.rot[2], root_cf.rot[8]));
        following_ = true;
    }
    characters::FollowCameraInput fin;
    fin.look_dx = in.look_dx;
    fin.look_dy = in.look_dy;
    fin.zoom = in.zoom;
    follow_camera_.update(fin);
    // Looks at a point a little above the root part, about the head.
    const Vector3 focus{root_cf.pos.x, root_cf.pos.y + 1.5f, root_cf.pos.z};
    const Vector3 at = follow_camera_.position(focus);
    camera_.look_at({at.x, at.y, at.z}, {focus.x, focus.y, focus.z});

    // The keys walk the character, relative to where the camera looks. The
    // server owns the humanoid, so the order goes to its copy. Until the
    // input module (UserInputService) exists this is the only source.
    // shortcut: no gamepad or mobile controls; the input module adds them.
    Instance* target = show_server_ ? humanoid : replicator_->server_twin(*humanoid);
    if (!target || show_server_) return true;
    float forward = 0, right = 0;
    bool jump = false;
    if (keys_active) {
        forward = float(ImGui::IsKeyDown(ImGuiKey_W)) - float(ImGui::IsKeyDown(ImGuiKey_S));
        right = float(ImGui::IsKeyDown(ImGuiKey_D)) - float(ImGui::IsKeyDown(ImGuiKey_A));
        jump = ImGui::IsKeyDown(ImGuiKey_Space);
    }
    const render::Vec3 look = camera_.look_vector(), side = camera_.right_vector();
    Vector3 dir{look.x * forward + side.x * right, 0, look.z * forward + side.z * right};
    const float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
    if (len > 1) dir = {dir.x / len, 0, dir.z / len};
    if (!play_paused_) {
        target->set("MoveDirection", dir, Access::Engine);
        if (jump) target->set("Jump", true, Access::Engine);
    }
    return true;
}

void Editor::render_viewport(SDL_GPUCommandBuffer* cmd) {
    if (!renderer_.ready() || view_width_ <= 0 || view_height_ <= 0) return;
    Instance* ws = service("Workspace");
    if (!ws) return;
    render::FrameInput frame;
    const float aspect = float(view_width_) / float(view_height_);
    // Only what the camera can see is sent to the GPU.
    scene_.cull(camera_.projection(aspect) * camera_.view(), &visible_);
    frame.parts = &visible_;
    frame.grid = render::find_grid_plane(*ws);
    frame.show_grid = settings_.boolean("view.grid");
    frame.lighting = render::read_lighting(service("Lighting"));
    frame.post = render::read_post_effects(service("Lighting"), place_camera(ws));
    // Sun shadows: the parts the sun's view can see may cast, including
    // ones outside the camera's view (a tower behind the camera still
    // shadows the ground in front of it).
    if (frame.lighting.global_shadows) {
        frame.shadow = render::fit_shadow_view(camera_, aspect, frame.lighting.sun_direction);
        scene_.cull(frame.shadow.view_projection, &casters_);
        frame.casters = &casters_;
    }
    particles_.quads({camera_.position(), camera_.right_vector(), camera_.up_vector()}, &particle_quads_);
    frame.particles = &particle_quads_;
    frame.camera = &camera_;
    frame.time = float(SDL_GetTicks() - start_ticks_) / 1000.0f;
    // The interfaces: BillboardGuis and SurfaceGuis in the Workspace or
    // the shown interface root, then the on-screen interface, laid out in
    // GUI pixels over the viewport.
    gui_ = {};
    gui_text_.set_raster_scale(view_scale_);
    gui_text_.begin_frame();
    const Instance* root = interface_root(service("Players"), service("StarterGui"));
    gui::WorldView view;
    const render::Vec3 eye = camera_.position(), right = camera_.right_vector(), up = camera_.up_vector(),
                       look = camera_.look_vector();
    view.eye = {eye.x, eye.y, eye.z};
    view.right = {right.x, right.y, right.z};
    view.up = {up.x, up.y, up.z};
    view.back = {-look.x, -look.y, -look.z};
    view.pixels_per_stud = float(view_height_) / view_scale_ /
                           (2 * std::tan(camera_.fov_y_degrees * 3.14159265f / 360));
    world_gui_ = gui::build_world_gui({ws, root}, view, &gui_text_, &gui_images_);
    frame.world_gui = &world_gui_;
    frame.gui_atlas = &gui_text_.atlas();
    frame.gui_images = &gui_images_;
    frame.gui_scale = view_scale_;
    if (root) {
        gui_ = gui::build_gui(*root, {float(view_width_) / view_scale_, float(view_height_) / view_scale_},
                              &gui_text_, &gui_images_);
        // Only while playing: in edit mode the writes would reach undo.
        if (playing()) gui::write_absolute(gui_);
        frame.gui = &gui_;
    }
    renderer_.render(cmd, view_width_, view_height_, frame);
}

}  // namespace goblocks::editor
