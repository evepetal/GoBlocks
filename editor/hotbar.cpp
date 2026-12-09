// The hotbar in Play (docs/design/0017-tools-and-hotbar.md, section 4):
// nine slots along the bottom of the view showing the player's tools. The
// number keys and a click on a slot equip or put away; a left click in the
// view activates the held tool.
//
// The server owns the player and its tools, so equipping happens in the
// server world and reaches the client by replication. Activated and
// Deactivated fire in both worlds, as a click does in the reference engine.
// shortcut: the bar is drawn by the editor with ImGui, not as a ScreenGui,
// and shows names, not TextureId images; move it to engine/gui when that
// module can draw images.
#include "editor.hpp"

#include <imgui.h>

#include <string>

namespace goblocks::editor {

namespace {

constexpr float kSlot = 56;  // slot side, in ImGui units
constexpr float kGap = 6;

}  // namespace

bool Editor::play_hotbar(float width, float height, float origin_x, float origin_y, bool hovered, bool focused) {
    if (show_server_) return false;  // the bar belongs to the player's own view
    Instance* local = client_player_.lock().get();
    Instance* player = local ? replicator_->server_twin(*local) : nullptr;
    if (!player) return false;
    hotbar_.update(*player);
    const std::vector<Instance*> tools = hotbar_.tools();

    const Value character_ref = player->get("Character", Access::Engine);
    Instance* character = std::get<InstanceRef>(character_ref).get();
    Instance* held = character ? backpack::equipped_tool(*character) : nullptr;

    // The click in the world: pressing activates the held tool in both
    // worlds, releasing deactivates the one that was activated.
    auto both_worlds = [this](Instance& tool, bool down) {
        Instance* twin = replicator_->client_twin(tool);
        if (down) {
            server_tools_->activate(tool);
            if (twin) client_tools_->activate(*twin);
        } else {
            server_tools_->deactivate(tool);
            if (twin) client_tools_->deactivate(*twin);
        }
    };

    // The bar sits centred along the bottom edge.
    const float bar_w = tools.size() * kSlot + (tools.size() > 0 ? (tools.size() - 1) * kGap : 0);
    const ImVec2 bar_min(origin_x + (width - bar_w) / 2, origin_y + height - kSlot - 12);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    bool over_bar = false;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (size_t i = 0; i < tools.size(); ++i) {
        const ImVec2 a(bar_min.x + i * (kSlot + kGap), bar_min.y), b(a.x + kSlot, a.y + kSlot);
        const bool over = hovered && mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y;
        over_bar |= over;
        dl->AddRectFilled(a, b, over ? IM_COL32(60, 64, 72, 210) : IM_COL32(30, 32, 38, 180), 6);
        if (tools[i] == held) dl->AddRect(a, b, IM_COL32(255, 255, 255, 240), 6, 2.5f);
        dl->AddText(ImVec2(a.x + 5, a.y + 3), IM_COL32(200, 204, 212, 255), std::to_string(i + 1).c_str());

        // The name, centred and cut to fit the slot.
        std::string name = std::get<std::string>(tools[i]->get("Name", Access::Engine));
        while (name.size() > 1 && ImGui::CalcTextSize(name.c_str()).x > kSlot - 6) name.pop_back();
        const ImVec2 text = ImGui::CalcTextSize(name.c_str());
        dl->AddText(ImVec2(a.x + (kSlot - text.x) / 2, a.y + (kSlot - text.y) / 2 + 4), IM_COL32(255, 255, 255, 255),
                    name.c_str());

        if (over) {
            const std::string tip = std::get<std::string>(tools[i]->get("ToolTip", Access::Engine));
            if (!tip.empty()) ImGui::SetTooltip("%s", tip.c_str());
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) hotbar_.press(*player, i);
        }
    }

    // Number keys 1 to 9, while the view has the keyboard. Scripts see the
    // keys too (play_input.cpp), as in the reference engine.
    if (focused && !ImGui::GetIO().WantTextInput)
        for (size_t i = 0; i < backpack::Hotbar::kSlots; ++i)
            if (ImGui::IsKeyPressed(ImGuiKey(ImGuiKey_1 + i), false)) hotbar_.press(*player, i);

    if (hovered && !over_bar && held && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !std::get<bool>(held->get("ManualActivationOnly", Access::Engine))) {
        both_worlds(*held, true);
        activated_tool_ = held->weak_from_this();
    }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        if (auto tool = activated_tool_.lock()) {
            both_worlds(*tool, false);
            activated_tool_.reset();
        }
    return over_bar;
}

}  // namespace goblocks::editor
