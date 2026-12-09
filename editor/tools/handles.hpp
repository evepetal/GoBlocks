// The 3D handles of the Move, Scale and Rotate tools: where they are, which
// one the pointer is over, and how they look.
//
// Handles are drawn as a flat overlay on top of the 3D view (lines,
// triangles and circles in screen pixels), not as meshes in the renderer.
// That keeps the tools independent of the GPU code, matches Studio's
// handles always showing through parts, and lets tests check hit testing
// with plain numbers. Their world size follows the camera distance so they
// keep the same size on screen while zooming.
//
//   Move    an arrow out of each of the box's six faces
//   Scale   a ball out of each of the six faces
//   Rotate  a ring around each of the three axes
//   Transform  both at once: the Move arrows and the Rotate rings. Only a
//              tool uses it; every handle on screen is a Move or Rotate one.
#pragma once

#include <cstdint>
#include <vector>

#include "targets.hpp"

namespace goblocks::tools {

struct Vec2 {
    float x = 0, y = 0;
};

// What the tools want drawn this frame, in screen pixels. The editor turns
// this into Dear ImGui draw calls (overlay_imgui.cpp); tests read it.
struct Overlay {
    struct Line { Vec2 a, b; uint32_t color; float thickness; };
    struct Triangle { Vec2 a, b, c; uint32_t color; };
    struct Circle { Vec2 centre; float radius; uint32_t color; bool filled; };
    std::vector<Line> lines;
    std::vector<Triangle> triangles;
    std::vector<Circle> circles;
};

// Colours as 0xAABBGGRR, Dear ImGui's packing.
constexpr uint32_t rgba(int r, int g, int b, int a = 255) {
    return uint32_t(r) | uint32_t(g) << 8 | uint32_t(b) << 16 | uint32_t(a) << 24;
}

// The 3D view the handles are drawn over: the camera and where the view
// sits on screen, in the same pixel units as the pointer position.
struct ViewInfo {
    const render::EditorCamera* camera = nullptr;
    float x = 0, y = 0, width = 1, height = 1;

    float aspect() const { return width / (height > 1 ? height : 1); }
    // World point to screen pixels. False when the point is behind the
    // camera (or too close to it to place sensibly).
    bool project(Vec3 world, Vec2* screen) const;
    // The ray from the camera through a screen pixel.
    Ray ray(Vec2 screen) const;
    // How many studs one pixel covers at the depth of `world`.
    float stud_per_pixel(Vec3 world) const;
};

enum class HandleKind { None, Move, Scale, Rotate, Transform };

struct Handle {
    HandleKind kind = HandleKind::None;
    int axis = 0;  // 0 = X, 1 = Y, 2 = Z of the box frame
    int sign = 1;  // +1 or -1: which face (Move and Scale)

    bool operator==(const Handle&) const = default;
};

// One handle as laid out for this frame.
struct HandleShape {
    Handle handle;
    Vec3 direction;               // world direction of the handle's axis (times sign)
    Vec3 base;                    // world point where the arrow or ball stem starts
    Vec3 tip;                     // world point of the arrow tip or ball centre
    std::vector<Vec2> screen;     // Move and Scale: {base, tip}; Rotate: the ring, closed
    bool visible = false;         // false when the handle is behind the camera
};

// Lays out the handles of `kind` around `box`. Returns nothing for None.
std::vector<HandleShape> layout_handles(HandleKind kind, const TransformBox& box, const ViewInfo& view);

// The handle under the pointer, or a Handle with kind None. Picks the
// closest one within a few pixels, so overlapping handles stay usable.
Handle hit_test(const std::vector<HandleShape>& shapes, Vec2 pointer);

// Adds the handles to the overlay. `hot` is drawn highlighted (hovered, or
// being dragged).
void draw_handles(const std::vector<HandleShape>& shapes, Handle hot, Overlay& out);

// Outlines a box's twelve edges: the selection box around selected parts.
void draw_box(const TransformBox& box, const ViewInfo& view, uint32_t color, float thickness, Overlay& out);

// Distance from a point to a segment, in the same units.
float distance_to_segment(Vec2 p, Vec2 a, Vec2 b);

}  // namespace goblocks::tools
