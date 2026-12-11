// Laying out ScreenGuis into rectangles. See gui_layout.hpp for the
// overview and docs/design/0025-gui-objects.md for the rules.
#include "gui_layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <string>
#include <variant>

#include "engine/core/instance.hpp"
#include "images.hpp"
#include "text.hpp"

namespace goblocks::gui {

namespace {

// Enum values from api/enums.gbapi.
constexpr int32_t kSizeConstraintXX = 1, kSizeConstraintYY = 2;
constexpr int32_t kBorderOutline = 0, kBorderMiddle = 1;
constexpr int32_t kZIndexGlobal = 0;
constexpr int32_t kScrollX = 1, kScrollY = 2, kScrollXY = 4;
constexpr int32_t kScaleSlice = 1, kScaleTile = 2, kScaleFit = 3, kScaleCrop = 4;
constexpr int kMaxTiles = 4096;  // a tiny TileSize must not flood the draw list
constexpr int32_t kStrokeBorder = 1;
constexpr int32_t kJoinRound = 0;
constexpr int32_t kFillHorizontal = 0, kFillVertical = 1;
constexpr int32_t kSortName = 0, kSortLayoutOrder = 2;
constexpr int32_t kAlignStart = 1;  // HorizontalAlignment Left, VerticalAlignment Top
constexpr int32_t kAspectScaleWithParent = 1;
constexpr int32_t kDominantHeight = 1;
constexpr int32_t kAutoX = 1, kAutoY = 2;  // Enum.AutomaticSize bits: X 1, Y 2, XY 3
// GUI pixels one wheel notch scrolls. A guess: the reference docs give no
// number.
constexpr float kWheelStep = 40;

template <typename T>
T get_or(const Instance& inst, const char* prop, T fallback) {
    try {
        Value v = inst.get(prop, Access::Engine);
        if (auto* p = std::get_if<T>(&v)) return *p;
    } catch (const PropertyError&) {
        // Not a property of this class: keep the fallback.
    }
    return fallback;
}

float number(const Instance& inst, const char* prop, float fallback) {
    try {
        Value v = inst.get(prop, Access::Engine);
        if (auto* d = std::get_if<double>(&v)) return float(*d);
        if (auto* i = std::get_if<int64_t>(&v)) return float(*i);
    } catch (const PropertyError&) {
    }
    return fallback;
}

int32_t enum_value(const Instance& inst, const char* prop, int32_t fallback) {
    return get_or<EnumValue>(inst, prop, EnumValue{nullptr, fallback}).value;
}

bool empty(const Box& b) { return b.w <= 0 || b.h <= 0; }

Box grow(const Box& b, float by) { return {b.x - by, b.y - by, b.w + 2 * by, b.h + 2 * by}; }

// The first child of the given class, or nullptr.
const Instance* child_of_class(const Instance& parent, const char* class_name) {
    for (const auto& c : parent.children())
        if (c->is_a(class_name)) return c.get();
    return nullptr;
}

// The box children are laid out in: the object's own box, made smaller by
// a UIPadding child if it has one.
Box content_box(const Instance& object, const Box& own) {
    const Instance* pad = child_of_class(object, "UIPadding");
    if (!pad) return own;
    const float left = resolve(get_or<UDim>(*pad, "PaddingLeft", {}), own.w);
    const float right = resolve(get_or<UDim>(*pad, "PaddingRight", {}), own.w);
    const float top = resolve(get_or<UDim>(*pad, "PaddingTop", {}), own.h);
    const float bottom = resolve(get_or<UDim>(*pad, "PaddingBottom", {}), own.h);
    return {own.x + left, own.y + top, std::max(0.0f, own.w - left - right), std::max(0.0f, own.h - top - bottom)};
}

// The UIScale of an object: how many screen pixels one of its own (and
// its descendants') pixels takes. 1 without one.
float ui_scale(const Instance& o) {
    const Instance* s = child_of_class(o, "UIScale");
    return s ? std::clamp(number(*s, "Scale", 1), 1e-7f, 1000.0f) : 1.0f;
}

// content_box for a box drawn `scale` times its own size: the padding's
// offsets grow with it.
Box scaled_content_box(const Instance& object, const Box& rect, float scale) {
    const Box in = content_box(object, {0, 0, rect.w / scale, rect.h / scale});
    return {rect.x + in.x * scale, rect.y + in.y * scale, in.w * scale, in.h * scale};
}

// The canvas of a ScrollingFrame whose window is `rect`, and which scroll
// bars show: one along each axis it can scroll when the canvas is bigger
// than the window.
struct Scroll {
    Vector2 canvas;
    bool bar_x = false, bar_y = false;
    float thickness = 0;
};

Scroll scroll_of(const Instance& o, const Box& rect, Vector2 canvas, float scale) {
    Scroll s;
    s.canvas = canvas;
    if (!get_or<bool>(o, "ScrollingEnabled", true)) return s;
    s.thickness = std::max(0.0f, number(o, "ScrollBarThickness", 12)) * scale;
    const int32_t dir = enum_value(o, "ScrollingDirection", kScrollXY);
    s.bar_y = (dir == kScrollY || dir == kScrollXY) && s.canvas.y > rect.h;
    s.bar_x = (dir == kScrollX || dir == kScrollXY) && s.canvas.x > rect.w;
    return s;
}

// UICorner's radius for a box, or 0 without one. Scale is a share of the
// shorter side, so 0.5 makes a pill or a circle; the offset grows with
// UIScale (`scale`).
float corner_radius(const Instance& o, const Box& box, float scale) {
    const Instance* corner = child_of_class(o, "UICorner");
    if (!corner) return 0;
    const UDim u = get_or<UDim>(*corner, "CornerRadius", UDim{0, 8});
    const float r = u.scale * std::min(box.w, box.h) + float(u.offset) * scale;
    return std::clamp(r, 0.0f, std::min(box.w, box.h) / 2);
}

// The object's enabled UIStroke, or nullptr.
const Instance* stroke_of(const Instance& o) {
    const Instance* s = child_of_class(o, "UIStroke");
    return s && get_or<bool>(*s, "Enabled", true) ? s : nullptr;
}

bool is_text_object(const Instance& o) { return o.is_a("TextLabel") || o.is_a("TextButton") || o.is_a("TextBox"); }

// Sizes the visible GuiObject children of `parent` inside `content` and
// lets its UIListLayout or UIGridLayout (if any) arrange them. Returns the
// layout's result, with layout null when there is none.
GuiLayoutResult size_children(const Instance& parent, const Box& content, TextEngine* text,
                              std::vector<Instance*>& kids, std::vector<Box>& rects);

// How far the children reach from the top left of `inner`, the box they
// were laid out in.
Vector2 reach(const std::vector<Box>& rects, const Box& inner) {
    Vector2 r{0, 0};
    for (const Box& b : rects) {
        r.x = std::max(r.x, b.right() - inner.x);
        r.y = std::max(r.y, b.bottom() - inner.y);
    }
    return r;
}

// The room an AutomaticSize object needs inside its padding: its children
// (laid out in `inner`, the content box its Size gives) and its text.
// Text wraps at the box width when it may only grow down.
Vector2 auto_content(const Instance& c, const Box& inner, int32_t automatic, TextEngine* text) {
    std::vector<Instance*> kids;
    std::vector<Box> rects;
    size_children(c, inner, text, kids, rects);
    Vector2 need = reach(rects, inner);
    if (text && is_text_object(c) && !get_or<bool>(c, "TextScaled", false)) {
        std::string str = get_or<std::string>(c, "Text", "");
        if (str.empty() && c.is_a("TextBox")) str = get_or<std::string>(c, "PlaceholderText", "");
        const bool wrap = get_or<bool>(c, "TextWrapped", false) && !(automatic & kAutoX);
        const Vector2 t = text->measure(str, number(c, "TextSize", 14), number(c, "LineHeight", 1), wrap ? inner.w : 0);
        need = {std::max(need.x, t.x), std::max(need.y, t.y)};
    }
    return need;
}

// Where a child goes inside `content`: place() from its own properties;
// AutomaticSize grows it to fit its children and text (its Size is the
// least it can be); then its UISizeConstraint and UIAspectRatioConstraint
// change the size. The AnchorPoint stays where Position put it.
Box sized(const Instance& c, const Box& content, TextEngine* text) {
    const Vector2 anchor = get_or<Vector2>(c, "AnchorPoint", {});
    Box b = place(get_or<UDim2>(c, "Position", {}), get_or<UDim2>(c, "Size", {}), anchor,
                  enum_value(c, "SizeConstraint", 0), content);
    float w = b.w, h = b.h;
    if (const int32_t automatic = enum_value(c, "AutomaticSize", 0); automatic != 0) {
        const Box inner = content_box(c, b);
        const Vector2 need = auto_content(c, inner, automatic, text);
        if (automatic & kAutoX) w = std::max(w, need.x + (b.w - inner.w));
        if (automatic & kAutoY) h = std::max(h, need.y + (b.h - inner.h));
    }
    if (const Instance* sc = child_of_class(c, "UISizeConstraint")) {
        const Vector2 lo = get_or<Vector2>(*sc, "MinSize", {});
        const Vector2 hi = get_or<Vector2>(*sc, "MaxSize", {INFINITY, INFINITY});
        // MinSize wins when the two cross (guess: the docs do not say).
        w = std::max(std::min(w, hi.x), lo.x);
        h = std::max(std::min(h, hi.y), lo.y);
    }
    if (const Instance* ar = child_of_class(c, "UIAspectRatioConstraint")) {
        const float ratio = number(*ar, "AspectRatio", 1);  // width / height
        if (ratio > 0) {
            if (enum_value(*ar, "AspectType", 0) == kAspectScaleWithParent) {
                // The DominantAxis side keeps its size and the other follows
                // (guess: the docs only say it scales with the parent).
                if (enum_value(*ar, "DominantAxis", 0) == kDominantHeight)
                    w = h * ratio;
                else
                    h = w / ratio;
            } else if (h > 0 && w / h > ratio) {  // FitWithinMaxSize: shrink one side to fit
                w = h * ratio;
            } else {
                h = w / ratio;
            }
        }
    }
    // A UIScale in the object scales it too, around its AnchorPoint. All
    // the above is in its own pixels, so it is applied last.
    const float k = ui_scale(c);
    w *= k;
    h *= k;
    b.x += anchor.x * (b.w - w);
    b.y += anchor.y * (b.h - h);
    b.w = w;
    b.h = h;
    return b;
}

// The parent's first UIListLayout or UIGridLayout, or nullptr.
Instance* layout_of(const Instance& parent) {
    for (const auto& c : parent.children())
        if (c->is_a("UIListLayout") || c->is_a("UIGridLayout")) return c.get();
    return nullptr;
}

// Where something `free` pixels smaller than its room starts, for a
// HorizontalAlignment or VerticalAlignment value (both are 0 Center,
// 1 Left/Top, 2 Right/Bottom).
float aligned(int32_t alignment, float free) {
    return alignment == 0 ? free / 2 : alignment == kAlignStart ? 0 : free;
}

// The order a layout puts children in, by its SortOrder: Name or
// LayoutOrder, ties in tree order (a guess); Custom is tree order.
std::vector<size_t> layout_order(const Instance& layout, const std::vector<Instance*>& kids) {
    std::vector<size_t> order(kids.size());
    std::iota(order.begin(), order.end(), size_t(0));
    const int32_t sort = enum_value(layout, "SortOrder", kSortName);
    if (sort == kSortName) {
        std::vector<std::string> names;
        for (Instance* k : kids) names.push_back(get_or<std::string>(*k, "Name", ""));
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return names[a] < names[b]; });
    } else if (sort == kSortLayoutOrder) {
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return number(*kids[a], "LayoutOrder", 0) < number(*kids[b], "LayoutOrder", 0);
        });
    }
    return order;
}

// UIListLayout: children one after another along FillDirection, Padding
// apart. The run is aligned as a whole along the fill axis and each child
// on its own across it. Sizes are kept; Position and AnchorPoint ignored.
GuiLayoutResult arrange_list(const Instance& layout, const Box& content, const std::vector<Instance*>& kids,
                             std::vector<Box>& rects) {
    const bool vertical = enum_value(layout, "FillDirection", kFillVertical) == kFillVertical;
    const int32_t h_align = enum_value(layout, "HorizontalAlignment", kAlignStart);
    const int32_t v_align = enum_value(layout, "VerticalAlignment", kAlignStart);
    const float pad = resolve(get_or<UDim>(layout, "Padding", {}), vertical ? content.h : content.w);
    float total = 0, across = 0;
    for (const Box& r : rects) {
        total += vertical ? r.h : r.w;
        across = std::max(across, vertical ? r.w : r.h);
    }
    if (!rects.empty()) total += pad * float(rects.size() - 1);
    float at = aligned(vertical ? v_align : h_align, (vertical ? content.h : content.w) - total);
    for (size_t i : layout_order(layout, kids)) {
        Box& r = rects[i];
        if (vertical) {
            r.x = content.x + aligned(h_align, content.w - r.w);
            r.y = content.y + at;
            at += r.h + pad;
        } else {
            r.x = content.x + at;
            r.y = content.y + aligned(v_align, content.h - r.h);
            at += r.w + pad;
        }
    }
    GuiLayoutResult res;
    res.content_size = vertical ? Vector2{across, total} : Vector2{total, across};
    return res;
}

// UIGridLayout: every child gets CellSize. Cells fill along FillDirection
// as many as fit (at most FillDirectionMaxCells when above 0), then start
// a new line. The block of cells is aligned in the content box and
// StartCorner mirrors it.
GuiLayoutResult arrange_grid(const Instance& layout, const Box& content, const std::vector<Instance*>& kids,
                             std::vector<Box>& rects) {
    const bool rows = enum_value(layout, "FillDirection", kFillHorizontal) == kFillHorizontal;
    const UDim2 cell_u = get_or<UDim2>(layout, "CellSize", UDim2{{0, 100}, {0, 100}});
    const UDim2 pad_u = get_or<UDim2>(layout, "CellPadding", UDim2{{0, 5}, {0, 5}});
    const Vector2 cell{resolve(cell_u.x, content.w), resolve(cell_u.y, content.h)};
    const Vector2 pad{resolve(pad_u.x, content.w), resolve(pad_u.y, content.h)};
    const size_t n = kids.size();
    const float step = rows ? cell.x + pad.x : cell.y + pad.y;
    const float room = (rows ? content.w : content.h) + (rows ? pad.x : pad.y);
    // How many cells one line holds; the small extra keeps a line that fits
    // exactly from losing a cell to rounding.
    size_t per_line = step > 0 ? std::max<size_t>(1, size_t(std::max(0.0f, room / step + 1e-4f)))
                               : std::max<size_t>(1, n);
    const int64_t max_cells = int64_t(number(layout, "FillDirectionMaxCells", 0));
    if (max_cells > 0) per_line = std::min(per_line, size_t(max_cells));
    const size_t lines = (n + per_line - 1) / per_line;
    const size_t along = std::min(n, per_line);
    const size_t cols = rows ? along : lines, row_count = rows ? lines : along;
    const Vector2 block{float(cols) * cell.x + float(cols > 0 ? cols - 1 : 0) * pad.x,
                        float(row_count) * cell.y + float(row_count > 0 ? row_count - 1 : 0) * pad.y};
    const float ox = content.x + aligned(enum_value(layout, "HorizontalAlignment", kAlignStart), content.w - block.x);
    const float oy = content.y + aligned(enum_value(layout, "VerticalAlignment", kAlignStart), content.h - block.y);
    const int32_t corner = enum_value(layout, "StartCorner", 0);  // TopLeft, TopRight, BottomLeft, BottomRight
    const bool flip_x = corner == 1 || corner == 3, flip_y = corner >= 2;
    size_t k = 0;
    for (size_t i : layout_order(layout, kids)) {
        const size_t a = k % per_line, b = k / per_line;
        ++k;
        size_t col = rows ? a : b, row = rows ? b : a;
        if (flip_x) col = cols - 1 - col;
        if (flip_y) row = row_count - 1 - row;
        rects[i] = {ox + float(col) * (cell.x + pad.x), oy + float(row) * (cell.y + pad.y), cell.x, cell.y};
    }
    GuiLayoutResult res;
    res.content_size = block;
    res.cell_size = cell;
    res.cell_count = {float(cols), float(row_count)};
    return res;
}

GuiLayoutResult size_children(const Instance& parent, const Box& content, TextEngine* text,
                              std::vector<Instance*>& kids, std::vector<Box>& rects) {
    for (const auto& child : parent.children()) {
        if (!child->is_a("GuiObject") || !get_or<bool>(*child, "Visible", true)) continue;
        kids.push_back(child.get());
        rects.push_back(sized(*child, content, text));
    }
    GuiLayoutResult res;
    if (Instance* layout = layout_of(parent)) {
        res = layout->is_a("UIGridLayout") ? arrange_grid(*layout, content, kids, rects)
                                           : arrange_list(*layout, content, kids, rects);
        res.layout = layout;
    }
    return res;
}

// A ScrollingFrame's canvas size: CanvasSize, grown on the
// AutomaticCanvasSize axes to fit its children (CanvasSize is the least it
// can be, a guess).
Vector2 canvas_of(const Instance& o, const Box& rect, TextEngine* text) {
    const UDim2 size = get_or<UDim2>(o, "CanvasSize", {});
    Vector2 canvas{resolve(size.x, rect.w), resolve(size.y, rect.h)};
    if (const int32_t automatic = enum_value(o, "AutomaticCanvasSize", 0); automatic != 0) {
        const Box box{0, 0, canvas.x, canvas.y};
        const Box inner = content_box(o, box);
        std::vector<Instance*> kids;
        std::vector<Box> rects;
        size_children(o, inner, text, kids, rects);
        const Vector2 need = reach(rects, inner);
        if (automatic & kAutoX) canvas.x = std::max(canvas.x, need.x + (box.w - inner.w));
        if (automatic & kAutoY) canvas.y = std::max(canvas.y, need.y + (box.h - inner.h));
    }
    return canvas;
}

// One laid-out GuiObject: where it is, what clips it, and the order keys.
struct Placed {
    const Instance* object = nullptr;
    size_t layout = 0;  // its entry in GuiDrawList::objects
    Box rect;
    Box clip;
    int32_t z = 1;
    float scale = 1;  // screen pixels per pixel of its own (UIScale above and in it)
    std::vector<size_t> children;  // indices of its laid-out children, in tree order
};

class Builder {
public:
    Builder(GuiDrawList& out, TextEngine* text, ImageCache* images) : out_(out), text_(text), images_(images) {}

    void screen_gui(Instance& sg, Vector2 screen) {
        placed_.clear();
        top_.clear();
        const Box screen_box{0, 0, screen.x, screen.y};
        GuiObjectLayout l;
        l.object = &sg;
        l.rect = l.clip = screen_box;
        out_.objects.push_back(l);
        const float scale = ui_scale(sg);
        place_children(sg, scaled_content_box(sg, screen_box, scale), screen_box, SIZE_MAX, scale);
        if (enum_value(sg, "ZIndexBehavior", 1) == kZIndexGlobal)
            draw_global();
        else
            draw_sibling(top_);
    }

private:
    // Lays out the GuiObject children of `parent` inside `content` (screen
    // pixels), clipped by `clip`, and recurses into each. `scale` is the
    // parent's screen pixels per pixel of its own (UIScale): children are
    // sized and arranged in the parent's own pixels (size_children), then
    // mapped to the screen.
    void place_children(const Instance& parent, const Box& content, const Box& clip, size_t parent_index,
                        float scale) {
        std::vector<Instance*> kids;
        std::vector<Box> rects;
        GuiLayoutResult res = size_children(parent, {0, 0, content.w / scale, content.h / scale}, text_, kids, rects);
        if (res.layout) {
            // Read-only sizes are in screen pixels.
            res.content_size = {res.content_size.x * scale, res.content_size.y * scale};
            res.cell_size = {res.cell_size.x * scale, res.cell_size.y * scale};
            out_.layouts.push_back(res);
        }
        for (size_t k = 0; k < kids.size(); ++k) {
            Instance& c = *kids[k];
            const Box& r = rects[k];
            Placed p;
            p.object = &c;
            p.rect = {content.x + r.x * scale, content.y + r.y * scale, r.w * scale, r.h * scale};
            p.scale = scale * ui_scale(c);
            p.clip = clip;
            p.z = int32_t(number(c, "ZIndex", 1));
            p.layout = out_.objects.size();
            GuiObjectLayout l;
            l.object = &c;
            l.rect = p.rect;
            l.clip = clip;
            l.has_text = is_text_object(c);
            if (c.is_a("ScrollingFrame")) {
                const Vector2 own_canvas = canvas_of(c, {0, 0, p.rect.w / p.scale, p.rect.h / p.scale}, text_);
                const Scroll s = scroll_of(c, p.rect, {own_canvas.x * p.scale, own_canvas.y * p.scale}, p.scale);
                l.canvas = s.canvas;
                l.window = {p.rect.w - (s.bar_y ? s.thickness : 0), p.rect.h - (s.bar_x ? s.thickness : 0)};
            }
            out_.objects.push_back(l);
            const size_t index = placed_.size();
            placed_.push_back(p);
            (parent_index == SIZE_MAX ? top_ : placed_[parent_index].children).push_back(index);

            Box inner = scaled_content_box(c, p.rect, p.scale);
            Box inner_clip = clip;
            if (c.is_a("ScrollingFrame")) {
                // Children live on the canvas, which scrolls under the
                // frame's window; the window always clips.
                const Vector2 canvas = out_.objects[p.layout].canvas;
                const Vector2 at = get_or<Vector2>(c, "CanvasPosition", {});
                const Box canvas_box{p.rect.x - at.x, p.rect.y - at.y, canvas.x, canvas.y};
                inner = scaled_content_box(c, canvas_box, p.scale);
                inner_clip = intersect(clip, p.rect);
            } else if (get_or<bool>(c, "ClipsDescendants", false)) {
                inner_clip = intersect(clip, p.rect);
            }
            place_children(c, inner, inner_clip, index, p.scale);
        }
    }

    // In Sibling mode an object is drawn, then its children by ZIndex (ties
    // in tree order), each with its whole subtree, then its scroll bars on
    // top of its children.
    void draw_sibling(std::vector<size_t> kids) {
        std::stable_sort(kids.begin(), kids.end(), [&](size_t a, size_t b) { return placed_[a].z < placed_[b].z; });
        for (size_t i : kids) {
            draw_one(placed_[i]);
            draw_sibling(placed_[i].children);
            draw_scroll_bars(placed_[i]);
        }
    }

    // In Global mode every object of the ScreenGui is ordered by ZIndex
    // alone, ties in tree order (so a parent still comes before its
    // children at the same ZIndex). Scroll bars go on top of everything.
    void draw_global() {
        std::vector<size_t> order(placed_.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(),
                         [&](size_t a, size_t b) { return placed_[a].z < placed_[b].z; });
        for (size_t i : order) draw_one(placed_[i]);
        for (size_t i : order) draw_scroll_bars(placed_[i]);
    }

    // An object's own drawing, without its children: background and
    // border, image, text, stroke on top.
    // A UIGradient under the object tints its background, image and text;
    // one under its UIStroke tints the stroke.
    void draw_one(const Placed& p) {
        const uint32_t g = gradient_of(*p.object, p.rect);
        draw_object(p, g);
        const size_t image_from = out_.quads.size();
        draw_image(p);
        tint(image_from, g);
        draw_text(p, g);
        draw_border_stroke(p);
    }

    // Records the holder's enabled UIGradient child as applying over box,
    // and returns the number quads carry for it (0 when there is none).
    uint32_t gradient_of(const Instance& holder, const Box& box) {
        const Instance* u = child_of_class(holder, "UIGradient");
        if (!u || !get_or<bool>(*u, "Enabled", true)) return 0;
        GuiGradient g;
        g.box = box;
        g.color = get_or<ColorSequence>(*u, "Color", ColorSequence{});
        g.transparency = get_or<NumberSequence>(*u, "Transparency", NumberSequence{});
        g.offset = get_or<Vector2>(*u, "Offset", {});
        g.rotation = number(*u, "Rotation", 0);
        out_.gradients.push_back(std::move(g));
        return uint32_t(out_.gradients.size());
    }

    // Marks the quads added since `from` with gradient g.
    void tint(size_t from, uint32_t g) {
        for (size_t i = from; g && i < out_.quads.size(); ++i) out_.quads[i].gradient = g;
    }

    // Adds a filled quad and returns it, or nullptr when nothing of it shows.
    GuiQuad* add(const Box& rect, Color3 color, float opacity, const Box& clip) {
        if (empty(rect) || opacity <= 0) return nullptr;
        const Box visible = intersect(rect, clip);
        if (empty(visible)) return nullptr;
        out_.quads.push_back({rect, color.r, color.g, color.b, opacity, clip});
        return &out_.quads.back();
    }

    // A rounded fill (radius) or, when ring is above 0, only its outer band
    // that wide.
    GuiQuad* add_round(const Box& rect, Color3 color, float opacity, const Box& clip, float radius, float ring) {
        GuiQuad* q = add(rect, color, opacity, clip);
        if (q) {
            q->radius = radius;
            q->ring = ring;
        }
        return q;
    }

    // The background, then the border over it. The border fades with the
    // background (BackgroundTransparency applies to both). A UICorner
    // rounds the background and hides the border (flagged: from memory of
    // how Studio shows it, the docs do not say). Gradient g tints the
    // background only (a guess: the border keeps its plain colour).
    void draw_object(const Placed& p, uint32_t g) {
        const Instance& o = *p.object;
        const float opacity = 1 - std::clamp(number(o, "BackgroundTransparency", 0), 0.0f, 1.0f);
        const float radius = corner_radius(o, p.rect, p.scale);
        if (GuiQuad* q = add_round(p.rect, get_or<Color3>(o, "BackgroundColor3", Color3{0.64f, 0.64f, 0.65f}),
                                   opacity, p.clip, radius, 0))
            q->gradient = g;
        const float size = number(o, "BorderSizePixel", 1) * p.scale;
        if (size <= 0 || child_of_class(o, "UICorner")) return;
        const int32_t mode = enum_value(o, "BorderMode", kBorderOutline);
        const Box outer = mode == kBorderOutline ? grow(p.rect, size)
                          : mode == kBorderMiddle ? grow(p.rect, size / 2)
                                                  : p.rect;
        const Color3 c = get_or<Color3>(o, "BorderColor3", Color3{0.11f, 0.16f, 0.21f});
        // Four strips round the edge: top and bottom full width, the sides
        // between them, so corners are drawn once.
        const float s = std::min({size, outer.w / 2, outer.h / 2});
        add({outer.x, outer.y, outer.w, s}, c, opacity, p.clip);
        add({outer.x, outer.bottom() - s, outer.w, s}, c, opacity, p.clip);
        add({outer.x, outer.y + s, s, outer.h - 2 * s}, c, opacity, p.clip);
        add({outer.right() - s, outer.y + s, s, outer.h - 2 * s}, c, opacity, p.clip);
    }

    // A UIStroke in Border mode (or Contextual on anything but text) is a
    // band Thickness wide just outside the box, following its UICorner.
    // Round joins round the outer corners even without one.
    void draw_border_stroke(const Placed& p) {
        const Instance& o = *p.object;
        const Instance* s = stroke_of(o);
        if (!s || (is_text_object(o) && enum_value(*s, "ApplyStrokeMode", 0) != kStrokeBorder)) return;
        const float t = number(*s, "Thickness", 1) * p.scale;
        if (t <= 0) return;
        const float r = corner_radius(o, p.rect, p.scale);
        const float outer_r = r > 0 || enum_value(*s, "LineJoinMode", kJoinRound) == kJoinRound ? r + t : 0;
        const float opacity = 1 - std::clamp(number(*s, "Transparency", 0), 0.0f, 1.0f);
        const Box band = grow(p.rect, t);
        const uint32_t g = gradient_of(*s, band);
        if (GuiQuad* q = add_round(band, get_or<Color3>(*s, "Color", Color3{0, 0, 0}), opacity, p.clip, outer_r, t))
            q->gradient = g;
    }

    // One quad showing the image between u0,v0 and u1,v1 (0..1 of the
    // whole image), clipped by clip. Returns it, or nullptr when nothing of
    // it shows.
    GuiQuad* add_image(uint32_t id, const Box& rect, float u0, float v0, float u1, float v1, Color3 c, float opacity,
                       const Box& clip) {
        if (empty(rect) || opacity <= 0 || empty(intersect(rect, clip))) return nullptr;
        GuiQuad q;
        q.rect = rect;
        q.r = c.r, q.g = c.g, q.b = c.b, q.a = opacity;
        q.clip = clip;
        q.image = id;
        q.u0 = u0, q.v0 = v0, q.u1 = u1, q.v1 = v1;
        out_.quads.push_back(q);
        return &out_.quads.back();
    }

    // ImageLabels and ImageButtons draw their Image over their background,
    // filling the object's box as ScaleType says. ImageRectOffset and
    // ImageRectSize pick a part of the file (all of it when the size is 0).
    void draw_image(const Placed& p) {
        const Instance& o = *p.object;
        if (!images_ || !(o.is_a("ImageLabel") || o.is_a("ImageButton"))) return;
        const uint32_t id = images_->find(get_or<std::string>(o, "Image", ""));
        const Image* img = images_->get(id);
        if (!img) return;
        const float iw = float(img->width), ih = float(img->height);
        const Vector2 off = get_or<Vector2>(o, "ImageRectOffset", {});
        Vector2 sub = get_or<Vector2>(o, "ImageRectSize", {});
        if (sub.x <= 0 || sub.y <= 0) sub = {iw, ih};
        const Color3 c = get_or<Color3>(o, "ImageColor3", Color3{1, 1, 1});
        const float opacity = 1 - std::clamp(number(o, "ImageTransparency", 0), 0.0f, 1.0f);
        const Box box = p.rect;
        // Source pixels (sx..sx+sw, sy..sy+sh) to uv.
        auto quad = [&](const Box& dst, float sx, float sy, float sw, float sh, const Box& clip) {
            return add_image(id, dst, sx / iw, sy / ih, (sx + sw) / iw, (sy + sh) / ih, c, opacity, clip);
        };
        switch (enum_value(o, "ScaleType", 0)) {
            case kScaleFit: {  // all of the image, as large as fits, centred
                const float s = std::min(box.w / sub.x, box.h / sub.y);
                const float w = sub.x * s, h = sub.y * s;
                quad({box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h}, off.x, off.y, sub.x, sub.y, p.clip);
                break;
            }
            case kScaleCrop: {  // fills the box, the middle of the image kept
                const float s = std::max(box.w / sub.x, box.h / sub.y);
                const float sw = box.w / s, sh = box.h / s;
                quad(box, off.x + (sub.x - sw) / 2, off.y + (sub.y - sh) / 2, sw, sh, p.clip);
                break;
            }
            case kScaleTile: {  // repeated at TileSize from the top left, cut at the box
                const UDim2 tile = get_or<UDim2>(o, "TileSize", UDim2{{1, 0}, {1, 0}});
                const float tw = tile.x.scale * box.w + float(tile.x.offset) * p.scale;
                const float th = tile.y.scale * box.h + float(tile.y.offset) * p.scale;
                if (tw <= 0 || th <= 0) break;
                const int nx = int(std::ceil(box.w / tw)), ny = int(std::ceil(box.h / th));
                if (nx * ny > kMaxTiles) break;
                const Box clip = intersect(p.clip, box);
                for (int y = 0; y < ny; ++y)
                    for (int x = 0; x < nx; ++x)
                        quad({box.x + float(x) * tw, box.y + float(y) * th, tw, th}, off.x, off.y, sub.x, sub.y,
                             clip);
                break;
            }
            case kScaleSlice: {  // nine-slice: corners keep their size, edges and middle stretch
                const Rect centre = get_or<Rect>(o, "SliceCenter", Rect{});
                const float s = std::max(0.0f, number(o, "SliceScale", 1)) * p.scale;
                if (centre.max.x <= centre.min.x || centre.max.y <= centre.min.y) {
                    quad(box, off.x, off.y, sub.x, sub.y, p.clip);  // no centre given: stretch
                    break;
                }
                // Source and destination edges along each axis.
                const float sxs[4] = {0, centre.min.x, centre.max.x, sub.x};
                const float sys[4] = {0, centre.min.y, centre.max.y, sub.y};
                const float dxs[4] = {box.x, box.x + centre.min.x * s, box.right() - (sub.x - centre.max.x) * s,
                                      box.right()};
                const float dys[4] = {box.y, box.y + centre.min.y * s, box.bottom() - (sub.y - centre.max.y) * s,
                                      box.bottom()};
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 3; ++x)
                        quad({dxs[x], dys[y], dxs[x + 1] - dxs[x], dys[y + 1] - dys[y]}, off.x + sxs[x],
                             off.y + sys[y], sxs[x + 1] - sxs[x], sys[y + 1] - sys[y], p.clip);
                break;
            }
            default:  // Stretch, the only one UICorner rounds
                // shortcut: Fit, Crop, Tile and Slice images keep square
                // corners; round them when someone needs it.
                if (GuiQuad* q = quad(box, off.x, off.y, sub.x, sub.y, p.clip)) q->radius = corner_radius(o, box, p.scale);
        }
    }

    // TextLabels, TextButtons and TextBoxes draw their Text inside their
    // content box (UIPadding applies). An empty TextBox shows its
    // PlaceholderText in PlaceholderColor3.
    void draw_text(const Placed& p, uint32_t g) {
        const Instance& o = *p.object;
        if (!text_ || !is_text_object(o)) return;
        TextStyle st;
        st.text = get_or<std::string>(o, "Text", "");
        st.color = get_or<Color3>(o, "TextColor3", st.color);
        if (st.text.empty() && o.is_a("TextBox")) {
            st.text = get_or<std::string>(o, "PlaceholderText", "");
            st.color = get_or<Color3>(o, "PlaceholderColor3", st.color);
        }
        st.size = number(o, "TextSize", 14) * p.scale;
        st.transparency = number(o, "TextTransparency", 0);
        st.x_align = enum_value(o, "TextXAlignment", 2);
        st.y_align = enum_value(o, "TextYAlignment", 1);
        st.wrapped = get_or<bool>(o, "TextWrapped", false);
        st.scaled = get_or<bool>(o, "TextScaled", false);
        // Only scaled text is held to the constraint (a guess: the docs
        // describe it with TextScaled).
        if (const Instance* tc = child_of_class(o, "UITextSizeConstraint")) {
            st.min_scaled = number(*tc, "MinTextSize", 1);
            st.max_scaled = number(*tc, "MaxTextSize", 100);
        }
        st.min_scaled *= p.scale;
        st.max_scaled *= p.scale;
        st.truncate = enum_value(o, "TextTruncate", 0);
        st.line_height = number(o, "LineHeight", 1);
        const Box box = scaled_content_box(o, p.rect, p.scale);
        // A Contextual UIStroke outlines the letters: the text drawn in the
        // stroke colour shifted Thickness pixels in eight directions,
        // under the text itself.
        // shortcut: overlapping copies make a see-through stroke darker
        // where they meet; draw a real outline (a distance field atlas) if
        // that shows.
        if (const Instance* s = stroke_of(o); s && enum_value(*s, "ApplyStrokeMode", 0) != kStrokeBorder) {
            const float t = number(*s, "Thickness", 1) * p.scale;
            TextStyle outline = st;
            outline.color = get_or<Color3>(*s, "Color", Color3{0, 0, 0});
            outline.transparency = 1 - (1 - std::clamp(st.transparency, 0.0f, 1.0f)) *
                                           (1 - std::clamp(number(*s, "Transparency", 0), 0.0f, 1.0f));
            const uint32_t outline_g = gradient_of(*s, p.rect);
            const size_t outline_from = out_.quads.size();
            for (int dy = -1; t > 0 && dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (dx || dy)
                        text_->draw(outline, {box.x + float(dx) * t, box.y + float(dy) * t, box.w, box.h}, p.clip,
                                    out_);
            tint(outline_from, outline_g);
        }
        const size_t text_from = out_.quads.size();
        const TextFit fit = text_->draw(st, box, p.clip, out_);
        tint(text_from, g);
        out_.objects[p.layout].text_bounds = fit.bounds;
        out_.objects[p.layout].text_fits = fit.fits;
    }

    // A ScrollingFrame shows a bar along each axis it can scroll when the
    // canvas is bigger than the window. The bar's length is the share of
    // the canvas in view, and its place the share scrolled past.
    void draw_scroll_bars(const Placed& p) {
        const Instance& o = *p.object;
        if (!o.is_a("ScrollingFrame")) return;
        const Scroll s = scroll_of(o, p.rect, out_.objects[p.layout].canvas, p.scale);
        const float t = s.thickness;
        if (t <= 0) return;
        const Vector2 at = get_or<Vector2>(o, "CanvasPosition", {});
        const float cw = s.canvas.x, ch = s.canvas.y;
        const Color3 c = get_or<Color3>(o, "ScrollBarImageColor3", Color3{0, 0, 0});
        const float opacity = 1 - std::clamp(number(o, "ScrollBarImageTransparency", 0), 0.0f, 1.0f);
        const Box clip = intersect(p.clip, p.rect);
        if (s.bar_y) {
            const float len = p.rect.h * p.rect.h / ch;
            const float y = p.rect.y + std::clamp(at.y / ch, 0.0f, 1.0f) * p.rect.h;
            add({p.rect.right() - t, y, t, len}, c, opacity, clip);
        }
        if (s.bar_x) {
            const float len = p.rect.w * p.rect.w / cw;
            const float x = p.rect.x + std::clamp(at.x / cw, 0.0f, 1.0f) * p.rect.w;
            add({x, p.rect.bottom() - t, len, t}, c, opacity, clip);
        }
    }

    GuiDrawList& out_;
    TextEngine* text_;     // null: no text
    ImageCache* images_;   // null: no images
    std::vector<Placed> placed_;
    std::vector<size_t> top_;  // the ScreenGui's own GuiObject children
};

}  // namespace

Box intersect(const Box& a, const Box& b) {
    const float x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
    const float x1 = std::min(a.right(), b.right()), y1 = std::min(a.bottom(), b.bottom());
    return {x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
}

float resolve(const UDim& u, float parent) { return u.scale * parent + float(u.offset); }

Box place(const UDim2& position, const UDim2& size, const Vector2& anchor, int32_t size_constraint,
          const Box& parent) {
    // SizeConstraint picks which parent axis each Size.Scale is measured
    // against: RelativeXX uses the width for both, RelativeYY the height.
    const float sx_parent = size_constraint == kSizeConstraintYY ? parent.h : parent.w;
    const float sy_parent = size_constraint == kSizeConstraintXX ? parent.w : parent.h;
    Box b;
    b.w = resolve(size.x, sx_parent);
    b.h = resolve(size.y, sy_parent);
    // Position places the anchor point; AnchorPoint is a share of the
    // object's own size.
    b.x = parent.x + resolve(position.x, parent.w) - anchor.x * b.w;
    b.y = parent.y + resolve(position.y, parent.h) - anchor.y * b.h;
    return b;
}

GuiDrawList build_layer(Instance& layer, Vector2 canvas, TextEngine* text, ImageCache* images) {
    GuiDrawList out;
    Builder(out, text, images).screen_gui(layer, canvas);
    return out;
}

GuiDrawList build_gui(const Instance& root, Vector2 screen_size, TextEngine* text, ImageCache* images) {
    std::vector<Instance*> screens;
    for (const auto& c : root.children())
        if (c->is_a("ScreenGui") && get_or<bool>(*c, "Enabled", true)) screens.push_back(c.get());
    std::stable_sort(screens.begin(), screens.end(), [](const Instance* a, const Instance* b) {
        return number(*a, "DisplayOrder", 0) < number(*b, "DisplayOrder", 0);
    });
    GuiDrawList out;
    Builder builder(out, text, images);
    for (Instance* sg : screens) builder.screen_gui(*sg, screen_size);
    return out;
}

namespace {

bool same(const Value& v, Vector2 want) {
    const auto* p = std::get_if<Vector2>(&v);
    return p && p->x == want.x && p->y == want.y;
}

// Writes a read-only property unless it already holds that value.
void set_if_changed(Instance& o, const char* prop, Vector2 value) {
    if (!same(o.get(prop, Access::Engine), value)) o.set(prop, value, Access::Engine);
}

}  // namespace

void write_absolute(const GuiDrawList& list) {
    for (const GuiObjectLayout& l : list.objects) {
        Instance& o = *l.object;
        set_if_changed(o, "AbsolutePosition", {l.rect.x, l.rect.y});
        set_if_changed(o, "AbsoluteSize", {l.rect.w, l.rect.h});
        if (o.is_a("ScrollingFrame")) {
            set_if_changed(o, "AbsoluteCanvasSize", l.canvas);
            set_if_changed(o, "AbsoluteWindowSize", l.window);
        }
        if (l.has_text) {
            set_if_changed(o, "TextBounds", l.text_bounds);
            if (get_or<bool>(o, "TextFits", !l.text_fits) != l.text_fits) o.set("TextFits", l.text_fits, Access::Engine);
        }
    }
    for (const GuiLayoutResult& l : list.layouts) {
        set_if_changed(*l.layout, "AbsoluteContentSize", l.content_size);
        if (l.layout->is_a("UIGridLayout")) {
            set_if_changed(*l.layout, "AbsoluteCellSize", l.cell_size);
            set_if_changed(*l.layout, "AbsoluteCellCount", l.cell_count);
        }
    }
}

bool scroll_at(const GuiDrawList& list, Vector2 at, float wheel) {
    // Later entries are deeper in the tree or on a higher ScreenGui, so the
    // first hit from the back is the innermost frame.
    for (auto it = list.objects.rbegin(); it != list.objects.rend(); ++it) {
        Instance& o = *it->object;
        if (!o.is_a("ScrollingFrame") || !get_or<bool>(o, "ScrollingEnabled", true)) continue;
        const Box shown = intersect(it->rect, it->clip);
        if (at.x < shown.x || at.y < shown.y || at.x >= shown.right() || at.y >= shown.bottom()) continue;
        const Vector2 max{std::max(0.0f, it->canvas.x - it->window.x), std::max(0.0f, it->canvas.y - it->window.y)};
        const int32_t dir = enum_value(o, "ScrollingDirection", kScrollXY);
        // The wheel scrolls down the canvas, or across when it only scrolls
        // sideways. Up on the wheel moves towards the top.
        const bool across = dir == kScrollX || (dir == kScrollXY && max.y <= 0);
        if ((across ? max.x : max.y) <= 0) continue;  // nothing to scroll: let an outer frame have it
        Vector2 pos = get_or<Vector2>(o, "CanvasPosition", {});
        float& axis = across ? pos.x : pos.y;
        axis = std::clamp(axis - wheel * kWheelStep, 0.0f, across ? max.x : max.y);
        set_if_changed(o, "CanvasPosition", pos);
        return true;
    }
    return false;
}

}  // namespace goblocks::gui
