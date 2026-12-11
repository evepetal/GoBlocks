// Lays out a place's on-screen interface (ScreenGuis and the GuiObjects in
// them) and turns it into a flat list of rectangles to draw. Start here.
//
// Plain C++ on top of engine/core: it reads instances and writes nothing,
// so it runs without a GPU (tests) and the renderer only ever sees the
// GuiDrawList. Rules and reasons: docs/design/0025-gui-objects.md.
//
// While playing, write_absolute copies the results back into the
// read-only Absolute*, TextBounds and TextFits properties, and scroll_at
// moves a ScrollingFrame under the mouse wheel; those are the only writes.
//
// Units are GUI pixels, device-independent, with (0, 0) at the top left of
// the viewport and y growing downwards, as in Roblox.
#pragma once

#include <cstdint>
#include <vector>

#include "engine/core/value.hpp"

namespace goblocks {
class Instance;
}

namespace goblocks::gui {

// An axis-aligned rectangle: top-left corner and size.
struct Box {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
};

// The part of two rectangles they share; empty (w or h 0) when they do not
// overlap.
Box intersect(const Box& a, const Box& b);

// One rectangle to draw: filled; or (textured) a letter whose shape is the
// coverage in the glyph atlas (text.hpp) between u0,v0 and u1,v1; or
// (image not 0) that part of an image from the ImageCache (images.hpp),
// its colours multiplied by the quad's colour. Pixels
// outside `clip` are not drawn, which is how ClipsDescendants and
// ScrollingFrame windows cut their children.
struct GuiQuad {
    Box rect;
    float r = 1, g = 1, b = 1, a = 1;  // colour, 0..1 (sRGB, like Color3), a = opacity
    Box clip;
    bool textured = false;
    uint32_t image = 0;  // ImageCache id; 0 for fills and letters
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    // Fills and single images only: corners rounded to this radius
    // (UICorner), and when ring is above 0 only a band this wide inside the
    // edge is drawn (UIStroke).
    float radius = 0, ring = 0;
    // 1 + the index into GuiDrawList::gradients of the UIGradient that
    // tints this quad; 0 for none.
    uint32_t gradient = 0;
};

// A UIGradient as it applies to one object: its colour and transparency
// change across `box` (the object's, in the same pixels as the quads),
// along a line turned `rotation` degrees clockwise from left-to-right and
// moved by `offset` (a share of the box's size). Design note 0032.
struct GuiGradient {
    Box box;
    ColorSequence color;
    NumberSequence transparency;
    Vector2 offset;
    float rotation = 0;
};

// Where layout put one ScreenGui or GuiObject, for write_absolute and
// scroll_at.
struct GuiObjectLayout {
    Instance* object = nullptr;
    Box rect;                 // AbsolutePosition and AbsoluteSize
    Box clip;                 // the part of the screen its ancestors let it show in
    Vector2 canvas;           // ScrollingFrame: AbsoluteCanvasSize
    Vector2 window;           // ScrollingFrame: AbsoluteWindowSize (the box less its scroll bars)
    bool has_text = false;    // TextLabel, TextButton or TextBox
    Vector2 text_bounds;      // TextBounds
    bool text_fits = true;    // TextFits
};

// What one UIListLayout or UIGridLayout arranged, for write_absolute.
struct GuiLayoutResult {
    Instance* layout = nullptr;
    Vector2 content_size;  // AbsoluteContentSize
    Vector2 cell_size;     // UIGridLayout: AbsoluteCellSize
    Vector2 cell_count;    // UIGridLayout: AbsoluteCellCount (columns, rows)
};

// Everything to draw, back to front, and where each object went (in tree
// order, ScreenGuis by DisplayOrder).
struct GuiDrawList {
    std::vector<GuiQuad> quads;
    std::vector<GuiObjectLayout> objects;
    std::vector<GuiLayoutResult> layouts;
    std::vector<GuiGradient> gradients;
};

// Scale * parent + Offset on one axis.
float resolve(const UDim& u, float parent);

// Where a GuiObject goes inside a parent content box, from its Position,
// Size, AnchorPoint and SizeConstraint (an Enum.SizeConstraint value:
// 0 RelativeXY, 1 RelativeXX, 2 RelativeYY).
Box place(const UDim2& position, const UDim2& size, const Vector2& anchor, int32_t size_constraint,
          const Box& parent);

class TextEngine;  // text.hpp
class ImageCache;  // images.hpp

// Lays out every enabled ScreenGui directly under root (a StarterGui or a
// PlayerGui), lowest DisplayOrder first, over a screen of the given size,
// and returns what to draw. Anything else under root is ignored. Without a
// text engine, labels and buttons draw no text; without an image cache,
// image labels and buttons draw no image.
GuiDrawList build_gui(const Instance& root, Vector2 screen_size, TextEngine* text = nullptr,
                      ImageCache* images = nullptr);

// Lays out the children of one LayerCollector (a ScreenGui, BillboardGui or
// SurfaceGui) on a canvas of the given size, as build_gui does for a
// ScreenGui over the screen. The layer itself is entry 0 of `objects`.
GuiDrawList build_layer(Instance& layer, Vector2 canvas, TextEngine* text = nullptr, ImageCache* images = nullptr);

// What a billboard needs to know about the camera before it can be laid
// out: where the camera is, its axes, and how many GUI pixels one stud
// covers one stud in front of it (view height / (2 tan(fov / 2))).
struct WorldView {
    Vector3 eye;
    Vector3 right{1, 0, 0}, up{0, 1, 0}, back{0, 0, 1};
    float pixels_per_stud = 1;
};

// One BillboardGui or SurfaceGui, laid out on its own canvas, and where
// that canvas goes in the world. Design: docs/design/0032-world-gui.md.
struct WorldGui {
    GuiDrawList list;         // in canvas pixels
    Vector2 canvas;           // its size in canvas pixels
    bool billboard = false;
    // SurfaceGui: canvas pixel (x, y) is at origin + x * axis_x + y * axis_y.
    Vector3 origin, axis_x, axis_y;
    // BillboardGui: drawn flat on the screen, one canvas pixel per GUI
    // pixel, with canvas pixel `pivot` over the world point `anchor`.
    Vector3 anchor;
    Vector2 pivot;
    bool always_on_top = false;
    float distance = 0;       // from the camera, for drawing far ones first
};

// Every enabled BillboardGui and SurfaceGui under the given roots (the
// Workspace, and the StarterGui or PlayerGui shown) that has somewhere to
// sit: its Adornee, else its parent (a BasePart, an Attachment, or a Model
// with a PrimaryPart). Far ones come first, and AlwaysOnTop ones after the
// rest. Null roots are skipped.
std::vector<WorldGui> build_world_gui(const std::vector<const Instance*>& roots, const WorldView& view,
                                      TextEngine* text = nullptr, ImageCache* images = nullptr);

// Sets AbsolutePosition, AbsoluteSize, AbsoluteCanvasSize,
// AbsoluteWindowSize, TextBounds and TextFits, and the layouts'
// AbsoluteContentSize, AbsoluteCellSize and AbsoluteCellCount, each only
// when it changed, so their Changed events fire once per real change. Call
// only while playing: in edit mode these writes would reach undo and the
// Properties panel every frame.
void write_absolute(const GuiDrawList& list);

// The mouse wheel turned by `wheel` notches (up is positive) with the
// pointer at `at`, in GUI pixels. Scrolls the innermost ScrollingFrame
// under the pointer that can scroll, clamped to its canvas, and returns
// true; returns false when there is none, so the wheel can go to the
// camera.
bool scroll_at(const GuiDrawList& list, Vector2 at, float wheel);

}  // namespace goblocks::gui
