// Laying out ScreenGuis into rectangles. See gui_layout.hpp for the
// overview and docs/design/0009-gui-objects.md for the rules.
#include "gui_layout.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <variant>

#include "engine/core/instance.hpp"
#include "text.hpp"

namespace goblocks::gui {

namespace {

// Enum values from api/enums.gbapi.
constexpr int32_t kSizeConstraintXX = 1, kSizeConstraintYY = 2;
constexpr int32_t kBorderOutline = 0, kBorderMiddle = 1;
constexpr int32_t kZIndexGlobal = 0;
constexpr int32_t kScrollX = 1, kScrollY = 2, kScrollXY = 4;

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

// One laid-out GuiObject: where it is, what clips it, and the order keys.
struct Placed {
    const Instance* object = nullptr;
    Box rect;
    Box clip;
    int32_t z = 1;
    std::vector<size_t> children;  // indices of its laid-out children, in tree order
};

class Builder {
public:
    Builder(GuiDrawList& out, TextEngine* text) : out_(out), text_(text) {}

    void screen_gui(const Instance& sg, Vector2 screen) {
        placed_.clear();
        top_.clear();
        const Box screen_box{0, 0, screen.x, screen.y};
        place_children(sg, content_box(sg, screen_box), screen_box, SIZE_MAX);
        if (enum_value(sg, "ZIndexBehavior", 1) == kZIndexGlobal)
            draw_global();
        else
            draw_sibling(top_);
    }

private:
    // Lays out the GuiObject children of `parent` inside `content`, clipped
    // by `clip`, and recurses into each.
    void place_children(const Instance& parent, const Box& content, const Box& clip, size_t parent_index) {
        for (const auto& child : parent.children()) {
            const Instance& c = *child;
            if (!c.is_a("GuiObject") || !get_or<bool>(c, "Visible", true)) continue;
            Placed p;
            p.object = &c;
            p.rect = place(get_or<UDim2>(c, "Position", {}), get_or<UDim2>(c, "Size", {}),
                           get_or<Vector2>(c, "AnchorPoint", {}), enum_value(c, "SizeConstraint", 0), content);
            p.clip = clip;
            p.z = int32_t(number(c, "ZIndex", 1));
            const size_t index = placed_.size();
            placed_.push_back(p);
            (parent_index == SIZE_MAX ? top_ : placed_[parent_index].children).push_back(index);

            Box inner = content_box(c, p.rect);
            Box inner_clip = clip;
            if (c.is_a("ScrollingFrame")) {
                // Children live on the canvas, which scrolls under the
                // frame's window; the window always clips.
                const UDim2 canvas = get_or<UDim2>(c, "CanvasSize", {});
                const Vector2 at = get_or<Vector2>(c, "CanvasPosition", {});
                const Box canvas_box{p.rect.x - at.x, p.rect.y - at.y, resolve(canvas.x, p.rect.w),
                                     resolve(canvas.y, p.rect.h)};
                inner = content_box(c, canvas_box);
                inner_clip = intersect(clip, p.rect);
            } else if (get_or<bool>(c, "ClipsDescendants", false)) {
                inner_clip = intersect(clip, p.rect);
            }
            place_children(c, inner, inner_clip, index);
        }
    }

    // In Sibling mode an object is drawn, then its children by ZIndex (ties
    // in tree order), each with its whole subtree, then its scroll bars on
    // top of its children.
    void draw_sibling(std::vector<size_t> kids) {
        std::stable_sort(kids.begin(), kids.end(), [&](size_t a, size_t b) { return placed_[a].z < placed_[b].z; });
        for (size_t i : kids) {
            draw_object(placed_[i]);
            draw_text(placed_[i]);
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
        for (size_t i : order) {
            draw_object(placed_[i]);
            draw_text(placed_[i]);
        }
        for (size_t i : order) draw_scroll_bars(placed_[i]);
    }

    void add(const Box& rect, Color3 color, float opacity, const Box& clip) {
        if (empty(rect) || opacity <= 0) return;
        const Box visible = intersect(rect, clip);
        if (empty(visible)) return;
        out_.quads.push_back({rect, color.r, color.g, color.b, opacity, clip});
    }

    // The background, then the border over it. The border fades with the
    // background (BackgroundTransparency applies to both).
    void draw_object(const Placed& p) {
        const Instance& o = *p.object;
        const float opacity = 1 - std::clamp(number(o, "BackgroundTransparency", 0), 0.0f, 1.0f);
        add(p.rect, get_or<Color3>(o, "BackgroundColor3", Color3{0.64f, 0.64f, 0.65f}), opacity, p.clip);
        const float size = number(o, "BorderSizePixel", 1);
        if (size <= 0) return;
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

    // TextLabels, TextButtons and TextBoxes draw their Text inside their
    // content box (UIPadding applies). An empty TextBox shows its
    // PlaceholderText in PlaceholderColor3.
    void draw_text(const Placed& p) {
        const Instance& o = *p.object;
        if (!text_ || !(o.is_a("TextLabel") || o.is_a("TextButton") || o.is_a("TextBox"))) return;
        TextStyle st;
        st.text = get_or<std::string>(o, "Text", "");
        st.color = get_or<Color3>(o, "TextColor3", st.color);
        if (st.text.empty() && o.is_a("TextBox")) {
            st.text = get_or<std::string>(o, "PlaceholderText", "");
            st.color = get_or<Color3>(o, "PlaceholderColor3", st.color);
        }
        st.size = number(o, "TextSize", 14);
        st.transparency = number(o, "TextTransparency", 0);
        st.x_align = enum_value(o, "TextXAlignment", 2);
        st.y_align = enum_value(o, "TextYAlignment", 1);
        st.wrapped = get_or<bool>(o, "TextWrapped", false);
        st.scaled = get_or<bool>(o, "TextScaled", false);
        st.truncate = enum_value(o, "TextTruncate", 0);
        st.line_height = number(o, "LineHeight", 1);
        text_->draw(st, content_box(o, p.rect), p.clip, out_);
    }

    // A ScrollingFrame shows a bar along each axis it can scroll when the
    // canvas is bigger than the window. The bar's length is the share of
    // the canvas in view, and its place the share scrolled past.
    void draw_scroll_bars(const Placed& p) {
        const Instance& o = *p.object;
        if (!o.is_a("ScrollingFrame") || !get_or<bool>(o, "ScrollingEnabled", true)) return;
        const float t = number(o, "ScrollBarThickness", 12);
        if (t <= 0) return;
        const int32_t dir = enum_value(o, "ScrollingDirection", kScrollXY);
        const UDim2 canvas = get_or<UDim2>(o, "CanvasSize", {});
        const Vector2 at = get_or<Vector2>(o, "CanvasPosition", {});
        const float cw = resolve(canvas.x, p.rect.w), ch = resolve(canvas.y, p.rect.h);
        const Color3 c = get_or<Color3>(o, "ScrollBarImageColor3", Color3{0, 0, 0});
        const float opacity = 1 - std::clamp(number(o, "ScrollBarImageTransparency", 0), 0.0f, 1.0f);
        const Box clip = intersect(p.clip, p.rect);
        if ((dir == kScrollY || dir == kScrollXY) && ch > p.rect.h) {
            const float len = p.rect.h * p.rect.h / ch;
            const float y = p.rect.y + std::clamp(at.y / ch, 0.0f, 1.0f) * p.rect.h;
            add({p.rect.right() - t, y, t, len}, c, opacity, clip);
        }
        if ((dir == kScrollX || dir == kScrollXY) && cw > p.rect.w) {
            const float len = p.rect.w * p.rect.w / cw;
            const float x = p.rect.x + std::clamp(at.x / cw, 0.0f, 1.0f) * p.rect.w;
            add({x, p.rect.bottom() - t, len, t}, c, opacity, clip);
        }
    }

    GuiDrawList& out_;
    TextEngine* text_;  // null: no text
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

GuiDrawList build_gui(const Instance& root, Vector2 screen_size, TextEngine* text) {
    std::vector<const Instance*> screens;
    for (const auto& c : root.children())
        if (c->is_a("ScreenGui") && get_or<bool>(*c, "Enabled", true)) screens.push_back(c.get());
    std::stable_sort(screens.begin(), screens.end(), [](const Instance* a, const Instance* b) {
        return number(*a, "DisplayOrder", 0) < number(*b, "DisplayOrder", 0);
    });
    GuiDrawList out;
    Builder builder(out, text);
    for (const Instance* sg : screens) builder.screen_gui(*sg, screen_size);
    return out;
}

}  // namespace goblocks::gui
