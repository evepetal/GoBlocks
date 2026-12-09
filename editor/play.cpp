// Play mode: Play, Pause and Stop. Play runs a throwaway copy of the place,
// as Studio does, so whatever physics (and later scripts) do to it is gone
// on Stop and the place being edited is never touched. Only unanchored
// parts move while playing; nothing simulates while editing.
#include "editor.hpp"

#include <algorithm>

namespace goblocks::editor {

void Editor::start_play() {
    if (playing()) {  // Play while paused resumes
        if (play_paused_) log(LogLine::Info, "Resumed.");
        play_paused_ = false;
        return;
    }
    tools_.cancel();             // a drag in progress belongs to the edit place
    checkpoint(pending_step_);   // so is any half-finished edit
    selection_.clear();          // selected instances are in the edit place

    // Instance::clone points references inside the copy (welds, the current
    // camera, PrimaryPart) at the copies, so the copy stands on its own.
    std::shared_ptr<Instance> copy = game_->clone(Access::Engine);
    std::shared_ptr<Instance> workspace;
    for (const auto& child : copy->children())
        if (child->is_a("Workspace")) workspace = child;
    if (!workspace) {
        log(LogLine::Error, "Cannot play: the place has no Workspace.");
        return;
    }
    edit_game_ = game_;
    game_ = copy;
    // History watches the edit place, which nothing changes while playing;
    // disabled anyway so nothing during play can land in the undo list.
    history_->set_enabled(false);

    physics_ = std::make_unique<physics::PhysicsWorld>(workspace);
    physics_->messages().connect([this](const std::string& text) { log(LogLine::Warning, text); });
    physics_->set_running(true);
    play_paused_ = false;
    log(LogLine::Info, "Playing. Changes made while playing are discarded on Stop.");
}

void Editor::pause_play() {
    if (!playing()) return;
    play_paused_ = !play_paused_;
    log(LogLine::Info, play_paused_ ? "Paused." : "Resumed.");
}

void Editor::stop_play() {
    if (!playing()) return;
    tools_.cancel();
    selection_.clear();
    physics_.reset();  // before the copy it simulates goes away
    game_ = edit_game_;
    edit_game_.reset();
    history_->set_enabled(true);
    play_paused_ = false;
    log(LogLine::Info, "Stopped. Back to editing.");
}

void Editor::step_play(double dt) {
    // F5 plays (or resumes), Shift+F5 stops, as in Studio.
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
        if (io.KeyShift) stop_play();
        else start_play();
    }
    if (!playing() || play_paused_) return;
    // A long stall (a breakpoint, a dragged window) must not turn into one
    // huge physics step; PhysicsWorld also caps steps per frame.
    physics_->step(std::clamp(dt, 0.0, 0.1));
}

}  // namespace goblocks::editor
