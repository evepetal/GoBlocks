// Plugin tools in the viewport: the active plugin's mouse (plugin:GetMouse)
// and keys, and how plugins and the editor's own tools take turns.
//
// Each frame the viewport asks plugin_mouse_input() first. It works out
// where the pointer is and what part it is over (passing through the
// plugin's TargetFilter), fills a MouseState and hands the frame's events
// to the plugin host. When the plugin holds the mouse exclusively, the
// editor's handles and click-to-select sit the frame out; the camera still
// moves, as in Studio.
//
// At most one tool is in use: picking Select, Move and the rest deactivates
// the plugin (pick_tool), and a plugin activating drops the editor tool's
// handles (tool_on reports no editor tool while a plugin is active).
#include "editor.hpp"

#include <imgui.h>

#include <cmath>
#include <string>

#include "engine/render/render_math.hpp"
#include "engine/render/scene.hpp"

namespace goblocks::editor {

namespace {

// Far point for Hit when the ray meets nothing, as in the reference engine.
constexpr float kNoHitDistance = 1000;

// A rotation facing along `look`, with world up as close to up as it goes.
std::array<float, 9> facing(render::Vec3 look) {
    render::Vec3 right = render::cross(look, {0, 1, 0});
    if (render::length(right) < 1e-4f) right = {1, 0, 0};  // looking straight up or down
    right = render::normalize(right);
    const render::Vec3 up = render::cross(right, look);
    // Columns are the frame's right, up and back (-look) axes.
    return {right.x, up.x, -look.x, right.y, up.y, -look.y, right.z, up.z, -look.z};
}

// Which face of a part a surface facing along `normal` (world space) counts
// as, as an Enum.NormalId: the face of the part's box that points most the
// same way. A box's own faces map to themselves; a wedge's slope is Top when
// it is shallower than 45 degrees and Front when it is steeper.
int32_t surface_facing(const render::PartDraw& d, render::Vec3 normal) {
    // rotation maps local to world, so its transpose maps back.
    const float lx = d.rotation[0] * normal.x + d.rotation[3] * normal.y + d.rotation[6] * normal.z;
    const float ly = d.rotation[1] * normal.x + d.rotation[4] * normal.y + d.rotation[7] * normal.z;
    const float lz = d.rotation[2] * normal.x + d.rotation[5] * normal.y + d.rotation[8] * normal.z;
    const float ax = std::abs(lx), ay = std::abs(ly), az = std::abs(lz);
    if (ax >= ay && ax >= az) return lx >= 0 ? 0 : 3;  // Right : Left
    if (ay >= az) return ly >= 0 ? 1 : 4;              // Top : Bottom
    return lz >= 0 ? 2 : 5;                            // Back : Front
}

bool under(const Instance* inst, const Instance* ancestor) {
    for (const Instance* p = inst; p; p = p->parent())
        if (p == ancestor) return true;
    return false;
}

// The keys a plugin's KeyDown/KeyUp see: letters and digits, lower case.
struct KeyName {
    ImGuiKey key;
    char name;
};
constexpr KeyName kKeys[] = {
    {ImGuiKey_A, 'a'}, {ImGuiKey_B, 'b'}, {ImGuiKey_C, 'c'}, {ImGuiKey_D, 'd'}, {ImGuiKey_E, 'e'},
    {ImGuiKey_F, 'f'}, {ImGuiKey_G, 'g'}, {ImGuiKey_H, 'h'}, {ImGuiKey_I, 'i'}, {ImGuiKey_J, 'j'},
    {ImGuiKey_K, 'k'}, {ImGuiKey_L, 'l'}, {ImGuiKey_M, 'm'}, {ImGuiKey_N, 'n'}, {ImGuiKey_O, 'o'},
    {ImGuiKey_P, 'p'}, {ImGuiKey_Q, 'q'}, {ImGuiKey_R, 'r'}, {ImGuiKey_S, 's'}, {ImGuiKey_T, 't'},
    {ImGuiKey_U, 'u'}, {ImGuiKey_V, 'v'}, {ImGuiKey_W, 'w'}, {ImGuiKey_X, 'x'}, {ImGuiKey_Y, 'y'},
    {ImGuiKey_Z, 'z'}, {ImGuiKey_0, '0'}, {ImGuiKey_1, '1'}, {ImGuiKey_2, '2'}, {ImGuiKey_3, '3'},
    {ImGuiKey_4, '4'}, {ImGuiKey_5, '5'}, {ImGuiKey_6, '6'}, {ImGuiKey_7, '7'}, {ImGuiKey_8, '8'},
    {ImGuiKey_9, '9'},
};

}  // namespace

void Editor::pick_tool(Tool tool) {
    tool_ = tool;
    if (plugins_ && plugins_->active_plugin()) plugins_->deactivate_active();
}

bool Editor::tool_on(Tool tool) const {
    return tool_ == tool && !(plugins_ && plugins_->active_plugin());
}

bool Editor::plugin_mouse_input(float width, float height, float origin_x, float origin_y, bool hovered) {
    if (!plugins_) return false;
    Plugin* active = plugins_->active_plugin();
    const bool pending_up = mouse_down_plugin_[0] || mouse_down_plugin_[1];
    if (!active && !pending_up) return false;

    ImGuiIO& io = ImGui::GetIO();
    MouseState state;
    state.x = io.MousePos.x - origin_x;
    state.y = io.MousePos.y - origin_y;
    state.view_size_x = width;
    state.view_size_y = height;
    const render::Ray ray = camera_.ray(state.x / width * 2 - 1, 1 - state.y / height * 2,
                                        width / std::max(height, 1.0f));
    state.ray_origin = {ray.origin.x, ray.origin.y, ray.origin.z};
    state.ray_direction = {ray.direction.x, ray.direction.y, ray.direction.z};
    state.origin.pos = state.ray_origin;
    state.origin.rot = facing(ray.direction);

    // Pick, passing through the plugin's TargetFilter and everything in it.
    std::shared_ptr<Instance> filter;
    if (PluginMouse* m = plugins_->active_mouse()) filter = m->target_filter();
    const render::SceneParts& all = scene_.parts();
    const render::SceneParts* parts = &all;
    render::SceneParts kept;
    if (filter) {
        for (const auto& d : all.opaque)
            if (!under(d.source, filter.get())) kept.opaque.push_back(d);
        for (const auto& d : all.transparent)
            if (!under(d.source, filter.get())) kept.transparent.push_back(d);
        parts = &kept;
    }
    float distance = kNoHitDistance;
    // During Play the view shows the throwaway play copy, which plugins
    // must never hold (the Play rule in plugins.cpp): Target stays empty
    // and Hit is the far point, but events still arrive.
    render::Vec3 normal;
    const Instance* hit = playing() ? nullptr : render::pick_part(*parts, ray, &distance, &normal);
    const render::Vec3 at = ray.origin + ray.direction * distance;
    state.hit.pos = {at.x, at.y, at.z};
    state.hit.rot = state.origin.rot;
    if (hit) {
        state.target = const_cast<Instance*>(hit)->shared_from_this();
        for (const auto* list : {&parts->opaque, &parts->transparent})
            for (const auto& d : *list)
                if (d.source == hit) state.target_surface = surface_facing(d, normal);
    }

    bool exclusive = false;
    auto send = [&](MouseEvent event) { exclusive |= plugins_->mouse_event(event, state); };

    // Ups go to the plugin that got the Down, even if it is no longer the
    // active one, so a plugin tool is never stuck mid-drag.
    const ImGuiMouseButton buttons[2] = {ImGuiMouseButton_Left, ImGuiMouseButton_Right};
    const MouseEvent downs[2] = {MouseEvent::Button1Down, MouseEvent::Button2Down};
    const MouseEvent ups[2] = {MouseEvent::Button1Up, MouseEvent::Button2Up};
    for (int b = 0; b < 2; ++b) {
        if (!mouse_down_plugin_[b] || !ImGui::IsMouseReleased(buttons[b])) continue;
        Plugin* owner = mouse_down_plugin_[b];
        mouse_down_plugin_[b] = nullptr;
        bool still_loaded = false;
        for (const auto& e : plugins_->plugins()) still_loaded |= e->plugin.get() == owner;
        if (!still_loaded) continue;
        if (owner == active) send(ups[b]);
        else owner->mouse().deliver(ups[b], state);
    }
    if (!active) return false;

    if (hovered) {
        const bool moved = io.MousePos.x != last_mouse_x_ || io.MousePos.y != last_mouse_y_;
        send(moved ? MouseEvent::Move : MouseEvent::Idle);
        for (int b = 0; b < 2; ++b)
            if (ImGui::IsMouseClicked(buttons[b])) {
                send(downs[b]);
                mouse_down_plugin_[b] = active;
            }
        if (io.MouseWheel > 0) send(MouseEvent::WheelForward);
        if (io.MouseWheel < 0) send(MouseEvent::WheelBackward);
    }
    last_mouse_x_ = io.MousePos.x;
    last_mouse_y_ = io.MousePos.y;

    // Keys go to the plugin while the view has focus, but never while
    // typing or holding Ctrl (Ctrl+S and friends stay editor shortcuts).
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput && !io.KeyCtrl) {
        for (const KeyName& k : kKeys) {
            if (ImGui::IsKeyPressed(k.key, false)) plugins_->key_event(true, std::string(1, k.name));
            if (ImGui::IsKeyReleased(k.key)) plugins_->key_event(false, std::string(1, k.name));
        }
    }
    return exclusive || active->exclusive_mouse();
}

}  // namespace goblocks::editor
