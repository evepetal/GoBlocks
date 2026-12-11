// Tests for engine/gui: placing GuiObjects (UDim2, AnchorPoint,
// SizeConstraint, UIPadding), what is drawn and in which order
// (Visible, Enabled, DisplayOrder, ZIndexBehavior), clipping, borders and
// ScrollingFrame canvases and bars, layouts and size constraints.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <utility>
#include <variant>
#include <memory>
#include <string>

#include "check.hpp"
#include "engine/core/instance.hpp"
#include "engine/gui/gui_layout.hpp"
#include "engine/gui/images.hpp"
#include "engine/gui/text.hpp"

using namespace goblocks;
using namespace goblocks::gui;

namespace {

const Vector2 kScreen{800, 600};

// A GuiObject under parent with a solid background, no border, and the
// given colour (only the red channel, to tell objects apart in the list).
Instance* frame(Instance* parent, UDim2 position, UDim2 size, float red, const char* cls = "Frame") {
    auto f = Instance::create(cls, Access::Engine);
    f->set("Position", position, Access::Engine);
    f->set("Size", size, Access::Engine);
    f->set("BackgroundColor3", Color3{red, 0, 0}, Access::Engine);
    f->set("BorderSizePixel", int64_t(0), Access::Engine);
    f->set_parent(parent);
    return f.get();
}

UDim2 px(int x, int y) { return {{0, x}, {0, y}}; }

bool same(const Box& a, const Box& b) {
    return std::fabs(a.x - b.x) < 1e-3f && std::fabs(a.y - b.y) < 1e-3f && std::fabs(a.w - b.w) < 1e-3f &&
           std::fabs(a.h - b.h) < 1e-3f;
}

// The quad drawn with this red value, or nullptr.
const GuiQuad* quad_of(const GuiDrawList& list, float red) {
    for (const GuiQuad& q : list.quads)
        if (std::fabs(q.r - red) < 1e-4f) return &q;
    return nullptr;
}

// Position of the quad with this red value in the draw order, or -1.
int order_of(const GuiDrawList& list, float red) {
    for (size_t i = 0; i < list.quads.size(); ++i)
        if (std::fabs(list.quads[i].r - red) < 1e-4f) return int(i);
    return -1;
}

struct Place {
    std::shared_ptr<Instance> starter = Instance::create("Folder", Access::Engine);  // stands in for StarterGui
    Instance* gui = nullptr;
    Place() {
        auto sg = Instance::create("ScreenGui", Access::Engine);
        sg->set_parent(starter.get());
        gui = sg.get();
    }
};

// The worked example from the Creator Hub "Position and size" page: Scale
// is a share of the parent, Offset adds pixels, AnchorPoint is a share of
// the object's own size.
void test_place() {
    const Box parent{100, 50, 400, 200};
    Box b = place({{0.5f, 20}, {0, 10}}, {{0.25f, 0}, {0, 40}}, {0, 0}, 0, parent);
    CHECK(same(b, {100 + 200 + 20, 50 + 10, 100, 40}));
    // Centred with AnchorPoint (0.5, 0.5).
    b = place({{0.5f, 0}, {0.5f, 0}}, {{0, 100}, {0, 50}}, {0.5f, 0.5f}, 0, parent);
    CHECK(same(b, {100 + 200 - 50, 50 + 100 - 25, 100, 50}));
    // RelativeXX measures both Size scales against the width, RelativeYY
    // against the height.
    b = place({}, {{0.5f, 0}, {0.5f, 0}}, {0, 0}, 1, parent);
    CHECK(same(b, {100, 50, 200, 200}));
    b = place({}, {{0.5f, 0}, {0.5f, 0}}, {0, 0}, 2, parent);
    CHECK(same(b, {100, 50, 100, 100}));
    CHECK_NEAR(resolve({0.5f, -10}, 300), 140, 1e-4);
    CHECK(same(intersect({0, 0, 10, 10}, {5, 5, 10, 10}), {5, 5, 5, 5}));
    CHECK(intersect({0, 0, 10, 10}, {20, 20, 5, 5}).w == 0);
}

// Children are placed inside their parent; UIPadding shrinks that box.
void test_nesting_and_padding() {
    Place p;
    Instance* outer = frame(p.gui, px(100, 100), px(400, 300), 0.1f);
    frame(outer, {{1, 0}, {1, 0}}, px(50, 50), 0.2f)->set("AnchorPoint", Vector2{1, 1}, Access::Engine);
    GuiDrawList list = build_gui(*p.starter, kScreen);
    const GuiQuad* inner = quad_of(list, 0.2f);
    CHECK(inner && same(inner->rect, {450, 350, 50, 50}));  // bottom-right corner of the outer frame

    auto pad = Instance::create("UIPadding", Access::Engine);
    pad->set("PaddingRight", UDim{0, 20}, Access::Engine);
    pad->set("PaddingBottom", UDim{0.1f, 0}, Access::Engine);  // 10% of 300 = 30
    pad->set_parent(outer);
    list = build_gui(*p.starter, kScreen);
    inner = quad_of(list, 0.2f);
    CHECK(inner && same(inner->rect, {430, 320, 50, 50}));
}

// Invisible objects hide their subtree; disabled ScreenGuis draw nothing;
// ScreenGuis stack by DisplayOrder.
void test_visibility_and_display_order() {
    Place p;
    Instance* a = frame(p.gui, px(0, 0), px(10, 10), 0.1f);
    frame(a, px(0, 0), px(5, 5), 0.2f);
    a->set("Visible", false, Access::Engine);
    GuiDrawList list = build_gui(*p.starter, kScreen);
    CHECK(list.quads.empty());
    a->set("Visible", true, Access::Engine);
    CHECK(build_gui(*p.starter, kScreen).quads.size() == 2);

    // A second ScreenGui with a lower DisplayOrder goes underneath, even
    // though it comes later in the tree.
    auto under = Instance::create("ScreenGui", Access::Engine);
    under->set("DisplayOrder", int64_t(-1), Access::Engine);
    under->set_parent(p.starter.get());
    frame(under.get(), px(0, 0), px(10, 10), 0.3f);
    list = build_gui(*p.starter, kScreen);
    CHECK(order_of(list, 0.3f) == 0);
    p.gui->set("Enabled", false, Access::Engine);
    list = build_gui(*p.starter, kScreen);
    CHECK(list.quads.size() == 1 && order_of(list, 0.3f) == 0);
}

// Sibling: a parent and its whole subtree draw together, siblings by
// ZIndex. Global: ZIndex alone, across the ScreenGui.
void test_zindex() {
    Place p;
    Instance* low = frame(p.gui, px(0, 0), px(100, 100), 0.1f);
    Instance* low_child = frame(low, px(0, 0), px(50, 50), 0.2f);
    Instance* high = frame(p.gui, px(0, 0), px(100, 100), 0.3f);
    low->set("ZIndex", int64_t(2), Access::Engine);
    low_child->set("ZIndex", int64_t(1), Access::Engine);
    high->set("ZIndex", int64_t(1), Access::Engine);
    // Sibling (the default is Global, as Studio's): high (Z1) first, then low (Z2) with its child.
    p.gui->set("ZIndexBehavior", EnumValue{"ZIndexBehavior", 1}, Access::Engine);
    GuiDrawList list = build_gui(*p.starter, kScreen);
    CHECK(order_of(list, 0.3f) == 0 && order_of(list, 0.1f) == 1 && order_of(list, 0.2f) == 2);
    // Global: both Z1 objects first in tree order (the child, then high),
    // then low; the child now draws under its parent.
    p.gui->set("ZIndexBehavior", EnumValue{"ZIndexBehavior", 0}, Access::Engine);
    list = build_gui(*p.starter, kScreen);
    CHECK(order_of(list, 0.2f) == 0 && order_of(list, 0.3f) == 1 && order_of(list, 0.1f) == 2);
}

// ClipsDescendants carries the parent's box down as each child's clip.
void test_clipping() {
    Place p;
    Instance* box = frame(p.gui, px(10, 10), px(100, 100), 0.1f);
    frame(box, px(50, 50), px(100, 100), 0.2f);
    GuiDrawList list = build_gui(*p.starter, kScreen);
    const GuiQuad* child = quad_of(list, 0.2f);
    CHECK(child && same(child->clip, {0, 0, 800, 600}));
    box->set("ClipsDescendants", true, Access::Engine);
    list = build_gui(*p.starter, kScreen);
    child = quad_of(list, 0.2f);
    CHECK(child && same(child->clip, {10, 10, 100, 100}));
    CHECK(child && same(child->rect, {60, 60, 100, 100}));  // the rect is unchanged; the clip cuts it
    // A child wholly outside its clipping parent is not drawn at all.
    frame(box, px(500, 500), px(10, 10), 0.3f);
    CHECK(quad_of(build_gui(*p.starter, kScreen), 0.3f) == nullptr);
}

// Borders: Outline sits outside the box, Middle straddles its edge, Inset
// sits inside it. Four strips, in BorderColor3.
void test_borders() {
    Place p;
    Instance* f = frame(p.gui, px(100, 100), px(50, 40), 0.1f);
    f->set("BorderSizePixel", int64_t(4), Access::Engine);
    f->set("BorderColor3", Color3{0.9f, 0, 0}, Access::Engine);
    auto outer_of = [&]() {
        GuiDrawList list = build_gui(*p.starter, kScreen);
        Box top{};
        for (const GuiQuad& q : list.quads)
            if (std::fabs(q.r - 0.9f) < 1e-4f) {
                top = q.rect;
                break;  // the first strip is the top one, full width
            }
        CHECK(list.quads.size() == 5);
        return top;
    };
    CHECK(same(outer_of(), {96, 96, 58, 4}));
    f->set("BorderMode", EnumValue{"BorderMode", 1}, Access::Engine);
    CHECK(same(outer_of(), {98, 98, 54, 4}));
    f->set("BorderMode", EnumValue{"BorderMode", 2}, Access::Engine);
    CHECK(same(outer_of(), {100, 100, 50, 4}));
    // A fully transparent background takes its border with it.
    f->set("BackgroundTransparency", 1.0, Access::Engine);
    CHECK(build_gui(*p.starter, kScreen).quads.empty());
}

// A ScrollingFrame lays its children out on its canvas, moved by
// CanvasPosition, clips them to its window and shows bars.
void test_scrolling_frame() {
    Place p;
    Instance* sf = frame(p.gui, px(100, 100), px(200, 100), 0.1f, "ScrollingFrame");
    sf->set("CanvasSize", UDim2{{0, 0}, {4, 0}}, Access::Engine);  // 200 x 400 canvas
    sf->set("CanvasPosition", Vector2{0, 100}, Access::Engine);
    sf->set("ScrollBarImageColor3", Color3{0.5f, 0, 0}, Access::Engine);
    frame(sf, {{0, 0}, {0.375f, 0}}, px(20, 20), 0.2f);  // 150 down the canvas
    GuiDrawList list = build_gui(*p.starter, kScreen);
    const GuiQuad* child = quad_of(list, 0.2f);
    CHECK(child && same(child->rect, {100, 100 + 150 - 100, 20, 20}));
    CHECK(child && same(child->clip, {100, 100, 200, 100}));
    // Only the vertical bar: the canvas is as wide as the window. A quarter
    // of the canvas is in view, a quarter scrolled past.
    const GuiQuad* bar = quad_of(list, 0.5f);
    CHECK(bar && same(bar->rect, {300 - 12, 100 + 25, 12, 25}));
    CHECK(order_of(list, 0.5f) > order_of(list, 0.2f));  // on top of the content
    sf->set("ScrollingDirection", EnumValue{"ScrollingDirection", 1}, Access::Engine);  // X only
    CHECK(quad_of(build_gui(*p.starter, kScreen), 0.5f) == nullptr);
}

size_t letters(const GuiDrawList& list) {
    size_t n = 0;
    for (const GuiQuad& q : list.quads) n += q.textured;
    return n;
}

// Leftmost and rightmost edges of the letters in a list.
std::pair<float, float> letter_span(const GuiDrawList& list) {
    float lo = 1e9f, hi = -1e9f;
    for (const GuiQuad& q : list.quads)
        if (q.textured) lo = std::min(lo, q.rect.x), hi = std::max(hi, q.rect.right());
    return {lo, hi};
}

void test_utf8() {
    CHECK(decode_utf8("Ab") == U"Ab");
    CHECK(decode_utf8("\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80") == U"\u00E9\u20AC\U0001F600");
    CHECK(decode_utf8("a\x80" "b") == U"a\uFFFDb");  // stray continuation byte
    CHECK(decode_utf8("a\xE2\x82") == U"a\uFFFD\uFFFD");  // cut short at the end
}

void test_measure_and_wrap() {
    TextEngine text;
    const Vector2 one = text.measure("Hello", 20);
    const Vector2 two = text.measure("Hello Hello", 20);
    CHECK(one.x > 20 && two.x > 2 * one.x - 1 && std::fabs(one.y - 20) < 1e-3f);
    // Wrapped at about one word's width: two lines, so twice as tall less
    // nothing (LineHeight 1).
    const Vector2 wrapped = text.measure("Hello Hello", 20, 1, one.x + 2);
    CHECK(std::fabs(wrapped.y - 40) < 1e-3f && wrapped.x <= one.x + 2);
    CHECK(std::fabs(text.measure("a\nb", 10, 1.5f).y - 25) < 1e-3f);  // 1.5 lines apart, plus one line
}

void test_text_alignment_scaling_and_truncation() {
    TextEngine text;
    const Box box{100, 100, 300, 50};
    const Box screen{0, 0, 800, 600};
    TextStyle st;
    st.text = "Hi";
    st.size = 20;
    st.x_align = 0;
    GuiDrawList left;
    text.draw(st, box, screen, left);
    CHECK(letters(left) == 2);
    CHECK(letter_span(left).first >= 100 && letter_span(left).first < 105);
    st.x_align = 1;
    GuiDrawList right;
    text.draw(st, box, screen, right);
    CHECK(letter_span(right).second <= 400 && letter_span(right).second > 395);

    // TextScaled grows short text to the box's height.
    st.scaled = true;
    GuiDrawList scaled;
    text.draw(st, box, screen, scaled);
    float tallest = 0;
    for (const GuiQuad& q : scaled.quads) tallest = std::max(tallest, q.rect.h);
    CHECK(tallest > 25);  // an "H" at size 50 is far taller than at 20

    // AtEnd truncation: a line too wide for the box ends in an ellipsis
    // and stays inside it.
    TextStyle lng;
    lng.text = "This sentence is much too long for the box";
    lng.size = 20;
    lng.x_align = 0;
    lng.truncate = 1;
    GuiDrawList cut;
    text.draw(lng, {0, 0, 120, 30}, screen, cut);
    CHECK(letters(cut) > 3 && letters(cut) < 20);
    CHECK(letter_span(cut).second <= 121);
}

// Through build_gui: a TextLabel draws letters, a TextBox with no Text
// draws its placeholder, and nothing is drawn without a text engine.
void test_labels_in_layout() {
    Place p;
    Instance* label = frame(p.gui, px(10, 10), px(200, 40), 0.1f, "TextLabel");
    label->set("Text", std::string("Score"), Access::Engine);
    CHECK(letters(build_gui(*p.starter, kScreen)) == 0);
    TextEngine text;
    CHECK(letters(build_gui(*p.starter, kScreen, &text)) == 5);
    Instance* box = frame(p.gui, px(10, 60), px(200, 40), 0.2f, "TextBox");
    box->set("Text", std::string(""), Access::Engine);
    box->set("PlaceholderText", std::string("Name"), Access::Engine);
    CHECK(letters(build_gui(*p.starter, kScreen, &text)) == 9);
    CHECK(text.atlas().version > 1);  // letters were rasterised into the atlas
}

// Writes a w x h binary PPM (which stb_image reads) of one colour and
// returns its path.
std::string write_ppm(const char* name, int w, int h, unsigned char r, unsigned char g, unsigned char b) {
    const std::string path = (std::filesystem::temp_directory_path() / name).string();
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (int i = 0; i < w * h; ++i) {
            const unsigned char px[3] = {r, g, b};
            std::fwrite(px, 1, 3, f);
        }
        std::fclose(f);
    }
    return path;
}

std::vector<const GuiQuad*> image_quads(const GuiDrawList& list) {
    std::vector<const GuiQuad*> out;
    for (const GuiQuad& q : list.quads)
        if (q.image) out.push_back(&q);
    return out;
}

void test_image_cache() {
    CHECK(local_path("") == "");
    CHECK(local_path("rbxassetid://12345") == "");
    CHECK(local_path("rbxasset://textures/face.png") == "");
    CHECK(local_path("https://example.com/a.png") == "");
    CHECK(local_path("file:///tmp/a.png") == "/tmp/a.png");
    CHECK(local_path("pictures/a.png") == "pictures/a.png");
    ImageCache cache;
    CHECK(cache.find("rbxassetid://1") == 0);
    CHECK(cache.find("/no/such/file.png") == 0);
    const std::string path = write_ppm("goblocks_test_image.ppm", 4, 2, 255, 0, 0);
    const uint32_t id = cache.find(path);
    CHECK(id == 1 && cache.find(path) == id && cache.find("file://" + path) == 2);
    const Image* img = cache.get(id);
    CHECK(img && img->width == 4 && img->height == 2 && img->rgba.size() == 32 && img->rgba[0] == 255);
    CHECK(cache.get(0) == nullptr && cache.get(99) == nullptr);
}

// Each ScaleType through build_gui, with a 40 x 20 image in a 100 x 100 box.
void test_image_scale_types() {
    Place p;
    ImageCache cache;
    Instance* label = frame(p.gui, px(0, 0), px(100, 100), 0.1f, "ImageLabel");
    label->set("Image", write_ppm("goblocks_test_wide.ppm", 40, 20, 0, 0, 255), Access::Engine);
    auto scale = [&](int type) {
        label->set("ScaleType", EnumValue{"ScaleType", type}, Access::Engine);
        return build_gui(*p.starter, kScreen, nullptr, &cache);
    };
    GuiDrawList list = scale(0);  // Stretch: the whole image over the whole box
    auto q = image_quads(list);
    CHECK(q.size() == 1 && same(q[0]->rect, {0, 0, 100, 100}) && q[0]->u0 == 0 && q[0]->u1 == 1);
    CHECK(order_of(list, 0.1f) == 0);  // over its background
    list = scale(3);  // Fit: 100 x 50, centred
    q = image_quads(list);
    CHECK(q.size() == 1 && same(q[0]->rect, {0, 25, 100, 50}));
    list = scale(4);  // Crop: the box, the middle half of the image across
    q = image_quads(list);
    CHECK(q.size() == 1 && same(q[0]->rect, {0, 0, 100, 100}));
    CHECK(q.size() == 1 && std::fabs(q[0]->u0 - 0.25f) < 1e-4f && std::fabs(q[0]->u1 - 0.75f) < 1e-4f);
    label->set("TileSize", UDim2{{0, 30}, {0, 50}}, Access::Engine);
    list = scale(2);  // Tile: 4 x 2 tiles, cut at the box
    q = image_quads(list);
    CHECK(q.size() == 8 && same(q[0]->clip, {0, 0, 100, 100}));
    label->set("SliceCenter", Rect{{10, 5}, {30, 15}}, Access::Engine);
    list = scale(1);  // Slice: nine pieces, corners 10 x 5 at SliceScale 1
    q = image_quads(list);
    CHECK(q.size() == 9 && same(q[0]->rect, {0, 0, 10, 5}) && same(q[8]->rect, {90, 95, 10, 5}));
    // ImageRectSize picks part of the file.
    label->set("ImageRectOffset", Vector2{20, 0}, Access::Engine);
    label->set("ImageRectSize", Vector2{20, 20}, Access::Engine);
    list = scale(0);
    q = image_quads(list);
    CHECK(q.size() == 1 && std::fabs(q[0]->u0 - 0.5f) < 1e-4f && std::fabs(q[0]->u1 - 1) < 1e-4f);
    // An online id draws nothing (the background stays).
    label->set("Image", std::string("rbxassetid://1"), Access::Engine);
    CHECK(image_quads(build_gui(*p.starter, kScreen, nullptr, &cache)).empty());
}

}  // namespace

// Absolute* and TextBounds are written back only when they change, so a
// Changed handler runs once per real change, not every frame.
void test_write_absolute() {
    Place p;
    Instance* f = frame(p.gui, px(10, 20), px(30, 40), 0.1f);
    Instance* sf = frame(p.gui, px(0, 100), px(200, 100), 0.2f, "ScrollingFrame");
    sf->set("CanvasSize", UDim2{{0, 0}, {4, 0}}, Access::Engine);  // 200 x 400, so a vertical bar
    Instance* label = frame(p.gui, px(0, 300), px(200, 40), 0.3f, "TextLabel");
    label->set("Text", std::string("Hello"), Access::Engine);
    label->set("TextSize", 14.0, Access::Engine);
    int changes = 0;
    f->changed().connect([&](const std::string&) { ++changes; });
    TextEngine text;
    write_absolute(build_gui(*p.starter, kScreen, &text));
    CHECK(changes == 2);  // AbsolutePosition and AbsoluteSize
    auto v2 = [](const Instance* o, const char* prop) { return std::get<Vector2>(o->get(prop, Access::Engine)); };
    CHECK(v2(f, "AbsolutePosition").x == 10 && v2(f, "AbsolutePosition").y == 20);
    CHECK(v2(f, "AbsoluteSize").x == 30 && v2(f, "AbsoluteSize").y == 40);
    CHECK(v2(p.gui, "AbsoluteSize").x == 800 && v2(p.gui, "AbsoluteSize").y == 600);
    CHECK(v2(sf, "AbsoluteCanvasSize").y == 400);
    CHECK(v2(sf, "AbsoluteWindowSize").x == 200 - 12 && v2(sf, "AbsoluteWindowSize").y == 100);
    const Vector2 bounds = v2(label, "TextBounds");
    CHECK(bounds.x > 20 && bounds.x < 60 && bounds.y == 14);
    CHECK(std::get<bool>(label->get("TextFits", Access::Engine)));
    write_absolute(build_gui(*p.starter, kScreen, &text));
    CHECK(changes == 2);  // nothing moved: nothing written
    label->set("Text", std::string("A much longer line of text that cannot possibly fit in a box this narrow"), Access::Engine);
    write_absolute(build_gui(*p.starter, kScreen, &text));
    CHECK(!std::get<bool>(label->get("TextFits", Access::Engine)));
}

// The wheel scrolls the innermost ScrollingFrame under the pointer, within
// its canvas; elsewhere it is left for the camera.
void test_scroll_at() {
    Place p;
    Instance* outer = frame(p.gui, px(0, 0), px(400, 400), 0.1f, "ScrollingFrame");
    outer->set("CanvasSize", UDim2{{0, 0}, {2, 0}}, Access::Engine);  // 800 tall
    Instance* inner = frame(outer, px(0, 0), px(200, 100), 0.2f, "ScrollingFrame");
    inner->set("CanvasSize", UDim2{{0, 0}, {0, 150}}, Access::Engine);  // 50 to scroll
    GuiDrawList list = build_gui(*p.starter, kScreen);
    auto at = [](const Instance* o) { return std::get<Vector2>(o->get("CanvasPosition", Access::Engine)); };
    CHECK(scroll_at(list, {50, 50}, -1));
    CHECK(at(inner).y == 40 && at(outer).y == 0);
    CHECK(scroll_at(list, {50, 50}, -1));
    CHECK(at(inner).y == 50);  // clamped to the canvas
    CHECK(scroll_at(list, {300, 300}, -2));
    CHECK(at(outer).y == 80);
    CHECK(scroll_at(list, {300, 300}, 5));
    CHECK(at(outer).y == 0);
    CHECK(!scroll_at(list, {500, 500}, -1));  // not over a frame
}

// UICorner rounds the background and hides the border; UIStroke adds a
// band outside the box, or outlines text.
void test_corner_and_stroke() {
    Place p;
    Instance* f = frame(p.gui, px(100, 100), px(100, 40), 0.1f);
    f->set("BorderSizePixel", int64_t(2), Access::Engine);
    auto corner = Instance::create("UICorner", Access::Engine);
    corner->set("CornerRadius", UDim{0.5f, 0}, Access::Engine);
    corner->set_parent(f);
    GuiDrawList list = build_gui(*p.starter, kScreen);
    CHECK(list.quads.size() == 1);  // no border
    CHECK(list.quads.size() == 1 && list.quads[0].radius == 20 && list.quads[0].ring == 0);
    auto stroke = Instance::create("UIStroke", Access::Engine);
    stroke->set("Thickness", 3.0, Access::Engine);
    stroke->set("Color", Color3{0.6f, 0, 0}, Access::Engine);
    stroke->set_parent(f);
    list = build_gui(*p.starter, kScreen);
    const GuiQuad* band = quad_of(list, 0.6f);
    CHECK(band && same(band->rect, {97, 97, 106, 46}) && band->radius == 23 && band->ring == 3);
    CHECK(order_of(list, 0.6f) > order_of(list, 0.1f));
    stroke->set("Enabled", false, Access::Engine);
    CHECK(quad_of(build_gui(*p.starter, kScreen), 0.6f) == nullptr);
    // On a label, Contextual outlines the letters: eight shifted copies.
    Instance* label = frame(p.gui, px(10, 300), px(200, 40), 0.3f, "TextLabel");
    label->set("Text", std::string("Hi"), Access::Engine);
    auto outline = Instance::create("UIStroke", Access::Engine);
    outline->set_parent(label);
    TextEngine text;
    CHECK(letters(build_gui(*p.starter, kScreen, &text)) == 2 * 9);
    outline->set("ApplyStrokeMode", EnumValue{"ApplyStrokeMode", 1}, Access::Engine);  // Border: a band instead
    GuiDrawList bordered = build_gui(*p.starter, kScreen, &text);
    CHECK(letters(bordered) == 2);
}

// A UIGradient tints its parent's background and text but not the
// border; one under a UIStroke tints only the stroke, over the stroke's box.
void test_gradient() {
    Place p;
    Instance* f = frame(p.gui, px(10, 20), px(100, 40), 0.1f, "TextLabel");
    f->set("BorderSizePixel", int64_t(2), Access::Engine);
    f->set("BorderColor3", Color3{0.2f, 0, 0}, Access::Engine);
    f->set("Text", std::string("Hi"), Access::Engine);
    auto g = Instance::create("UIGradient", Access::Engine);
    g->set("Color", ColorSequence{{{0, Color3{1, 0, 0}}, {1, Color3{0, 0, 1}}}}, Access::Engine);
    g->set("Rotation", 90.0, Access::Engine);
    g->set_parent(f);
    TextEngine text;
    GuiDrawList list = build_gui(*p.starter, kScreen, &text);
    CHECK(list.gradients.size() == 1);
    CHECK(list.gradients.size() == 1 && same(list.gradients[0].box, {10, 20, 100, 40}) &&
          list.gradients[0].rotation == 90 && list.gradients[0].color.keys.size() == 2 &&
          list.gradients[0].transparency.keys.size() == 2);  // the default: 0 all along
    CHECK(quad_of(list, 0.1f) && quad_of(list, 0.1f)->gradient == 1);
    CHECK(quad_of(list, 0.2f) && quad_of(list, 0.2f)->gradient == 0);  // border
    for (const GuiQuad& q : list.quads)
        if (q.textured) CHECK(q.gradient == 1);
    g->set("Enabled", false, Access::Engine);
    list = build_gui(*p.starter, kScreen, &text);
    CHECK(list.gradients.empty() && quad_of(list, 0.1f)->gradient == 0);
    // Moved under a Border stroke: the band is tinted, over its own box.
    g->set("Enabled", true, Access::Engine);
    auto stroke = Instance::create("UIStroke", Access::Engine);
    stroke->set("Thickness", 3.0, Access::Engine);
    stroke->set("Color", Color3{0.6f, 0, 0}, Access::Engine);
    stroke->set("ApplyStrokeMode", EnumValue{"ApplyStrokeMode", 1}, Access::Engine);
    stroke->set_parent(f);
    g->set_parent(stroke.get());
    list = build_gui(*p.starter, kScreen, &text);
    CHECK(list.gradients.size() == 1 && same(list.gradients[0].box, {7, 17, 106, 46}));
    CHECK(quad_of(list, 0.6f) && quad_of(list, 0.6f)->gradient == 1);
    CHECK(quad_of(list, 0.1f)->gradient == 0);
}

// A UI component (layout or constraint) under parent.
Instance* component(Instance* parent, const char* cls) {
    auto c = Instance::create(cls, Access::Engine);
    c->set_parent(parent);
    return c.get();
}

EnumValue en(const char* name, int32_t v) { return EnumValue{name, v}; }

// UIListLayout stacks its siblings along FillDirection, Padding apart,
// sorted by SortOrder, ignoring their Position; alignment moves the run
// and each child across it.
void test_list_layout() {
    Place p;
    Instance* box = frame(p.gui, px(100, 100), px(200, 300), 0.1f);
    Instance* b = frame(box, px(50, 50), px(40, 20), 0.3f);  // Position ignored
    b->set("Name", std::string("B"), Access::Engine);
    Instance* a = frame(box, px(0, 0), px(60, 30), 0.2f);
    a->set("Name", std::string("A"), Access::Engine);
    Instance* list = component(box, "UIListLayout");
    list->set("Padding", UDim{0, 10}, Access::Engine);
    GuiDrawList out = build_gui(*p.starter, kScreen);
    // Sorted by Name: A, then B.
    CHECK(same(quad_of(out, 0.2f)->rect, {100, 100, 60, 30}));
    CHECK(same(quad_of(out, 0.3f)->rect, {100, 140, 40, 20}));
    CHECK(out.layouts.size() == 1 && out.layouts[0].content_size.x == 60 && out.layouts[0].content_size.y == 60);

    // LayoutOrder puts B first; Center/Bottom alignment.
    list->set("SortOrder", en("SortOrder", 2), Access::Engine);
    b->set("LayoutOrder", int64_t(-1), Access::Engine);
    list->set("HorizontalAlignment", en("HorizontalAlignment", 0), Access::Engine);
    list->set("VerticalAlignment", en("VerticalAlignment", 2), Access::Engine);
    out = build_gui(*p.starter, kScreen);
    // Run of 20 + 10 + 30 = 60 at the bottom of 300; each centred in 200.
    CHECK(same(quad_of(out, 0.3f)->rect, {100 + 80, 100 + 240, 40, 20}));
    CHECK(same(quad_of(out, 0.2f)->rect, {100 + 70, 100 + 270, 60, 30}));

    // Horizontal, padding as a share of the width.
    list->set("FillDirection", en("FillDirection", 0), Access::Engine);
    list->set("Padding", UDim{0.1f, 0}, Access::Engine);  // 20 px
    list->set("HorizontalAlignment", en("HorizontalAlignment", 1), Access::Engine);
    list->set("VerticalAlignment", en("VerticalAlignment", 1), Access::Engine);
    out = build_gui(*p.starter, kScreen);
    CHECK(same(quad_of(out, 0.3f)->rect, {100, 100, 40, 20}));
    CHECK(same(quad_of(out, 0.2f)->rect, {160, 100, 60, 30}));
    CHECK(out.layouts[0].content_size.x == 120 && out.layouts[0].content_size.y == 30);

    // Written back only in Play, like the other read-only sizes.
    write_absolute(out);
    const Vector2 got = std::get<Vector2>(list->get("AbsoluteContentSize", Access::Engine));
    CHECK(got.x == 120 && got.y == 30);
}

// UIGridLayout gives every child CellSize and fills lines as far as they
// fit; FillDirectionMaxCells caps a line; StartCorner mirrors the grid.
void test_grid_layout() {
    Place p;
    Instance* box = frame(p.gui, px(0, 0), px(230, 400), 0.1f);
    for (int i = 0; i < 5; ++i) {
        Instance* c = frame(box, px(0, 0), px(1, 1), 0.2f + 0.1f * float(i));
        c->set("Name", std::string(1, char('A' + i)), Access::Engine);
    }
    Instance* grid = component(box, "UIGridLayout");  // 100x100 cells, 5 px apart, rows first
    GuiDrawList out = build_gui(*p.starter, kScreen);
    // 230 holds two cells (100 + 5 + 100), so three rows.
    CHECK(same(quad_of(out, 0.2f)->rect, {0, 0, 100, 100}));
    CHECK(same(quad_of(out, 0.3f)->rect, {105, 0, 100, 100}));
    CHECK(same(quad_of(out, 0.4f)->rect, {0, 105, 100, 100}));
    CHECK(same(quad_of(out, 0.6f)->rect, {0, 210, 100, 100}));
    CHECK(out.layouts[0].cell_count.x == 2 && out.layouts[0].cell_count.y == 3);
    CHECK(out.layouts[0].content_size.x == 205 && out.layouts[0].content_size.y == 310);

    // At most one cell per line, starting at the bottom right.
    grid->set("FillDirectionMaxCells", int64_t(1), Access::Engine);
    grid->set("StartCorner", en("StartCorner", 3), Access::Engine);
    out = build_gui(*p.starter, kScreen);
    CHECK(out.layouts[0].cell_count.x == 1 && out.layouts[0].cell_count.y == 5);
    CHECK(same(quad_of(out, 0.2f)->rect, {0, 420, 100, 100}));  // first cell last row: block is 520 tall
    CHECK(same(quad_of(out, 0.6f)->rect, {0, 0, 100, 100}));

    // Columns first, cells as a share of the box.
    grid->set("FillDirectionMaxCells", int64_t(0), Access::Engine);
    grid->set("StartCorner", en("StartCorner", 0), Access::Engine);
    grid->set("FillDirection", en("FillDirection", 1), Access::Engine);
    grid->set("CellSize", UDim2{{0.5f, -5}, {0.25f, 0}}, Access::Engine);  // 110 x 100
    grid->set("CellPadding", UDim2{{0, 10}, {0, 0}}, Access::Engine);
    out = build_gui(*p.starter, kScreen);
    CHECK(same(quad_of(out, 0.5f)->rect, {0, 300, 110, 100}));  // 4 per column
    CHECK(same(quad_of(out, 0.6f)->rect, {120, 0, 110, 100}));
    write_absolute(out);
    const Vector2 cells = std::get<Vector2>(grid->get("AbsoluteCellCount", Access::Engine));
    CHECK(cells.x == 2 && cells.y == 4);
}

// UISizeConstraint clamps a size; UIAspectRatioConstraint fixes its shape;
// the AnchorPoint stays put.
void test_size_constraints() {
    Place p;
    Instance* f = frame(p.gui, px(400, 300), {{0.5f, 0}, {0, 100}}, 0.1f);  // 400 x 100
    f->set("AnchorPoint", Vector2{0.5f, 0.5f}, Access::Engine);
    Instance* sc = component(f, "UISizeConstraint");
    CHECK(std::isinf(std::get<Vector2>(sc->get("MaxSize", Access::Engine)).x));
    sc->set("MaxSize", Vector2{300, 1000}, Access::Engine);
    sc->set("MinSize", Vector2{0, 150}, Access::Engine);
    CHECK(same(quad_of(build_gui(*p.starter, kScreen), 0.1f)->rect, {250, 225, 300, 150}));

    sc->set_parent(nullptr);
    Instance* ar = component(f, "UIAspectRatioConstraint");
    ar->set("AspectRatio", 2.0, Access::Engine);
    // FitWithinMaxSize: 400 x 100 is too wide for 2:1, so the width shrinks.
    CHECK(same(quad_of(build_gui(*p.starter, kScreen), 0.1f)->rect, {300, 250, 200, 100}));
    ar->set("AspectType", en("AspectType", 1), Access::Engine);  // ScaleWithParentSize, Width dominant
    CHECK(same(quad_of(build_gui(*p.starter, kScreen), 0.1f)->rect, {200, 200, 400, 200}));
    ar->set("DominantAxis", en("DominantAxis", 1), Access::Engine);
    CHECK(same(quad_of(build_gui(*p.starter, kScreen), 0.1f)->rect, {300, 250, 200, 100}));
}

// AutomaticSize grows a box (never shrinks it) to fit its children and
// its text, around its AnchorPoint; UISizeConstraint still caps it.
void test_automatic_size() {
    Place p;
    Instance* box = frame(p.gui, px(100, 100), px(50, 20), 0.1f);
    box->set("AutomaticSize", en("AutomaticSize", 2), Access::Engine);  // Y only
    Instance* a = frame(box, px(0, 0), px(200, 30), 0.2f);
    frame(box, px(0, 0), px(40, 25), 0.3f);
    Instance* list = component(box, "UIListLayout");
    list->set("Padding", UDim{0, 5}, Access::Engine);
    auto pad = Instance::create("UIPadding", Access::Engine);
    pad->set("PaddingBottom", UDim{0, 10}, Access::Engine);
    pad->set_parent(box);
    // 30 + 5 + 25 + 10 padding; the width stays 50 (Y only).
    CHECK(same(quad_of(build_gui(*p.starter, kScreen), 0.1f)->rect, {100, 100, 50, 70}));
    box->set("AutomaticSize", en("AutomaticSize", 3), Access::Engine);
    box->set("AnchorPoint", Vector2{1, 0}, Access::Engine);  // grows to the left
    CHECK(same(quad_of(build_gui(*p.starter, kScreen), 0.1f)->rect, {-100, 100, 200, 70}));
    auto cap = Instance::create("UISizeConstraint", Access::Engine);
    cap->set("MaxSize", Vector2{150, 1000}, Access::Engine);
    cap->set_parent(box);
    CHECK(same(quad_of(build_gui(*p.starter, kScreen), 0.1f)->rect, {-50, 100, 150, 70}));
    a->set("Visible", false, Access::Engine);  // hidden children take no room
    CHECK(same(quad_of(build_gui(*p.starter, kScreen), 0.1f)->rect, {50, 100, 50, 35}));

    // A label grows to its text: wrapped at its width when only Y grows.
    TextEngine text;
    Instance* label = frame(p.gui, px(0, 300), px(60, 10), 0.4f, "TextLabel");
    label->set("TextSize", 14.0, Access::Engine);
    label->set("Text", std::string("one two three four five six"), Access::Engine);
    label->set("TextWrapped", true, Access::Engine);
    label->set("AutomaticSize", en("AutomaticSize", 2), Access::Engine);
    const Box tall = quad_of(build_gui(*p.starter, kScreen, &text), 0.4f)->rect;
    CHECK(tall.w == 60 && tall.h >= 14 * 3);
    label->set("AutomaticSize", en("AutomaticSize", 3), Access::Engine);
    const Box wide = quad_of(build_gui(*p.starter, kScreen, &text), 0.4f)->rect;
    CHECK(wide.w > 100 && wide.h == 14);
}

// AutomaticCanvasSize grows a ScrollingFrame's canvas to its children,
// so it scrolls as far as they go.
void test_automatic_canvas() {
    Place p;
    Instance* sf = frame(p.gui, px(0, 0), px(200, 100), 0.1f, "ScrollingFrame");
    sf->set("CanvasSize", UDim2{{0, 0}, {0, 0}}, Access::Engine);
    sf->set("AutomaticCanvasSize", en("AutomaticSize", 2), Access::Engine);
    for (int i = 0; i < 4; ++i) frame(sf, px(0, 0), px(50, 60), 0.2f);
    component(sf, "UIListLayout");
    GuiDrawList out = build_gui(*p.starter, kScreen);
    CHECK(out.objects[1].canvas.y == 240 && out.objects[1].canvas.x == 0);
    CHECK(scroll_at(out, {10, 10}, -10));
    CHECK(std::get<Vector2>(sf->get("CanvasPosition", Access::Engine)).y == 140);
}

// UITextSizeConstraint keeps scaled text within MinTextSize..MaxTextSize.
void test_text_size_constraint() {
    Place p;
    TextEngine text;
    Instance* label = frame(p.gui, px(0, 0), px(400, 200), 0.1f, "TextLabel");
    label->set("Text", std::string("Hi"), Access::Engine);
    label->set("TextScaled", true, Access::Engine);
    auto height = [&] {
        GuiDrawList out = build_gui(*p.starter, kScreen, &text);
        return out.objects[1].text_bounds.y;
    };
    CHECK(height() == 100);
    Instance* tc = component(label, "UITextSizeConstraint");
    tc->set("MaxTextSize", int64_t(30), Access::Engine);
    CHECK(height() == 30);
    label->set("Size", px(400, 5), Access::Engine);
    tc->set("MinTextSize", int64_t(12), Access::Engine);
    CHECK(height() == 12);  // too big to fit, but never below the minimum
}

// UIScale scales its object around the AnchorPoint and everything inside:
// offsets, padding, layout padding, borders and text.
void test_ui_scale() {
    Place p;
    Instance* box = frame(p.gui, px(400, 300), px(100, 50), 0.1f);
    box->set("AnchorPoint", Vector2{0.5f, 0.5f}, Access::Engine);
    box->set("BorderSizePixel", int64_t(2), Access::Engine);
    box->set("BorderColor3", Color3{0.9f, 0, 0}, Access::Engine);
    Instance* scale = component(box, "UIScale");
    scale->set("Scale", 2.0, Access::Engine);
    Instance* a = frame(box, px(0, 0), px(10, 10), 0.2f);
    a->set("Name", std::string("A"), Access::Engine);
    Instance* b = frame(box, px(0, 0), {{0.5f, 0}, {0, 10}}, 0.3f);
    b->set("Name", std::string("B"), Access::Engine);
    component(box, "UIListLayout")->set("Padding", UDim{0, 5}, Access::Engine);
    auto pad = Instance::create("UIPadding", Access::Engine);
    pad->set("PaddingLeft", UDim{0, 4}, Access::Engine);
    pad->set_parent(box);
    TextEngine text;
    GuiDrawList out = build_gui(*p.starter, kScreen, &text);
    CHECK(same(quad_of(out, 0.1f)->rect, {300, 250, 200, 100}));
    // Children in the box's own pixels (100 x 50, padding 4), times 2.
    CHECK(same(quad_of(out, 0.2f)->rect, {308, 250, 20, 20}));
    CHECK(same(quad_of(out, 0.3f)->rect, {308, 280, 96, 20}));  // 0.5 of 96, 5 px padding
    CHECK(same(quad_of(out, 0.9f)->rect, {296, 246, 208, 4}));  // the top border strip, 4 px
    CHECK(out.layouts[0].content_size.x == 96 && out.layouts[0].content_size.y == 50);
    // Text doubles too.
    Instance* label = frame(box, px(0, 0), px(40, 20), 0.4f, "TextLabel");
    label->set("TextSize", 10.0, Access::Engine);
    label->set("Text", std::string("Hi"), Access::Engine);
    out = build_gui(*p.starter, kScreen, &text);
    CHECK(out.objects.back().text_bounds.y == 20);
}

bool near3(Vector3 a, Vector3 b) {
    return std::fabs(a.x - b.x) < 1e-3f && std::fabs(a.y - b.y) < 1e-3f && std::fabs(a.z - b.z) < 1e-3f;
}

// A part at (10, 5, 0), 8 x 4 x 2 studs, not rotated, in a stand-in
// Workspace.
struct World {
    std::shared_ptr<Instance> ws = Instance::create("Folder", Access::Engine);
    Instance* part = nullptr;
    World() {
        auto p = Instance::create("Part", Access::Engine);
        CFrame cf;
        cf.pos = {10, 5, 0};
        p->set("CFrame", cf, Access::Engine);
        p->set("Size", Vector3{8, 4, 2}, Access::Engine);
        p->set_parent(ws.get());
        part = p.get();
    }
};

// A SurfaceGui covers its part's Face: FixedSize stretches CanvasSize over
// it, PixelsPerStud sizes the canvas from the face.
void test_surface_gui() {
    World w;
    Instance* sg = component(w.part, "SurfaceGui");  // Front, 800 x 600
    frame(sg, px(0, 0), px(10, 10), 0.1f);
    WorldView view;
    view.eye = {10, 5, -20};
    std::vector<WorldGui> out = build_world_gui({w.ws.get()}, view);
    CHECK(out.size() == 1 && !out[0].billboard);
    // Front faces -Z; seen from outside, canvas x runs along -X, y down.
    CHECK(near3(out[0].origin, {14, 7, -1.01f}));
    CHECK(near3(out[0].axis_x, {-8.0f / 800, 0, 0}) && near3(out[0].axis_y, {0, -4.0f / 600, 0}));
    CHECK(out[0].list.quads.size() == 1);
    sg->set("Face", en("NormalId", 1), Access::Engine);  // Top: x along +X, top towards the Front
    sg->set("SizingMode", en("SurfaceGuiSizingMode", 1), Access::Engine);
    sg->set("PixelsPerStud", 10.0, Access::Engine);
    out = build_world_gui({w.ws.get()}, view);
    CHECK(out[0].canvas.x == 80 && out[0].canvas.y == 20);
    CHECK(near3(out[0].origin, {6, 7.01f, -1}) && near3(out[0].axis_x, {0.1f, 0, 0}) &&
          near3(out[0].axis_y, {0, 0, 0.1f}));
    // An Adornee places it elsewhere; disabled draws nothing.
    sg->set_parent(w.ws.get());
    CHECK(build_world_gui({w.ws.get()}, view).empty());
    sg->set("Adornee", InstanceRef(w.part), Access::Engine);
    CHECK(build_world_gui({w.ws.get()}, view).size() == 1);
    sg->set("Enabled", false, Access::Engine);
    CHECK(build_world_gui({w.ws.get()}, view).empty());
}

// A BillboardGui's size is studs (scale, smaller far away) plus pixels
// (offset); it hangs from its part moved by StudsOffset, and hides past
// MaxDistance.
void test_billboard_gui() {
    World w;
    Instance* bb = component(w.part, "BillboardGui");
    bb->set("Size", UDim2{{2, 10}, {1, 0}}, Access::Engine);
    bb->set("StudsOffset", Vector3{0, 3, 0}, Access::Engine);
    WorldView view;
    view.eye = {10, 8, -20};  // straight in front of the anchor, 20 studs away
    view.back = {0, 0, -1};
    view.right = {-1, 0, 0};
    view.pixels_per_stud = 400;  // so one stud is 20 pixels at 20 studs
    std::vector<WorldGui> out = build_world_gui({w.ws.get()}, view);
    CHECK(out.size() == 1 && out[0].billboard);
    CHECK(near3(out[0].anchor, {10, 8, 0}));
    CHECK(std::fabs(out[0].canvas.x - 50) < 1e-3f && std::fabs(out[0].canvas.y - 20) < 1e-3f);
    CHECK(out[0].pivot.x == 25 && out[0].pivot.y == 10);
    bb->set("SizeOffset", Vector2{0.5f, 0.5f}, Access::Engine);  // right and up by half its size
    out = build_world_gui({w.ws.get()}, view);
    CHECK(out[0].pivot.x == 0 && out[0].pivot.y == 20);
    bb->set("MaxDistance", 10.0, Access::Engine);
    CHECK(build_world_gui({w.ws.get()}, view).empty());
    // On an Attachment: hangs from the attachment's world position.
    bb->set("MaxDistance", 1000.0, Access::Engine);
    Instance* att = component(w.part, "Attachment");
    CFrame at;
    at.pos = {1, 0, 0};
    att->set("CFrame", at, Access::Engine);
    bb->set_parent(att);
    out = build_world_gui({w.ws.get()}, view);
    CHECK(out.size() == 1 && near3(out[0].anchor, {11, 8, 0}));
}

int main() {
    test_image_cache();
    test_image_scale_types();
    test_utf8();
    test_measure_and_wrap();
    test_text_alignment_scaling_and_truncation();
    test_labels_in_layout();
    test_place();
    test_nesting_and_padding();
    test_visibility_and_display_order();
    test_zindex();
    test_clipping();
    test_borders();
    test_scrolling_frame();
    test_write_absolute();
    test_scroll_at();
    test_corner_and_stroke();
    test_gradient();
    test_list_layout();
    test_grid_layout();
    test_size_constraints();
    test_automatic_size();
    test_automatic_canvas();
    test_text_size_constraint();
    test_ui_scale();
    test_surface_gui();
    test_billboard_gui();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
