// Profiler panel: how long frames take and where the time goes. Reads the
// history engine/profile keeps; draws a frame-time graph (click a bar to
// inspect that frame), a timeline of the chosen frame's zones, and a table
// of zone totals.
#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>

#include "editor.hpp"
#include "engine/profile/profiler.hpp"
#include "style.hpp"

namespace goblocks::editor {

namespace {

using profile::FrameRecord;
using profile::Profiler;

// A stable colour per zone name, from a small palette of our own, so the
// same zone keeps its colour from frame to frame.
ImU32 zone_colour(const std::string& name) {
    static const ImVec4 palette[] = {
        rgb(38, 166, 154), rgb(92, 140, 220), rgb(214, 140, 72), rgb(150, 110, 210),
        rgb(96, 180, 96),  rgb(210, 96, 140), rgb(200, 180, 70), rgb(80, 170, 200),
    };
    std::size_t h = std::hash<std::string>{}(name);
    return ImGui::GetColorU32(palette[h % (sizeof palette / sizeof palette[0])]);
}

const FrameRecord* find_frame(const std::deque<FrameRecord>& frames, long long index) {
    if (frames.empty()) return nullptr;
    if (index >= 0)
        for (const auto& f : frames)
            if (static_cast<long long>(f.index) == index) return &f;
    return &frames.back();
}

}  // namespace

void Editor::draw_profiler() {
    if (!ImGui::Begin(kProfiler, &show_profiler_)) {
        ImGui::End();
        return;
    }
    Profiler& prof = Profiler::get();
    const auto& frames = prof.frames();

    // ---- summary and controls
    bool paused = prof.paused();
    if (ImGui::Checkbox("Pause", &paused)) prof.set_paused(paused);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stop recording so a frame stays put while you look at it");
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        prof.clear();
        profiler_frame_ = -1;
    }
    ImGui::SameLine();
    const profile::FrameStats stats = profile::frame_stats(frames);
    ImGui::TextColored(kTextDim, "%.1f fps   avg %.2f ms   min %.2f   max %.2f   (%zu frames)", stats.fps(),
                       stats.average_ms, stats.min_ms, stats.max_ms, stats.frames);

    // ---- frame-time graph
    const float graph_h = ImGui::GetTextLineHeight() * 5.0f;  // scales with the UI font
    const ImVec2 g0 = ImGui::GetCursorScreenPos();
    const float graph_w = std::max(ImGui::GetContentRegionAvail().x, 50.0f);
    ImGui::InvisibleButton("frame_graph", ImVec2(graph_w, graph_h));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(g0, ImVec2(g0.x + graph_w, g0.y + graph_h), ImGui::GetColorU32(kBarBg));
    // The scale never drops below 33 ms, so a steady 60 fps sits low and a
    // spike stands out instead of filling the graph.
    const double scale_ms = std::max(33.4, stats.max_ms * 1.1);
    auto y_for = [&](double ms) { return g0.y + graph_h - float(ms / scale_ms) * graph_h; };
    for (double line : {1000.0 / 60.0, 1000.0 / 30.0}) {
        const float y = y_for(line);
        dl->AddLine(ImVec2(g0.x, y), ImVec2(g0.x + graph_w, y), ImGui::GetColorU32(rgb(90, 96, 108)));
        char label[16];
        std::snprintf(label, sizeof label, "%.0f fps", 1000.0 / line);
        dl->AddText(ImVec2(g0.x + 4, y - ImGui::GetTextLineHeight()), ImGui::GetColorU32(kTextDim), label);
    }
    const FrameRecord* shown = find_frame(frames, profiler_frame_);
    if (!frames.empty()) {
        const std::size_t capacity = std::max<std::size_t>(frames.size(), 300);
        const float bar_w = graph_w / float(capacity);
        const std::size_t first_slot = capacity - frames.size();  // newest at the right edge
        int hovered = -1;
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        for (std::size_t i = 0; i < frames.size(); ++i) {
            const float x0 = g0.x + float(first_slot + i) * bar_w;
            const float x1 = x0 + std::max(bar_w - 1.0f, 1.0f);
            const FrameRecord& f = frames[i];
            const ImVec4 col = &f == shown ? kText : f.duration_ms > 1000.0 / 30.0 ? kError
                             : f.duration_ms > 1000.0 / 60.0 ? kWarn : kAccent;
            dl->AddRectFilled(ImVec2(x0, y_for(f.duration_ms)), ImVec2(x1, g0.y + graph_h), ImGui::GetColorU32(col));
            if (ImGui::IsItemHovered() && mouse.x >= x0 && mouse.x < x0 + bar_w) hovered = int(i);
        }
        if (hovered >= 0) {
            const FrameRecord& f = frames[std::size_t(hovered)];
            ImGui::SetTooltip("Frame %llu: %.2f ms\nClick to inspect", (unsigned long long)f.index, f.duration_ms);
            if (ImGui::IsItemClicked()) {
                profiler_frame_ = (long long)f.index;
                prof.set_paused(true);  // otherwise it scrolls away in five seconds
            }
        }
    }

    if (!shown) {
        ImGui::TextColored(kTextDim, "No frames recorded yet.");
        ImGui::End();
        return;
    }

    // ---- timeline of one frame
    ImGui::Text("Frame %llu  %.2f ms", (unsigned long long)shown->index, shown->duration_ms);
    if (profiler_frame_ >= 0) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Show latest")) {
            profiler_frame_ = -1;
            prof.set_paused(false);
        }
    }
    if (shown->dropped_zones) {
        ImGui::SameLine();
        ImGui::TextColored(kWarn, "%zu zones not recorded (over the per-frame limit)", shown->dropped_zones);
    }
    int max_depth = 0;
    for (const auto& z : shown->zones) max_depth = std::max(max_depth, z.depth);
    const float row_h = ImGui::GetTextLineHeight() + 4.0f;
    const float tl_h = row_h * float(max_depth + 1);
    const ImVec2 t0 = ImGui::GetCursorScreenPos();
    const float tl_w = std::max(ImGui::GetContentRegionAvail().x, 50.0f);
    ImGui::InvisibleButton("timeline", ImVec2(tl_w, tl_h));
    const bool tl_hovered = ImGui::IsItemHovered();
    dl->AddRectFilled(t0, ImVec2(t0.x + tl_w, t0.y + tl_h), ImGui::GetColorU32(kBarBg));
    const double span = std::max(shown->duration_ms, 0.001);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    for (const auto& z : shown->zones) {
        const float x0 = t0.x + float(z.start_ms / span) * tl_w;
        const float x1 = std::max(t0.x + float(z.end_ms / span) * tl_w, x0 + 1.0f);
        const float y0 = t0.y + float(z.depth) * row_h;
        const float y1 = y0 + row_h - 1.0f;
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), zone_colour(*z.name));
        const ImVec2 text = ImGui::CalcTextSize(z.name->c_str());
        if (x1 - x0 > text.x + 6.0f) {
            dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);
            dl->AddText(ImVec2(x0 + 3, y0 + 2), ImGui::GetColorU32(rgb(16, 18, 22)), z.name->c_str());
            dl->PopClipRect();
        }
        if (tl_hovered && mouse.x >= x0 && mouse.x < x1 && mouse.y >= y0 && mouse.y < y1)
            ImGui::SetTooltip("%s\n%.3f ms (from %.3f to %.3f)%s", z.name->c_str(), z.duration_ms(), z.start_ms,
                              z.end_ms, z.unclosed ? "\nNever ended: closed at the end of the frame" : "");
    }

    // ---- zone totals
    if (ImGui::BeginTable("zones", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Zone");
        ImGui::TableSetupColumn("Total ms", ImGuiTableColumnFlags_WidthFixed, 90);
        ImGui::TableSetupColumn("Count", ImGuiTableColumnFlags_WidthFixed, 60);
        ImGui::TableHeadersRow();
        for (const auto& t : profile::zone_totals(*shown)) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(t.name->c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%.3f", t.total_ms);
            ImGui::TableNextColumn();
            ImGui::Text("%d", t.count);
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

}  // namespace goblocks::editor
