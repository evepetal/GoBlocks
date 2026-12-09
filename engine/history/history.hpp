// Undo and redo for one place. History watches a tree of instances through
// the object model's change signals and records every property write,
// attribute change and reparent as it happens. Creating and deleting are
// reparents too: an instance "is created" when it enters the watched tree
// and "is deleted" when it leaves it, exactly how the editor inserts and
// deletes. Undoing a delete puts the very same instance back, because the
// history keeps it alive.
//
// Changes are grouped into steps by waypoints, the model plugins know from
// ChangeHistoryService: make some changes, then call set_waypoint("Move").
// The newer recording API (TryBeginRecording / FinishRecording) is here too,
// so the plugin layer can map both onto this class without extra logic.
//
// Nothing here knows about the editor or Luau. Editor tools call it
// directly; the ChangeHistoryService binding wraps it later.
#pragma once

#include <cstddef>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "engine/core/instance.hpp"

namespace goblocks {

// How a recording ends (Enum.FinishRecordingOperation in scripts).
enum class FinishRecording {
    Cancel,  // put back everything the recording changed and forget it
    Commit,  // keep the changes as a new undo step
    Append,  // keep the changes as part of the previous undo step
};

class History {
public:
    // One recorded change: `target`'s property or attribute `name` went from
    // `before` to `after`. Parent changes are property changes named
    // "Parent". Public so tests and a future history panel can inspect
    // steps; nothing outside History creates them.
    struct Change {
        enum class Kind { Property, Attribute };
        Kind kind = Kind::Property;
        std::shared_ptr<Instance> target;
        std::string name;
        Value before, after;
        // Instances that before/after point at (a parent, a Ref property),
        // kept alive so undo never writes a dangling pointer back.
        std::vector<std::shared_ptr<Instance>> keep_alive;
    };

    struct Step {
        std::string name;  // the waypoint or recording name ("" if none)
        std::vector<Change> changes;
    };

    // Starts watching `root` and everything under it. Changes made before
    // this call are not undoable.
    explicit History(std::shared_ptr<Instance> root);
    ~History();
    History(const History&) = delete;
    History& operator=(const History&) = delete;

    // ---- Waypoints (SetWaypoint, Undo, Redo, GetCanUndo, GetCanRedo) ----

    // Closes the changes made since the last waypoint into one undo step
    // named `name`. Does nothing if there were none, so tools can call it
    // unconditionally after every action.
    void set_waypoint(std::string_view name);

    // Reverts the last step, or the changes made since the last waypoint if
    // there are any. Returns false if there is nothing to undo or a
    // recording is in progress (undoing under an open recording would mix
    // the two up). Never throws: a write the place now refuses is skipped
    // and reported through write_failed(), and the step still moves to the
    // redo list.
    bool undo();
    bool redo();

    // The name of the step undo() or redo() would apply, or nothing. The
    // name is "" for changes made since the last waypoint and for steps
    // waypointed without a name; a history panel shows its own fallback
    // label (such as "Edit") for those.
    std::optional<std::string> can_undo() const;
    std::optional<std::string> can_redo() const;

    // Forgets all steps (ResetWaypoints). The place itself is not touched.
    void reset();

    // While disabled, changes happen but are not recorded (SetEnabled).
    void set_enabled(bool enabled) { enabled_ = enabled; }
    bool enabled() const { return enabled_; }

    // Oldest steps are dropped beyond this many. Default 256.
    void set_max_steps(std::size_t n);

    // ---- View-only state ----
    // Some instances hold what the user is looking at, not what they built:
    // the viewport writes Camera.CFrame every frame. Ignored instances and
    // everything under them are never recorded: not their property or
    // attribute writes, not their arriving or leaving. Every Camera is
    // ignored by default, as Studio does; ignore() adds any other instance
    // (for example an editor-only folder of selection boxes). This also
    // means inserting or deleting a Camera is not undoable, as with any
    // other view setting. ignore() keeps the instance alive until
    // unignore() or the History goes away, so use it for a few long-lived
    // editor objects, not for every temporary one.
    void ignore(const std::shared_ptr<Instance>& inst);
    void unignore(const std::shared_ptr<Instance>& inst);
    bool is_ignored(const Instance& inst) const;

    // ---- Recordings (TryBeginRecording, FinishRecording) ----

    // Starts a recording and returns its identifier. Each `owner` (a plugin
    // id; "" for the editor) may have one recording open at a time; a second
    // try returns nothing. While recordings are open, changes go into the
    // most recently started one. Steps are ordered by when their recording
    // finishes, not when it started: if two owners overlap and the older
    // recording finishes first, its step sits below the newer one's,
    // although some of the newer one's changes happened earlier. Plugins
    // rarely overlap, and keeping each recording's changes together matters
    // more than interleaving them by time.
    std::optional<std::string> try_begin_recording(std::string_view name,
                                                   std::string_view display_name = {},
                                                   std::string_view owner = {});
    // Ends a recording. Returns false for an unknown identifier.
    bool finish_recording(std::string_view id, FinishRecording op);
    // With no identifier: is any recording open?
    bool is_recording(std::string_view id = {}) const;

    // ---- Events (OnUndo, OnRedo, OnRecordingStarted, OnRecordingFinished) ----
    Signal<const std::string&>& undone() { return undone_; }  // step name
    Signal<const std::string&>& redone() { return redone_; }
    // A write skipped during undo, redo or cancel, with the reason. The
    // editor logs these to Output.
    Signal<const std::string&>& write_failed() { return write_failed_; }
    // name, display name
    Signal<const std::string&, const std::string&>& recording_started() { return recording_started_; }
    // name, display name, identifier, operation
    Signal<const std::string&, const std::string&, const std::string&, FinishRecording>&
    recording_finished() { return recording_finished_; }

    // ---- Inspection ----
    const std::deque<Step>& undo_steps() const { return undo_; }
    const std::vector<Step>& redo_steps() const { return redo_; }
    // Changes since the last waypoint, not yet part of any step.
    const std::vector<Change>& pending() const { return pending_; }

private:
    // What History last saw of one watched instance. A change signal only
    // says *that* something changed; the old value comes from here.
    struct Watched {
        Instance* parent = nullptr;
        std::unordered_map<std::string, Value> props;  // recorded properties only
        std::unordered_map<std::string, Value> attrs;
        std::vector<Connection> connections;
    };
    struct Recording {
        std::string id, name, display_name, owner;
        std::vector<Change> changes;
    };

    bool in_tree(const Instance* inst) const;
    void watch(Instance& inst);    // inst and all its descendants
    void unwatch(Instance& inst);  // inst and all its descendants
    void on_property_changed(Instance& inst, const std::string& prop);
    void on_attribute_changed(Instance& inst, const std::string& name);
    void on_child_added(Instance& child);
    void record(Change::Kind kind, Instance& target, const std::string& name, Value before, Value after);
    std::vector<Change>& current_changes();
    std::size_t apply(const std::vector<Change>& changes, bool forward);  // returns writes skipped
    void push_undo_step(Step step);

    std::shared_ptr<Instance> root_;
    std::unordered_map<Instance*, Watched> watched_;
    // Held as shared_ptr so an address is never reused by a new instance
    // while it is on the list.
    std::unordered_set<std::shared_ptr<Instance>> ignored_;
    std::vector<Change> pending_;
    std::deque<Step> undo_;
    std::vector<Step> redo_;
    std::vector<Recording> recordings_;  // open recordings, oldest first
    std::size_t max_steps_ = 256;
    std::size_t next_recording_id_ = 1;
    bool enabled_ = true;
    bool applying_ = false;  // true while undo/redo/cancel write values back

    Signal<const std::string&> undone_, redone_, write_failed_;
    Signal<const std::string&, const std::string&> recording_started_;
    Signal<const std::string&, const std::string&, const std::string&, FinishRecording> recording_finished_;
};

}  // namespace goblocks
