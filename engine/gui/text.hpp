// Text for the on-screen interface: measuring, wrapping and placing the
// Text of TextLabels, TextButtons and TextBoxes, and the glyph atlas the
// renderer draws the letters from.
//
// One built-in font, Source Sans 3 Regular (cmake/GuiDependencies.cmake), drawn with
// stb_truetype. Font and FontFace are not read yet: every object uses it.
// Rules: docs/design/0025-gui-objects.md, step 2.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "gui_layout.hpp"

namespace goblocks::gui {

// The glyphs drawn so far, packed in one square 8-bit coverage image
// (0 = empty, 255 = fully inside a letter). The renderer uploads it again
// whenever version changes.
struct GlyphAtlas {
    static constexpr int kSize = 1024;  // pixels per side
    std::vector<uint8_t> pixels = std::vector<uint8_t>(size_t(kSize) * kSize, 0);
    uint64_t version = 1;
};

// How to show one piece of text: the Text* properties of one object.
struct TextStyle {
    std::string text;
    float size = 14;          // TextSize, GUI pixels per line
    Color3 color{0.11f, 0.16f, 0.21f};
    float transparency = 0;   // TextTransparency
    int32_t x_align = 2;      // Enum.TextXAlignment: 0 Left, 1 Right, 2 Center
    int32_t y_align = 1;      // Enum.TextYAlignment: 0 Top, 1 Center, 2 Bottom
    bool wrapped = false;     // TextWrapped
    bool scaled = false;      // TextScaled: the largest size (up to max_scaled) that fits the box
    float min_scaled = 1;     // TextScaled stays within these (UITextSizeConstraint)
    float max_scaled = 100;
    int32_t truncate = 0;     // Enum.TextTruncate: 0 None, else cut with an ellipsis
    float line_height = 1;    // LineHeight, a multiple of the size
};

// What draw laid out: the size of the text as drawn (TextBounds), and
// whether all of it fits the box before any truncation (TextFits).
struct TextFit {
    Vector2 bounds;
    bool fits = true;
};

class TextEngine {
public:
    TextEngine();
    TextEngine(const TextEngine&) = delete;
    TextEngine& operator=(const TextEngine&) = delete;

    // Output pixels per GUI pixel, so letters are rasterised sharp on
    // high-density screens. Set before each frame.
    void set_raster_scale(float scale);

    // Call once per frame before drawing. Empties the atlas if the last
    // frame ran out of room, so this frame can fill it afresh.
    void begin_frame();

    // The size the text takes, in GUI pixels: the widest line, and the
    // height of all its lines. A width above 0 wraps it at that width.
    Vector2 measure(std::string_view text, float size, float line_height = 1, float wrap_width = 0);

    // Lays the text out inside box (aligned, wrapped, scaled, truncated as
    // the style says) and adds one textured quad per letter to out, each
    // clipped by clip.
    TextFit draw(const TextStyle& style, const Box& box, const Box& clip, GuiDrawList& out);

    const GlyphAtlas& atlas() const { return atlas_; }

private:
    struct Glyph {
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;  // in the atlas, 0..1
        int x = 0, y = 0, w = 0, h = 0;        // bitmap offset from the pen and size, output pixels
        bool placed = false;                    // false: no room this frame, or nothing to draw (space)
    };
    struct Line {
        std::u32string text;
        float width = 0;
    };

    float advance(char32_t c, char32_t next, float size) const;
    float width_of(const std::u32string& text, float size) const;
    std::vector<Line> break_lines(const std::u32string& text, float size, float wrap_width) const;
    void truncate(std::vector<Line>& lines, float size, float line_height, const Box& box) const;
    const Glyph& glyph(char32_t c, int pixel_size);

    std::vector<unsigned char> font_info_;  // stbtt_fontinfo, kept opaque so the header needs no stb
    float raster_scale_ = 1;
    GlyphAtlas atlas_;
    // Shelf packing: glyphs fill rows left to right; a row is as tall as its
    // tallest glyph.
    int shelf_x_ = 0, shelf_y_ = 0, shelf_h_ = 0;
    bool full_ = false;
    std::unordered_map<uint64_t, Glyph> glyphs_;  // by codepoint and pixel size
};

// The Unicode code points of UTF-8 text. Bytes that are not valid UTF-8
// become U+FFFD, so broken text still shows something.
std::u32string decode_utf8(std::string_view text);

}  // namespace goblocks::gui
