// PluginMouse: what plugin:GetMouse() returns. It tells a plugin where the
// pointer is in the 3D view and fires button, wheel, move and key events,
// but only while that plugin is the active one (plugin:Activate), as the
// Plugin reference page describes.
//
// The engine does no picking here. The editor's viewport works out the
// pointer position, the ray under it and what part that ray hits
// (honouring target_filter()), fills a MouseState, and hands it to
// PluginHost::mouse_event, which updates the active plugin's mouse and
// fires the matching event.
#pragma once

#include <memory>
#include <string>

#include "engine/core/instance.hpp"
#include "engine/core/signal.hpp"

namespace goblocks {

// Where the pointer is, as the viewport sees it. Field names follow the
// Mouse members they back.
struct MouseState {
    float x = 0, y = 0;                     // X, Y: pixels from the view's top left
    float view_size_x = 0, view_size_y = 0; // ViewSizeX, ViewSizeY
    Vector3 ray_origin;                     // UnitRay.Origin: the camera position
    Vector3 ray_direction{0, 0, -1};        // UnitRay.Direction, length 1
    CFrame origin;                          // Origin: at the camera, facing along the ray
    CFrame hit;                             // Hit: where the ray meets a part (or far away)
    std::weak_ptr<Instance> target;         // Target: the part hit, if any
    int32_t target_surface = 1;             // TargetSurface, an Enum.NormalId value (Top)
};

enum class MouseEvent {
    Move,
    Button1Down,
    Button1Up,
    Button2Down,
    Button2Up,
    WheelForward,
    WheelBackward,
    // Fired by the editor once a frame when the pointer did not move, as the
    // reference engine fires Idle every frame the mouse is still.
    Idle,
};

class PluginMouse {
public:
    const MouseState& state() const { return state_; }

    // TargetFilter: an instance (and everything under it) the viewport's
    // ray should pass through. Weak, so a filter never keeps a deleted
    // model alive.
    std::shared_ptr<Instance> target_filter() const { return target_filter_.lock(); }
    void set_target_filter(const std::shared_ptr<Instance>& filter) { target_filter_ = filter; }

    // Icon: the cursor image the plugin asks for, a Content string. Only
    // local files can resolve; the editor shows its normal cursor otherwise.
    const std::string& icon() const { return icon_; }
    void set_icon(std::string icon) { icon_ = std::move(icon); }

    // Stores the new state and fires the event's signal. Called by
    // PluginHost::mouse_event for the active plugin only.
    void deliver(MouseEvent event, const MouseState& state);
    // KeyDown / KeyUp (deprecated in the reference engine, still used by old
    // plugins): the key as a lower-case character or name.
    void deliver_key(bool down, const std::string& key);

    Signal<>& button1_down() { return button1_down_; }
    Signal<>& button1_up() { return button1_up_; }
    Signal<>& button2_down() { return button2_down_; }
    Signal<>& button2_up() { return button2_up_; }
    Signal<>& move() { return move_; }
    Signal<>& wheel_forward() { return wheel_forward_; }
    Signal<>& wheel_backward() { return wheel_backward_; }
    Signal<>& idle() { return idle_; }
    Signal<const std::string&>& key_down() { return key_down_; }
    Signal<const std::string&>& key_up() { return key_up_; }

private:
    MouseState state_;
    std::weak_ptr<Instance> target_filter_;
    std::string icon_;
    Signal<> button1_down_, button1_up_, button2_down_, button2_up_, move_, wheel_forward_, wheel_backward_, idle_;
    Signal<const std::string&> key_down_, key_up_;
};

}  // namespace goblocks
