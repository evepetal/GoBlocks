// PluginMouse event delivery. See plugin_mouse.hpp.
#include "plugin_mouse.hpp"

namespace goblocks {

void PluginMouse::deliver(MouseEvent event, const MouseState& state) {
    // State first, so a handler reading mouse.Hit sees where this event
    // happened.
    state_ = state;
    switch (event) {
        case MouseEvent::Move: move_.fire(); break;
        case MouseEvent::Button1Down: button1_down_.fire(); break;
        case MouseEvent::Button1Up: button1_up_.fire(); break;
        case MouseEvent::Button2Down: button2_down_.fire(); break;
        case MouseEvent::Button2Up: button2_up_.fire(); break;
        case MouseEvent::WheelForward: wheel_forward_.fire(); break;
        case MouseEvent::WheelBackward: wheel_backward_.fire(); break;
        case MouseEvent::Idle: idle_.fire(); break;
    }
}

void PluginMouse::deliver_key(bool down, const std::string& key) {
    if (down) key_down_.fire(key);
    else key_up_.fire(key);
}

}  // namespace goblocks
