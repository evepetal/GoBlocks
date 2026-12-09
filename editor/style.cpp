// The GoBlocks theme. Colours live in style.hpp.
#include "style.hpp"

#include <algorithm>
#include <cctype>
#include <string>

namespace goblocks::editor {

bool contains_ci(std::string_view hay, const char* needle) {
    if (!*needle) return true;
    std::string h(hay), n(needle);
    auto lower = [](unsigned char c) { return char(std::tolower(c)); };
    std::transform(h.begin(), h.end(), h.begin(), lower);
    std::transform(n.begin(), n.end(), n.begin(), lower);
    return h.find(n) != std::string::npos;
}

void apply_theme(float scale) {
    ImGuiStyle& s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 0;
    s.FrameRounding = 4;
    s.TabRounding = 4;
    s.GrabRounding = 4;
    s.PopupRounding = 6;
    s.WindowBorderSize = 1;
    s.FramePadding = ImVec2(6, 4);
    s.ItemSpacing = ImVec2(8, 5);
    s.WindowPadding = ImVec2(8, 8);
    s.IndentSpacing = 14;
    s.FontSizeBase = 15.0f;
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kTextDim;
    c[ImGuiCol_WindowBg] = rgb(30, 33, 39);
    c[ImGuiCol_ChildBg] = rgb(30, 33, 39);
    c[ImGuiCol_PopupBg] = rgb(36, 40, 47);
    c[ImGuiCol_Border] = rgb(52, 57, 66);
    c[ImGuiCol_FrameBg] = rgb(42, 46, 54);
    c[ImGuiCol_FrameBgHovered] = rgb(52, 57, 66);
    c[ImGuiCol_FrameBgActive] = rgb(60, 66, 76);
    c[ImGuiCol_TitleBg] = rgb(24, 26, 31);
    c[ImGuiCol_TitleBgActive] = rgb(24, 26, 31);
    c[ImGuiCol_MenuBarBg] = rgb(22, 24, 28);
    c[ImGuiCol_Header] = rgb(38, 166, 154, 0.35f);
    c[ImGuiCol_HeaderHovered] = rgb(38, 166, 154, 0.25f);
    c[ImGuiCol_HeaderActive] = rgb(38, 166, 154, 0.50f);
    c[ImGuiCol_Button] = rgb(42, 46, 54);
    c[ImGuiCol_ButtonHovered] = rgb(56, 62, 72);
    c[ImGuiCol_ButtonActive] = kAccent;
    c[ImGuiCol_CheckMark] = kAccentHover;
    c[ImGuiCol_SliderGrab] = kAccent;
    c[ImGuiCol_SliderGrabActive] = kAccentHover;
    c[ImGuiCol_Tab] = rgb(30, 33, 39);
    c[ImGuiCol_TabHovered] = rgb(56, 62, 72);
    c[ImGuiCol_TabSelected] = rgb(42, 46, 54);
    c[ImGuiCol_TabSelectedOverline] = kAccent;
    c[ImGuiCol_TabDimmed] = rgb(26, 28, 33);
    c[ImGuiCol_TabDimmedSelected] = rgb(36, 40, 47);
    c[ImGuiCol_DockingPreview] = rgb(38, 166, 154, 0.6f);
    c[ImGuiCol_SeparatorHovered] = kAccent;
    c[ImGuiCol_SeparatorActive] = kAccentHover;
    c[ImGuiCol_ResizeGrip] = rgb(0, 0, 0, 0);
    c[ImGuiCol_NavCursor] = kAccent;
    s.ScaleAllSizes(scale);
    s.FontScaleDpi = scale;
}

}  // namespace goblocks::editor
