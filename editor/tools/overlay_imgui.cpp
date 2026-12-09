// See overlay_imgui.hpp.
#include "overlay_imgui.hpp"

#include <imgui.h>

namespace goblocks::tools {

namespace {
ImVec2 im(Vec2 v) { return ImVec2(v.x, v.y); }
}  // namespace

void draw_overlay(const Overlay& overlay, ImDrawList* dl) {
    // Outlines first, so handles sit on top of them.
    for (const Overlay::Line& l : overlay.lines) dl->AddLine(im(l.a), im(l.b), l.color, l.thickness);
    for (const Overlay::Triangle& t : overlay.triangles) dl->AddTriangleFilled(im(t.a), im(t.b), im(t.c), t.color);
    for (const Overlay::Circle& c : overlay.circles) {
        if (c.filled) dl->AddCircleFilled(im(c.centre), c.radius, c.color);
        else dl->AddCircle(im(c.centre), c.radius, c.color, 0, 1.5f);
    }
}

}  // namespace goblocks::tools
