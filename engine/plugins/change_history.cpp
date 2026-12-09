// Per-plugin view of the undo history. See change_history.hpp.
#include "change_history.hpp"

#include <algorithm>

namespace goblocks {

ChangeHistoryService::ChangeHistoryService(History* history, std::string owner)
    : history_(history), owner_(std::move(owner)) {}

ChangeHistoryService::~ChangeHistoryService() { cancel_open_recordings(); }

void ChangeHistoryService::attach(History* history) {
    if (history == history_) return;
    cancel_open_recordings();
    history_ = history;
}

void ChangeHistoryService::set_waypoint(std::string_view name) {
    if (history_) history_->set_waypoint(name);
}
bool ChangeHistoryService::undo() { return history_ && history_->undo(); }
bool ChangeHistoryService::redo() { return history_ && history_->redo(); }

std::optional<std::string> ChangeHistoryService::get_can_undo() const {
    return history_ ? history_->can_undo() : std::nullopt;
}
std::optional<std::string> ChangeHistoryService::get_can_redo() const {
    return history_ ? history_->can_redo() : std::nullopt;
}

void ChangeHistoryService::reset_waypoints() {
    if (history_) history_->reset();
}
void ChangeHistoryService::set_enabled(bool enabled) {
    if (history_) history_->set_enabled(enabled);
}

std::optional<std::string> ChangeHistoryService::try_begin_recording(std::string_view name,
                                                                     std::string_view display_name) {
    if (!history_) return std::nullopt;
    auto id = history_->try_begin_recording(name, display_name, owner_);
    if (id) open_.push_back(*id);
    return id;
}

bool ChangeHistoryService::finish_recording(std::string_view id, FinishRecording op) {
    // Only the plugin that began a recording may finish it; otherwise one
    // plugin could commit or cancel another's half-done edit.
    auto it = std::find(open_.begin(), open_.end(), id);
    if (it == open_.end() || !history_) return false;
    open_.erase(it);
    return history_->finish_recording(id, op);
}

bool ChangeHistoryService::is_recording_in_progress(std::string_view id) const {
    if (!history_) return false;
    if (id.empty()) return !open_.empty();
    return std::find(open_.begin(), open_.end(), id) != open_.end() && history_->is_recording(id);
}

std::size_t ChangeHistoryService::cancel_open_recordings() {
    const auto n = open_.size();
    // Newest first, so nested-looking recordings unwind in order.
    while (!open_.empty()) {
        std::string id = std::move(open_.back());
        open_.pop_back();
        if (history_) history_->finish_recording(id, FinishRecording::Cancel);
    }
    return n;
}

}  // namespace goblocks
