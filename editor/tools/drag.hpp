// One drag of a handle (or of the parts themselves) from mouse press to
// release: remembers where every target part started, and each frame turns
// the pointer ray into new CFrames and Sizes.
//
// Every update recomputes from the starting values rather than adding to
// the previous frame's, so snapping is exact and rounding never builds up.
// The drag writes to the parts directly; undo is the caller's business
// (ToolController wraps a drag in a History recording).
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "engine/render/scene.hpp"
#include "handles.hpp"

namespace goblocks::tools {

struct SnapSettings {
    bool snap_move = true;
    float move_step = 1;       // studs, used by Move, Scale and free dragging
    bool snap_rotate = true;
    float rotate_step = 45;    // degrees
};

// Keys held during a drag. Scale only: Ctrl scales both sides about the
// centre, Shift scales all three axes together. These match Studio's
// modifiers as far as we know (see ARCHITECTURE.md).
struct DragModifiers {
    bool ctrl = false;
    bool shift = false;
};

class Drag {
public:
    // Starts dragging a handle laid out around `box`. `ray` is the pointer
    // ray at the press. Returns false (and stays inactive) if the pointer
    // is somewhere the handle cannot be dragged from, such as a move arrow
    // pointing straight at the camera.
    bool begin(Handle handle, const TransformBox& box, const std::vector<Instance*>& targets,
               const Instance* primary, const Ray& ray);

    // Starts dragging the parts themselves (Select tool, or pressing on a
    // selected part with any tool): they slide over the horizontal plane
    // through `grab`, the point that was clicked. With `scene`, they instead
    // follow the surface under the pointer (see update); the dragged parts
    // are left out of what the pointer can land on.
    bool begin_free(const std::vector<Instance*>& targets, Vec3 grab, const Ray& ray,
                    const render::SceneParts* scene = nullptr);

    // Moves the parts to follow the pointer. Returns true if any part was
    // written this frame.
    bool update(const Ray& ray, const SnapSettings& settings, DragModifiers mods);

    // Puts every part back where it started (Escape).
    void restore();

    void end() { active_ = false; parts_.clear(); }

    bool active() const { return active_; }
    // True once some update has left the parts somewhere other than where
    // they started.
    bool changed() const { return changed_; }
    HandleKind kind() const { return kind_; }
    Handle handle() const { return handle_; }
    // The undo step name: "Move", "Scale", "Rotate" or "Drag".
    const char* step_name() const;
    // What the drag has done so far, for the status bar, such as
    // "Move 3 studs" or "Rotate 45°".
    std::string describe() const;

private:
    struct Start {
        std::weak_ptr<Instance> part;  // the part may be deleted mid-drag by a script
        CFrame cframe;
        Vec3 size;
        int shape = 1;  // Enum.PartType: 0 Ball, 1 Block, 2 Cylinder, ...
    };
    void capture(const std::vector<Instance*>& targets);
    bool apply_move(Vec3 offset);
    bool apply_rotate(float angle);
    bool apply_scale(float delta, DragModifiers mods, float min_extent);

    bool active_ = false, changed_ = false, free_ = false;
    HandleKind kind_ = HandleKind::None;
    Handle handle_;
    TransformBox box_;
    std::vector<Start> parts_;
    bool primary_is_ball_ = false;

    Vec3 axis_{};         // world direction of the dragged axis (unsigned for Move/Rotate, outward for Scale)
    Vec3 line_origin_{};  // Move and Scale: point on the drag line
    float t0_ = 0;        // Move and Scale: pointer's position along the line at the press
    Vec3 grab_{};         // free drag: the clicked point
    Vec3 ring_start_{};   // Rotate: pointer direction in the ring plane at the press
    float angle_ = 0;     // Rotate: unwrapped angle so far, radians
    Vec3 ring_prev_{};    // Rotate: last pointer direction, to unwrap past 180°
    float last_amount_ = 0;  // studs or degrees applied, for describe()
    Vec3 last_offset_{};     // free drag
    // Surface following: the scene without the dragged parts, the group's
    // world box at the press, and the clicked point's offset from its centre.
    bool follow_ = false;
    render::SceneParts others_;
    TransformBox group_;
    Vec3 grab_from_centre_{};
};

}  // namespace goblocks::tools
