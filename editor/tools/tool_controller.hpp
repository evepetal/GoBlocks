// The transform tools' frame-by-frame logic: which handles to show, what
// the pointer is over, and starting, updating and finishing drags.
//
// It knows nothing about windows or Dear ImGui. The viewport fills a
// ToolFrame from its input each frame and gets back what to draw and
// whether the tool took the mouse; that keeps the whole tool testable with
// a scripted pointer (tests/test_tools.cpp).
//
// Undo: each drag is wrapped in a History recording. Releasing the mouse
// commits it as one undo step named after the tool ("Move", "Scale",
// "Rotate", or "Drag" for dragging parts with the Select tool); Escape, a
// right click, or a drag that ends where it started cancels it, which puts
// everything back and leaves no step. A recording (rather than waypoints)
// also keeps the editor's own end-of-frame checkpoint from cutting a drag
// into several steps.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "drag.hpp"
#include "engine/history/history.hpp"
#include "engine/render/scene.hpp"

namespace goblocks::tools {

// The pointer and keys this frame, as seen by the 3D view.
struct PointerInput {
    Vec2 pos;
    bool hovered = false;   // over the view, with nothing (a popup, a panel) in front
    bool pressed = false;   // left button went down this frame
    bool down = false;      // left button is held
    bool released = false;  // left button went up this frame
    bool cancel = false;    // Escape or a right click: abandon the drag
    DragModifiers mods;
};

struct ToolFrame {
    ViewInfo view;
    HandleKind tool = HandleKind::None;  // None is the Select tool
    Space space = Space::World;
    SnapSettings snap;
    PointerInput input;
    const std::vector<Instance*>* selection = nullptr;
    const render::SceneParts* scene = nullptr;  // for pressing on parts
    History* history = nullptr;                 // may be null (no undo)
    // Turns the part under the pointer into what a click there selects
    // (the viewport's rule: its Model unless Alt is held), or nullptr if
    // the part cannot be clicked (Locked).
    std::function<Instance*(const Instance* hit)> click_target;
    bool draw_selection = true;  // outline the selected parts
};

struct ToolResult {
    // The tool owns the mouse this frame: the viewport must not treat the
    // press or release as a click on the scene.
    bool captured = false;
    // Dragging a part that was not selected selects it first, as in Studio.
    // The viewport applies this as a plain (non-additive) selection.
    Instance* select = nullptr;
    Overlay overlay;
    std::string status;  // while dragging: what the drag has done so far
};

class ToolController {
public:
    ToolController() = default;
    ToolController(const ToolController&) = delete;
    ToolController& operator=(const ToolController&) = delete;
    ~ToolController();

    ToolResult frame(const ToolFrame& f);

    // Abandons any drag in progress (the place is closing, the tool
    // changed). Puts the parts back.
    void cancel();

    bool dragging() const { return drag_.active(); }
    Handle hovered() const { return hovered_; }

private:
    void start_recording(History* h, const char* name);
    void finish(bool keep);

    Drag drag_;
    Handle hovered_;
    History* history_ = nullptr;  // the history the open recording belongs to
    std::string recording_;       // its id, or "" when none is open

    // A press on a part that may become a drag once the pointer moves.
    bool pending_ = false;
    Vec2 press_pos_;
    std::weak_ptr<Instance> press_target_;
    Vec3 press_point_{};
};

}  // namespace goblocks::tools
