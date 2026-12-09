// Avatar Settings window: which character this place spawns in Play. The
// choice is StarterPlayer.CharacterRig (Blocky, Jointed or Custom); a custom
// rig is the Model named StarterCharacter inside StarterPlayer. The spawn
// code reads both; this window only edits them (docs/design/0016-avatar-settings.md).
#include <imgui.h>

#include <string>
#include <vector>

#include "editor.hpp"
#include "style.hpp"

namespace goblocks::editor {

namespace {

// What a model still needs before it can be the player's character: a
// Humanoid, a HumanoidRootPart and at least one Motor6D joint. Empty means
// it is usable.
std::vector<std::string> rig_problems(const Instance& model) {
    bool humanoid = false, root = false, joint = false;
    std::vector<const Instance*> todo{&model};
    while (!todo.empty()) {
        const Instance* i = todo.back();
        todo.pop_back();
        humanoid |= i->is_a("Humanoid");
        root |= i->name() == "HumanoidRootPart" && i->is_a("BasePart");
        joint |= i->is_a("Motor6D");
        for (const auto& c : i->children()) todo.push_back(c.get());
    }
    std::vector<std::string> out;
    if (!humanoid) out.push_back("It has no Humanoid.");
    if (!root) out.push_back("It has no part named HumanoidRootPart.");
    if (!joint) out.push_back("It has no Motor6D joints.");
    return out;
}

}  // namespace

// The model a custom rig would spawn, or nullptr.
Instance* Editor::starter_character() const {
    Instance* sp = service("StarterPlayer");
    Instance* m = sp ? sp->find_first_child("StarterCharacter") : nullptr;
    return m && m->is_a("Model") ? m : nullptr;
}

bool Editor::use_selection_as_character() {
    Instance* sp = service("StarterPlayer");
    Instance* model = selection_.size() == 1 && selection_.front()->is_a("Model") ? selection_.front() : nullptr;
    if (!sp || !model) {
        log(LogLine::Warning, "Select one Model to use as the player character.");
        return false;
    }
    if (model->parent() == sp && model->name() == "StarterCharacter") return true;  // already it
    auto copy = model->clone(Access::Engine);
    copy->set("Name", std::string("StarterCharacter"), Access::Engine);
    // A custom rig replaces the one already there.
    if (Instance* old = starter_character()) old->set_parent(nullptr);
    copy->set_parent(sp);
    sp->set("CharacterRig", EnumValue{"CharacterRig", 2}, Access::Engine);
    select(copy.get(), false);
    log(LogLine::Info, "Copied " + model->name() + " into StarterPlayer as StarterCharacter.");
    checkpoint("Set Player Character");
    return true;
}

void Editor::draw_avatar_settings() {
    if (!show_avatar_) return;
    ImGui::SetNextWindowSize(ImVec2(420, 300), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Avatar Settings", &show_avatar_)) {
        ImGui::End();
        return;
    }
    Instance* sp = service("StarterPlayer");
    if (!sp) {
        ImGui::TextUnformatted("This place has no StarterPlayer.");
        ImGui::End();
        return;
    }
    ImGui::TextWrapped("The character this place spawns when you press Play.");
    ImGui::Separator();

    int rig = static_cast<int>(std::get<EnumValue>(sp->get("CharacterRig", Access::Engine)).value);
    int picked = rig;
    ImGui::RadioButton("Blocky: classic blocks", &picked, 0);
    ImGui::RadioButton("Jointed: bending limbs", &picked, 1);
    ImGui::RadioButton("Custom rig", &picked, 2);
    if (picked != rig) {
        sp->set("CharacterRig", EnumValue{"CharacterRig", picked}, Access::Engine);
        checkpoint("Set Player Character");
    }

    ImGui::Separator();
    Instance* custom = starter_character();
    if (custom) {
        ImGui::Text("Custom rig: %s (StarterPlayer.StarterCharacter)", custom->name().c_str());
        const auto problems = rig_problems(*custom);
        if (problems.empty()) ImGui::TextColored(kTextDim, "It has a Humanoid, a HumanoidRootPart and joints.");
        for (const std::string& p : problems) ImGui::TextColored(kWarn, "%s", p.c_str());
    } else {
        ImGui::TextColored(kTextDim, "No custom rig yet. A Model named StarterCharacter in StarterPlayer is used.");
    }
    if (picked == 2 && custom && !rig_problems(*custom).empty())
        ImGui::TextWrapped("Play will use the Jointed rig until the custom rig has what it needs.");
    if (picked == 2 && !custom) ImGui::TextWrapped("Play will use the Jointed rig until there is a custom rig.");

    const bool one_model = selection_.size() == 1 && selection_.front()->is_a("Model");
    ImGui::BeginDisabled(!one_model);
    if (ImGui::Button("Use selected Model as custom rig")) use_selection_as_character();
    ImGui::EndDisabled();
    ImGui::End();
}

}  // namespace goblocks::editor
