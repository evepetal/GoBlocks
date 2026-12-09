// Connects the Move, Scale and Rotate tools (editor/tools) to the editor:
// fills a ToolFrame from Dear ImGui input and the editor's state, applies
// what the tools ask for, and draws their overlay over the 3D view. The
// tool logic itself lives in editor/tools and knows nothing of Dear ImGui.
#include <imgui.h>

#include "editor.hpp"
#include "tools/overlay_imgui.hpp"

namespace goblocks::editor {

namespace {

tools::HandleKind handles_for(Tool t) {
    switch (t) {
        case Tool::Move: return tools::HandleKind::Move;
        case Tool::Scale: return tools::HandleKind::Scale;
        case Tool::Rotate: return tools::HandleKind::Rotate;
        // The combined Transform tool is not built yet; until then it acts
        // as Move so the button still does something useful.
        case Tool::Transform: return tools::HandleKind::Move;
        case Tool::Select: break;
    }
    return tools::HandleKind::None;
}

}  // namespace

tools::ToolResult Editor::run_tools(float width, float height, float origin_x, float origin_y, bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    tools::ToolFrame f;
    f.view = {&camera_, origin_x, origin_y, width, height};
    f.tool = handles_for(tool_);
    f.space = tool_local_ ? tools::Space::Local : tools::Space::World;
    f.snap = {snap_move_, move_step_, snap_rotate_, rotate_step_};
    f.input.pos = {io.MousePos.x, io.MousePos.y};
    f.input.hovered = hovered;
    f.input.pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    f.input.down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    f.input.released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    f.input.cancel = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    f.input.mods = {io.KeyCtrl, io.KeyShift};
    f.selection = &selection_;
    f.scene = &scene_.parts();
    f.history = history_.get();
    // The same rule as a click in the viewport: locked parts cannot be
    // grabbed, and a part inside a Model drags the Model unless Alt is held.
    f.click_target = [this, &io](const Instance* hit) -> Instance* {
        Value v = hit->get("Locked", Access::Engine);
        if (auto* b = std::get_if<bool>(&v); b && *b) return nullptr;
        Instance* target = const_cast<Instance*>(hit);
        if (!io.KeyAlt) {
            Instance* ws = service("Workspace");
            for (Instance* p = target->parent(); p && p != ws; p = p->parent())
                if (p->is_a("Model")) target = p;
        }
        return target;
    };

    tools::ToolResult r = tools_.frame(f);
    if (r.select) select(r.select, false);
    add_awake_parts(f.view, r.overlay);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(ImVec2(origin_x, origin_y), ImVec2(origin_x + width, origin_y + height), true);
    tools::draw_overlay(r.overlay, dl);
    if (!r.status.empty()) {
        // What the drag has done so far, in the view's bottom-left corner.
        const ImVec2 at(origin_x + 10, origin_y + height - ImGui::GetTextLineHeight() - 10);
        const ImVec2 sz = ImGui::CalcTextSize(r.status.c_str());
        dl->AddRectFilled(ImVec2(at.x - 6, at.y - 3), ImVec2(at.x + sz.x + 6, at.y + sz.y + 3), IM_COL32(20, 22, 28, 200), 4);
        dl->AddText(at, IM_COL32(255, 255, 255, 235), r.status.c_str());
    }
    dl->PopClipRect();
    return r;
}

}  // namespace goblocks::editor
