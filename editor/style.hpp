// The GoBlocks look: colours, panel names and small UI helpers shared by
// every panel. Change the palette here and the whole editor follows.
#pragma once

#include <imgui.h>

#include <string_view>

namespace goblocks::editor {

// Window titles double as Dear ImGui ids, so the default layout and the
// saved layout.ini refer to panels by these names.
inline constexpr const char* kExplorer = "Explorer";
inline constexpr const char* kProperties = "Properties";
inline constexpr const char* kToolbox = "Toolbox";
inline constexpr const char* kOutput = "Output";
inline constexpr const char* kProfiler = "Profiler";
inline constexpr const char* kSettings = "Settings";
inline constexpr const char* kViewport = "Place1";
// View menu toggles that are not panels.
inline constexpr const char* kAwakeParts = "Awake Parts";

// Palette: deep slate panels with a teal accent (original to GoBlocks).
inline ImVec4 rgb(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.f, g / 255.f, b / 255.f, a); }
inline const ImVec4 kAccent = rgb(38, 166, 154);
inline const ImVec4 kAccentHover = rgb(56, 190, 176);
inline const ImVec4 kText = rgb(226, 230, 236);
inline const ImVec4 kTextDim = rgb(140, 148, 160);
inline const ImVec4 kWarn = rgb(240, 190, 80);
inline const ImVec4 kError = rgb(240, 100, 96);
inline const ImVec4 kBarBg = rgb(22, 24, 28);  // ribbon, command bar, status bar

// Applies the palette, spacing and DPI scale to the current ImGui context.
void apply_theme(float scale);

// Case-insensitive "does hay contain needle"; an empty needle matches all.
bool contains_ci(std::string_view hay, const char* needle);

}  // namespace goblocks::editor
