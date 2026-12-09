// Viewport panel. A 2D placeholder until the 3D renderer lands in M1.
#include "editor.hpp"

#include <imgui.h>

#include <cstdio>
#include <vector>

#include "style.hpp"

namespace goblocks::editor {

void Editor::draw_viewport() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (ImGui::Begin(kViewport, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse)) {
        // Placeholder until the 3D renderer lands in M1: a sky and a stud
        // grid in perspective, drawn in 2D.
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::GetContentRegionAvail();
        const ImVec2 b(a.x + size.x, a.y + size.y);
        const float horizon = a.y + size.y * 0.36f;
        dl->AddRectFilledMultiColor(a, ImVec2(b.x, horizon), IM_COL32(110, 170, 225, 255), IM_COL32(110, 170, 225, 255),
                                    IM_COL32(196, 222, 240, 255), IM_COL32(196, 222, 240, 255));
        dl->AddRectFilledMultiColor(ImVec2(a.x, horizon), b, IM_COL32(120, 126, 140, 255), IM_COL32(120, 126, 140, 255),
                                    IM_COL32(78, 84, 98, 255), IM_COL32(78, 84, 98, 255));
        const float cx = a.x + size.x / 2;
        const ImU32 grid = IM_COL32(60, 64, 76, 160);
        for (int i = -40; i <= 40; ++i) {  // lines running away from the camera
            const float x_far = cx + i * size.x * 0.012f, x_near = cx + i * size.x * 0.12f;
            dl->AddLine(ImVec2(x_far, horizon), ImVec2(x_near, b.y), grid);
        }
        for (int j = 1; j < 40; ++j) {  // lines across, closer together near the horizon
            const float y = horizon + (b.y - horizon) * (1.0f / (1.0f + (40 - j) * 0.25f));
            dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), grid);
        }
        int parts = 0;
        std::vector<Instance*> stack{service("Workspace")};
        while (!stack.empty()) {
            Instance* i = stack.back();
            stack.pop_back();
            parts += i->is_a("BasePart");
            for (auto& c : i->children()) stack.push_back(c.get());
        }
        char note[160];
        std::snprintf(note, sizeof note, "3D view arrives in M1  |  Workspace has %d part%s", parts, parts == 1 ? "" : "s");
        dl->AddText(ImVec2(a.x + 12, b.y - ImGui::GetTextLineHeight() - 10), IM_COL32(255, 255, 255, 220), note);
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

}  // namespace goblocks::editor
