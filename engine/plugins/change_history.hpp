// ChangeHistoryService as one plugin sees it. The undo list itself is
// engine/history's History, shared by the editor and every plugin; this
// class only adds what is per plugin:
//
//  - recordings are tagged with the plugin's id, so History's "one open
//    recording per owner" rule becomes "one per plugin", as the reference
//    page describes;
//  - it remembers which recordings the plugin left open, so unloading or
//    reloading a plugin cancels them instead of leaving undo and redo
//    blocked for the rest of the session.
//
// Method names follow the service's members (SetWaypoint, TryBeginRecording,
// GetCanUndo...) in snake_case, so the Luau binding is a one-to-one map.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/history/history.hpp"

namespace goblocks {

class ChangeHistoryService {
public:
    // `history` may be null (no place open): then every call does nothing
    // and reports nothing to undo, which is what a plugin loaded before a
    // place opens should see.
    ChangeHistoryService(History* history, std::string owner);
    ~ChangeHistoryService();
    ChangeHistoryService(const ChangeHistoryService&) = delete;
    ChangeHistoryService& operator=(const ChangeHistoryService&) = delete;

    // Points at another place's history (the editor switched places). Open
    // recordings in the old one are cancelled first.
    void attach(History* history);
    History* history() const { return history_; }

    void set_waypoint(std::string_view name);
    bool undo();
    bool redo();
    // GetCanUndo / GetCanRedo: the step name, or nothing.
    std::optional<std::string> get_can_undo() const;
    std::optional<std::string> get_can_redo() const;
    void reset_waypoints();
    void set_enabled(bool enabled);

    // TryBeginRecording: nothing if this plugin already has one open.
    std::optional<std::string> try_begin_recording(std::string_view name, std::string_view display_name = {});
    // FinishRecording: false for an identifier this plugin does not own.
    bool finish_recording(std::string_view id, FinishRecording op);
    // IsRecordingInProgress. With no identifier: does *this plugin* have
    // one open?
    bool is_recording_in_progress(std::string_view id = {}) const;

    // Cancels every recording this plugin left open. Called when the plugin
    // unloads; returns how many there were, so the host can warn about it.
    std::size_t cancel_open_recordings();

    const std::string& owner() const { return owner_; }

private:
    History* history_ = nullptr;
    std::string owner_;
    std::vector<std::string> open_;  // recording ids this plugin started
};

}  // namespace goblocks
