// Play mode: Play, Pause and Stop. Play runs a throwaway copy of the place,
// as Studio does, so whatever physics and scripts do to it is gone on Stop
// and the place being edited is never touched. Only unanchored
// parts move while playing; nothing simulates while editing.
#include "editor.hpp"

#include <algorithm>

#include "engine/datastore/local_store.hpp"
#include "tools/targets.hpp"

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
    command_vm_.reset();  // it points at the edit place; the command bar uses the play copy now
    edit_game_ = game_;
    game_ = copy;
    // History watches the edit place, which nothing changes while playing;
    // disabled anyway so nothing during play can land in the undo list.
    history_->set_enabled(false);

    physics_ = std::make_unique<physics::PhysicsWorld>(workspace);
    physics_->messages().connect([this](const std::string& text) { log(LogLine::Warning, text); });
    physics_->set_running(true);
    play_paused_ = false;
    play_edit_noted_ = false;
    log(LogLine::Info, "Playing. Changes made while playing are discarded on Stop.");

    // Scripts start last, so the first thing they see is a running place.
    // They run before the first physics step, as in the reference engine.
    scripts_ = std::make_unique<script::ScriptRunner>(copy, [this](script::OutputKind kind, std::string_view text) {
        LogLine::Level level = kind == script::OutputKind::Warning ? LogLine::Warning
                               : kind == script::OutputKind::Error ? LogLine::Error
                                                                   : LogLine::Info;
        log(level, std::string(text));
    });
    // Data stores read what is saved beside the place; what scripts save
    // while playing goes to an overlay that is dropped with the VM on Stop.
    using datastore::LocalStore;
    scripts_->vm().set_data_stores(std::make_shared<LocalStore>(
        place_path_.empty() ? std::filesystem::path() : LocalStore::folder_for_place(place_path_),
        LocalStore::Writes::ToOverlay));
    scripts_->start();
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
    scripts_.reset();  // stops every script before the copy goes away
    physics_.reset();
    game_ = edit_game_;
    edit_game_.reset();
    history_->set_enabled(true);
    play_paused_ = false;
    log(LogLine::Info, "Stopped. Back to editing.");
}

void Editor::step_play(double dt) {
    if (command_vm_) {  // edit-mode command bar: let wait() and task.delay run
        command_clock_ += dt;
        command_vm_->step(command_clock_);
    }
    if (!playing() || play_paused_) return;
    // A long stall (a breakpoint, a dragged window) must not turn into one
    // huge physics step; PhysicsWorld also caps steps per frame.
    dt = std::clamp(dt, 0.0, 0.1);
    physics_->step(dt);
    // After physics, where the reference engine resumes waiting threads
    // (Heartbeat).
    scripts_->step(dt);
}

void Editor::add_awake_parts(const tools::ViewInfo& view, tools::Overlay& out) {
    if (!show_awake_parts_ || !playing()) return;
    // Orange, so it reads apart from the blue selection outline.
    constexpr uint32_t kAwakeColor = tools::rgba(255, 150, 40);
    // Thousands of tumbling parts would make the outline itself the slow
    // part of the frame; past this many only the first are drawn.
    constexpr size_t kMaxAwakeOutlines = 2000;
    std::vector<Instance*> awake = physics_->awake_parts();
    for (size_t i = 0; i < awake.size() && i < kMaxAwakeOutlines; ++i)
        tools::draw_box({tools::part_cframe(*awake[i]), tools::part_size(*awake[i])}, view, kAwakeColor, 1.0f, out);
}

}  // namespace goblocks::editor
