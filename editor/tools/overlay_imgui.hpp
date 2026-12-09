// Draws the tools' overlay (handles, selection outlines) with Dear ImGui.
// The only tools file that knows about Dear ImGui; it is compiled into the
// editor library, not goblocks_tools.
#pragma once

#include "handles.hpp"

struct ImDrawList;

namespace goblocks::tools {

void draw_overlay(const Overlay& overlay, ImDrawList* draw_list);

}  // namespace goblocks::tools
