// Laying out and rasterising interface text. See text.hpp.
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

// stb_truetype is compiled here and nowhere else.
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>

namespace goblocks::gui {

// The built-in font, byte for byte (gui_font_data.cpp, made by cmake/GuiDependencies.cmake).
extern const unsigned char kFontData[];
extern const size_t kFontSize;

namespace {

constexpr char32_t kEllipsis = U'…';
constexpr float kMaxScaledSize = 100;  // TextScaled never goes above this

const stbtt_fontinfo& info(const std::vector<unsigned char>& storage) {
    return *reinterpret_cast<const stbtt_fontinfo*>(storage.data());
}

}  // namespace

std::u32string decode_utf8(std::string_view s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        // The lead byte says how many continuation bytes follow.
        int extra;
        char32_t cp;
        if (c < 0x80) {
            extra = 0, cp = c;
        } else if ((c >> 5) == 0x6) {
            extra = 1, cp = c & 0x1F;
        } else if ((c >> 4) == 0xE) {
            extra = 2, cp = c & 0x0F;
        } else if ((c >> 3) == 0x1E) {
            extra = 3, cp = c & 0x07;
        } else {  // a stray continuation byte or an invalid lead
            out.push_back(U'\uFFFD');
            ++i;
            continue;
        }
        bool ok = i + size_t(extra) < s.size();  // not cut short by the end of the text
        for (int k = 1; ok && k <= extra; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + size_t(k)]);
            ok = (cc >> 6) == 0x2;
            cp = (cp << 6) | (cc & 0x3F);
        }
        out.push_back(ok ? cp : U'\uFFFD');
        i += ok ? size_t(extra) + 1 : 1;
    }
    return out;
}

TextEngine::TextEngine() : font_info_(sizeof(stbtt_fontinfo)) {
    auto* fi = reinterpret_cast<stbtt_fontinfo*>(font_info_.data());
    stbtt_InitFont(fi, kFontData, stbtt_GetFontOffsetForIndex(kFontData, 0));
    (void)kFontSize;  // the font is trusted build data; stb_truetype reads offsets from it
}

void TextEngine::set_raster_scale(float scale) { raster_scale_ = scale > 0 ? scale : 1; }

void TextEngine::begin_frame() {
    if (!full_) return;
    // shortcut: a full atlas is emptied and refilled next frame (letters that
    // did not fit are missing for one frame); a second page would avoid that
    // if interfaces with many text sizes show it.
    std::fill(atlas_.pixels.begin(), atlas_.pixels.end(), 0);
    ++atlas_.version;
    glyphs_.clear();
    shelf_x_ = shelf_y_ = shelf_h_ = 0;
    full_ = false;
}

float TextEngine::advance(char32_t c, char32_t next, float size) const {
    const stbtt_fontinfo& fi = info(font_info_);
    const float scale = stbtt_ScaleForPixelHeight(&fi, size);
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&fi, int(c), &adv, &lsb);
    const int kern = next ? stbtt_GetCodepointKernAdvance(&fi, int(c), int(next)) : 0;
    return float(adv + kern) * scale;
}

float TextEngine::width_of(const std::u32string& text, float size) const {
    float w = 0;
    for (size_t i = 0; i < text.size(); ++i) w += advance(text[i], i + 1 < text.size() ? text[i + 1] : 0, size);
    return w;
}

// Splits at new lines, then (with a wrap width) greedily at spaces: a line
// takes words while they fit. A word wider than the box gets a line of its
// own and sticks out, as it does in Roblox.
std::vector<TextEngine::Line> TextEngine::break_lines(const std::u32string& text, float size,
                                                      float wrap_width) const {
    std::vector<Line> lines;
    size_t start = 0;
    while (true) {
        const size_t end = text.find(U'\n', start);
        const std::u32string para = text.substr(start, end == std::u32string::npos ? std::u32string::npos : end - start);
        if (wrap_width <= 0) {
            lines.push_back({para, width_of(para, size)});
        } else {
            std::u32string line;
            size_t i = 0;
            while (i <= para.size()) {
                const size_t space = std::min(para.find(U' ', i), para.size());
                const std::u32string word = para.substr(i, space - i);
                const std::u32string tried = line.empty() ? word : line + U' ' + word;
                if (!line.empty() && width_of(tried, size) > wrap_width) {
                    lines.push_back({line, width_of(line, size)});
                    line = word;
                } else {
                    line = tried;
                }
                i = space + 1;
            }
            lines.push_back({line, width_of(line, size)});
        }
        if (end == std::u32string::npos) break;
        start = end + 1;
    }
    return lines;
}

// TextTruncate: lines that do not fit below the box are dropped, and the
// last line kept, or any line wider than the box, ends in an ellipsis.
// shortcut: SplitWord is treated like AtEnd (both cut mid-word here).
void TextEngine::truncate(std::vector<Line>& lines, float size, float line_height, const Box& box) const {
    const float pitch = size * line_height;
    size_t fit = lines.size();
    while (fit > 1 && (float(fit) - 1) * pitch + size > box.h) --fit;
    const bool dropped = fit < lines.size();
    lines.resize(fit);
    for (size_t i = 0; i < lines.size(); ++i) {
        Line& l = lines[i];
        const bool last_cut = dropped && i + 1 == lines.size();
        if (l.width <= box.w && !last_cut) continue;
        while (!l.text.empty() && width_of(l.text + kEllipsis, size) > box.w) l.text.pop_back();
        l.text += kEllipsis;
        l.width = width_of(l.text, size);
    }
}

const TextEngine::Glyph& TextEngine::glyph(char32_t c, int pixel_size) {
    const uint64_t key = (uint64_t(c) << 16) | uint64_t(pixel_size & 0xFFFF);
    auto it = glyphs_.find(key);
    if (it != glyphs_.end()) return it->second;
    Glyph g;
    const stbtt_fontinfo& fi = info(font_info_);
    const float scale = stbtt_ScaleForPixelHeight(&fi, float(pixel_size));
    int x0, y0, x1, y1;
    stbtt_GetCodepointBitmapBox(&fi, int(c), scale, scale, &x0, &y0, &x1, &y1);
    g.x = x0;
    g.y = y0;
    g.w = x1 - x0;
    g.h = y1 - y0;
    if (g.w > 0 && g.h > 0) {
        // One pixel of space round each glyph, so linear filtering never
        // picks up a neighbour.
        if (shelf_x_ + g.w + 1 > GlyphAtlas::kSize) {
            shelf_x_ = 0;
            shelf_y_ += shelf_h_ + 1;
            shelf_h_ = 0;
        }
        if (shelf_y_ + g.h + 1 > GlyphAtlas::kSize || g.w + 1 > GlyphAtlas::kSize) {
            full_ = true;  // not cached: tried again after the atlas is emptied
            static const Glyph none;
            return none;
        }
        unsigned char* dst = atlas_.pixels.data() + size_t(shelf_y_) * GlyphAtlas::kSize + size_t(shelf_x_);
        stbtt_MakeCodepointBitmap(&fi, dst, g.w, g.h, GlyphAtlas::kSize, scale, scale, int(c));
        const float inv = 1.0f / GlyphAtlas::kSize;
        g.u0 = float(shelf_x_) * inv;
        g.v0 = float(shelf_y_) * inv;
        g.u1 = float(shelf_x_ + g.w) * inv;
        g.v1 = float(shelf_y_ + g.h) * inv;
        g.placed = true;
        shelf_x_ += g.w + 1;
        shelf_h_ = std::max(shelf_h_, g.h);
        ++atlas_.version;
    }
    return glyphs_.emplace(key, g).first->second;
}

Vector2 TextEngine::measure(std::string_view text, float size, float line_height, float wrap_width) {
    const std::vector<Line> lines = break_lines(decode_utf8(text), size, wrap_width);
    float w = 0;
    for (const Line& l : lines) w = std::max(w, l.width);
    const float h = lines.empty() ? 0 : (float(lines.size()) - 1) * size * line_height + size;
    return {w, h};
}

TextFit TextEngine::draw(const TextStyle& style, const Box& box, const Box& clip, GuiDrawList& out) {
    const float opacity = 1 - std::clamp(style.transparency, 0.0f, 1.0f);
    if (style.text.empty()) return {};
    const std::u32string text = decode_utf8(style.text);
    const float wrap = style.wrapped ? box.w : 0;
    float size = std::max(1.0f, style.size);
    if (style.scaled) {
        // The largest whole size whose lines fit the box both ways, within
        // min_scaled..max_scaled.
        const float lo = std::clamp(style.min_scaled, 1.0f, kMaxScaledSize * 10);
        size = lo;
        // max_scaled may pass kMaxScaledSize under a UIScale; the cap keeps
        // this search short.
        for (float s = std::clamp(std::floor(style.max_scaled), lo, kMaxScaledSize * 10); s > lo; s -= 1) {
            const std::vector<Line> lines = break_lines(text, s, wrap);
            float w = 0;
            for (const Line& l : lines) w = std::max(w, l.width);
            if (w <= box.w && (float(lines.size()) - 1) * s * style.line_height + s <= box.h) {
                size = s;
                break;
            }
        }
    }
    std::vector<Line> lines = break_lines(text, size, wrap);
    // Half a pixel of slack: widths are sums of fractional advances.
    auto widest = [&] {
        float w = 0;
        for (const Line& l : lines) w = std::max(w, l.width);
        return w;
    };
    TextFit fit;
    fit.fits = widest() <= box.w + 0.5f &&
               (float(lines.size()) - 1) * size * style.line_height + size <= box.h + 0.5f;
    if (style.truncate != 0) truncate(lines, size, style.line_height, box);

    const stbtt_fontinfo& fi = info(font_info_);
    int ascent, descent, gap;
    stbtt_GetFontVMetrics(&fi, &ascent, &descent, &gap);
    const float ascent_px = float(ascent) * stbtt_ScaleForPixelHeight(&fi, size);
    const float pitch = size * style.line_height;
    const float block = (float(lines.size()) - 1) * pitch + size;
    fit.bounds = {widest(), block};
    if (opacity <= 0) return fit;  // invisible text still has a size
    float top = style.y_align == 0 ? box.y : style.y_align == 2 ? box.bottom() - block : box.y + (box.h - block) / 2;
    // Rasterise at output pixels so letters stay sharp; place in GUI pixels.
    const int pixel_size = std::max(1, int(std::lround(size * raster_scale_)));
    const float to_gui = size / float(pixel_size);
    for (const Line& line : lines) {
        float x = style.x_align == 0 ? box.x : style.x_align == 1 ? box.right() - line.width
                                                                  : box.x + (box.w - line.width) / 2;
        const float baseline = std::round((top + ascent_px) * raster_scale_) / raster_scale_;
        for (size_t i = 0; i < line.text.size(); ++i) {
            const char32_t c = line.text[i];
            const Glyph& g = glyph(c, pixel_size);
            if (g.placed) {
                // Snap the letter to whole output pixels so it is not blurred.
                const float gx = std::round(x * raster_scale_) / raster_scale_;
                GuiQuad q;
                q.rect = {gx + float(g.x) * to_gui, baseline + float(g.y) * to_gui, float(g.w) * to_gui,
                          float(g.h) * to_gui};
                q.r = style.color.r;
                q.g = style.color.g;
                q.b = style.color.b;
                q.a = opacity;
                q.clip = clip;
                q.textured = true;
                q.u0 = g.u0;
                q.v0 = g.v0;
                q.u1 = g.u1;
                q.v1 = g.v1;
                if (intersect(q.rect, clip).w > 0) out.quads.push_back(q);
            }
            x += advance(c, i + 1 < line.text.size() ? line.text[i + 1] : 0, size);
        }
        top += pitch;
    }
    return fit;
}

}  // namespace goblocks::gui
