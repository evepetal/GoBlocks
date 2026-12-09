// See tool_controller.hpp.
#include "tool_controller.hpp"

#include <algorithm>
#include <cmath>

namespace goblocks::tools {

namespace {

// How far the pointer must travel with the button held before a press on a
// part becomes a drag. Below this it stays a click, which the viewport
// handles as selection.
constexpr float kDragStartPx = 4;

constexpr uint32_t kSelectionColor = rgba(40, 160, 255);

// Past this many selected parts, only the first ones get an outline: a
// box per part for a huge model would cost more than it shows.
constexpr size_t kMaxOutlines = 256;

bool contains(const std::vector<Instance*>& v, const Instance* i) {
    return std::find(v.begin(), v.end(), i) != v.end();
}

}  // namespace

ToolController::~ToolController() { cancel(); }

void ToolController::start_recording(History* h, const char* name) {
    history_ = h;
    recording_.clear();
    if (!h) return;
    // "" is the editor's own owner id; plugins use theirs.
    if (auto id = h->try_begin_recording(name, name)) recording_ = *id;
}

void ToolController::finish(bool keep) {
    if (history_ && !recording_.empty()) {
        // Cancelling the recording also puts every part back.
        history_->finish_recording(recording_, keep ? FinishRecording::Commit : FinishRecording::Cancel);
    } else {
        // No recording (no history, or another editor recording was
        // already open): undo the drag by hand, or close it with a waypoint.
        if (!keep) drag_.restore();
        else if (history_) history_->set_waypoint(drag_.step_name());
    }
    history_ = nullptr;
    recording_.clear();
    drag_.end();
}

void ToolController::cancel() {
    pending_ = false;
    if (drag_.active()) finish(false);
}

ToolResult ToolController::frame(const ToolFrame& f) {
    ToolResult out;
    const PointerInput& in = f.input;
    static const std::vector<Instance*> kNone;
    const std::vector<Instance*>& selection = f.selection ? *f.selection : kNone;

    // ---- A drag in progress: follow the pointer until release or cancel.
    if (drag_.active()) {
        out.captured = true;
        if (in.cancel) {
            finish(false);
        } else {
            drag_.update(f.view.ray(in.pos), f.snap, in.mods);
            out.status = drag_.describe();
            if (in.released || !in.down) finish(drag_.changed());
        }
    }

    // ---- The box the handles sit around, from the current selection.
    const std::vector<Instance*> targets = collect_targets(selection);
    Instance* primary = primary_part(selection, targets);
    TransformBox box;
    std::vector<HandleShape> shapes;
    if (primary) {
        CFrame orientation;  // identity: world axes
        if (f.tool == HandleKind::Scale || f.space == Space::Local) orientation.rot = part_cframe(*primary).rot;
        box = fit_box(targets, orientation);
        shapes = layout_handles(f.tool, box, f.view);
    }

    if (f.draw_selection)
        for (size_t i = 0; i < targets.size() && i < kMaxOutlines; ++i) {
            Instance* p = targets[i];
            TransformBox pb{part_cframe(*p), part_size(*p)};
            draw_box(pb, f.view, kSelectionColor, 1.5f, out.overlay);
        }

    // ---- Not dragging: hover, and presses that may start a drag.
    if (!drag_.active() && !out.captured) {
        hovered_ = in.hovered ? hit_test(shapes, in.pos) : Handle{};

        if (in.pressed && in.hovered) {
            pending_ = false;
            if (hovered_.kind != HandleKind::None) {
                // Pressing a handle starts its drag at once.
                if (drag_.begin(hovered_, box, targets, primary, f.view.ray(in.pos)))
                    start_recording(f.history, drag_.step_name());
                out.captured = true;
            } else if (f.scene && f.click_target) {
                // Pressing on a part might be the start of dragging it.
                float dist = 0;
                const Ray ray = f.view.ray(in.pos);
                if (const Instance* hit = render::pick_part(*f.scene, ray, &dist))
                    if (Instance* t = f.click_target(hit)) {
                        pending_ = true;
                        press_pos_ = in.pos;
                        press_target_ = t->weak_from_this();
                        press_point_ = ray.origin + ray.direction * dist;
                    }
            }
        } else if (pending_ && (!in.down || in.cancel)) {
            pending_ = false;  // released without moving: an ordinary click
        } else if (pending_) {
            const float moved = std::hypot(in.pos.x - press_pos_.x, in.pos.y - press_pos_.y);
            auto target = press_target_.lock();
            if (!target) {
                pending_ = false;
            } else if (moved >= kDragStartPx) {
                pending_ = false;
                // Dragging a part that is not selected selects it, then
                // drags it alone; dragging a selected one drags them all.
                std::vector<Instance*> drag_targets = targets;
                if (!contains(selection, target.get()) && !contains(targets, target.get())) {
                    out.select = target.get();
                    drag_targets = collect_targets({target.get()});
                }
                if (drag_.begin_free(drag_targets, press_point_, f.view.ray(press_pos_), f.scene)) {
                    start_recording(f.history, drag_.step_name());
                    drag_.update(f.view.ray(in.pos), f.snap, in.mods);
                    out.status = drag_.describe();
                }
                out.captured = true;
            }
        }
        if (hovered_.kind != HandleKind::None) out.captured = true;
    }

    // Handles are drawn after any drag update, so they sit on the new box.
    if (drag_.active() && primary) {
        CFrame orientation;
        if (f.tool == HandleKind::Scale || f.space == Space::Local) orientation.rot = part_cframe(*primary).rot;
        box = fit_box(targets, orientation);
        shapes = layout_handles(f.tool, box, f.view);
    }
    draw_handles(shapes, drag_.active() ? drag_.handle() : hovered_, out.overlay);
    return out;
}

}  // namespace goblocks::tools
