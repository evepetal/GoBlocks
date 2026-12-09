// Undo history: watching the place, recording changes into steps, and
// writing old values back. See history.hpp for the model.
#include "history.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace goblocks {
namespace {

// History records what a place file saves: writable, saved properties. A
// derived property such as Position is left to the engine to recompute from
// the saved one (CFrame), so undo never writes the two in a fighting order.
bool is_recorded(const api::PropInfo& p) {
    std::string_view name = p.name;
    if (name == "Parent" || name == "ClassName") return false;  // Parent is tracked separately
    return !(p.flags & (api::ReadOnly | api::NoSave));
}

// Where a camera is looking is view state: the viewport writes these every
// frame, and undo should never move the view. Everything else about a
// camera (inserting, deleting, moving it, its name, field of view) is an
// ordinary edit and is recorded.
bool is_view_only(const Instance& inst, std::string_view prop) {
    return (prop == "CFrame" || prop == "Focus") && inst.is_a("Camera");
}

void keep_referenced(const Value& v, std::vector<std::shared_ptr<Instance>>& out) {
    if (auto* ref = std::get_if<InstanceRef>(&v))
        if (auto target = ref->lock()) out.push_back(std::move(target));
}

// Clears a flag on every exit path, including a throwing write.
struct FlagGuard {
    bool& flag;
    explicit FlagGuard(bool& f) : flag(f) { flag = true; }
    ~FlagGuard() { flag = false; }
};

}  // namespace

History::History(std::shared_ptr<Instance> root) : root_(std::move(root)) { watch(*root_); }

History::~History() {
    // Instances can outlive the history; their signals must not call back
    // into a destroyed object.
    for (auto& [inst, w] : watched_)
        for (auto& c : w.connections) c.disconnect();
}

// ---------------------------------------------------------------- watching

// True when inst sits in the recorded part of the place: under the root
// and not inside anything ignored. Moving into an ignored folder therefore
// counts as leaving the place.
bool History::in_tree(const Instance* inst) const {
    for (const Instance* a = inst; a; a = a->parent()) {
        if (a == root_.get()) return true;
        if (is_ignored(*a)) return false;
    }
    return false;
}

bool History::is_ignored(const Instance& inst) const {
    for (const auto& i : ignored_)
        if (i.get() == &inst) return true;
    return false;
}

void History::ignore(const std::shared_ptr<Instance>& inst) {
    if (!inst || inst == root_) return;  // ignoring the whole place would be set_enabled(false)
    ignored_.insert(inst);
    unwatch(*inst);
}

void History::unignore(const std::shared_ptr<Instance>& inst) {
    if (!inst || !ignored_.erase(inst)) return;
    // Start watching from where it is now; nothing about the switch is
    // recorded.
    if (in_tree(inst.get()) && !is_ignored(*inst)) watch(*inst);
}

void History::watch(Instance& inst) {
    if (watched_.contains(&inst) || is_ignored(inst)) return;
    Watched& w = watched_[&inst];
    w.parent = inst.parent();
    for (const api::PropInfo* p : Reflection::get().properties(inst.class_info()))
        if (is_recorded(*p) && !is_view_only(inst, p->name)) w.props.emplace(p->name, inst.get(p->name, Access::Engine));
    for (const auto& [name, value] : inst.attributes()) w.attrs.emplace(name, value);

    // Raw pointers are safe in these handlers: a watched instance is owned
    // by the tree, and leaving the tree unwatches it (disconnecting these)
    // before anything can free it.
    Instance* self = &inst;
    w.connections.push_back(inst.changed().connect([this, self](const std::string& prop) { on_property_changed(*self, prop); }));
    w.connections.push_back(inst.attribute_changed().connect([this, self](const std::string& name) { on_attribute_changed(*self, name); }));
    w.connections.push_back(inst.child_added().connect([this](Instance* child) { on_child_added(*child); }));

    for (const auto& child : inst.children()) watch(*child);
}

void History::unwatch(Instance& inst) {
    auto it = watched_.find(&inst);
    if (it == watched_.end()) return;
    for (auto& c : it->second.connections) c.disconnect();
    watched_.erase(it);
    for (const auto& child : inst.children()) unwatch(*child);
}

void History::on_property_changed(Instance& inst, const std::string& prop) {
    auto it = watched_.find(&inst);
    if (it == watched_.end()) return;
    Watched& w = it->second;

    if (prop == "Parent") {
        if (&inst == root_.get()) return;  // the place itself moving is not an edit
        Instance* now = inst.parent();
        if (now == w.parent) return;  // already seen (for example through ChildAdded)
        Instance* before = w.parent;
        w.parent = now;
        record(Change::Kind::Property, inst, prop, InstanceRef{before}, InstanceRef{now});
        if (!in_tree(now)) unwatch(inst);  // a delete: stop listening, keep the instance in the step
        return;
    }

    auto slot = w.props.find(prop);
    if (slot == w.props.end()) return;  // not a recorded property
    Value now = inst.get(prop, Access::Engine);
    if (values_equal(slot->second, now)) return;
    Value before = std::exchange(slot->second, now);
    record(Change::Kind::Property, inst, prop, std::move(before), std::move(now));
}

void History::on_attribute_changed(Instance& inst, const std::string& name) {
    auto it = watched_.find(&inst);
    if (it == watched_.end()) return;
    auto& attrs = it->second.attrs;
    Value now = inst.get_attribute(name);
    auto slot = attrs.find(name);
    Value before = slot == attrs.end() ? Value{Nil{}} : slot->second;
    if (values_equal(before, now)) return;
    if (std::holds_alternative<Nil>(now)) attrs.erase(name);
    else attrs[name] = now;
    record(Change::Kind::Attribute, inst, name, std::move(before), std::move(now));
}

// An instance arriving under a watched parent. A watched one is just moving
// inside the place and its own Changed("Parent") records that; an unwatched
// one is entering the place: an insert.
void History::on_child_added(Instance& child) {
    if (watched_.contains(&child) || is_ignored(child) || !in_tree(&child)) return;
    // Where it came from is outside the place, so undo detaches it (Parent
    // = nil) rather than sending it back somewhere History never saw.
    record(Change::Kind::Property, child, "Parent", InstanceRef{nullptr}, InstanceRef{child.parent()});
    watch(child);
}

// ---------------------------------------------------------------- recording

std::vector<History::Change>& History::current_changes() {
    return recordings_.empty() ? pending_ : recordings_.back().changes;
}

void History::record(Change::Kind kind, Instance& target, const std::string& name, Value before, Value after) {
    if (applying_ || !enabled_) return;
    // A new change makes the undone future unreachable, as in any editor.
    redo_.clear();

    std::vector<Change>& list = current_changes();
    // A drag writes the same property many times in a row; keep one change
    // with the first old value and the last new one.
    if (!list.empty()) {
        Change& last = list.back();
        if (last.kind == kind && last.target.get() == &target && last.name == name) {
            last.after = std::move(after);
            keep_referenced(last.after, last.keep_alive);
            if (values_equal(last.before, last.after)) list.pop_back();
            return;
        }
    }
    Change c;
    c.kind = kind;
    c.target = target.shared_from_this();
    c.name = name;
    c.before = std::move(before);
    c.after = std::move(after);
    keep_referenced(c.before, c.keep_alive);
    keep_referenced(c.after, c.keep_alive);
    list.push_back(std::move(c));
}

// Never throws. A write can be refused when the place changed in ways
// History did not record (edits while disabled): for example restoring a
// parent that would now make a cycle. Stopping there would leave the place
// half changed and the step in neither list, so each refused write is
// skipped, reported through write_failed(), and the rest still applies.
std::size_t History::apply(const std::vector<Change>& changes, bool forward) {
    FlagGuard guard(applying_);
    std::size_t skipped = 0;
    auto write = [&](const Change& c, const Value& v) {
        try {
            if (c.kind == Change::Kind::Attribute) {
                c.target->set_attribute(c.name, v);  // Nil removes it again
            } else if (!std::holds_alternative<Nil>(v)) {
                // A property can only be Nil if it never had a value; there
                // is nothing to write back in that case.
                c.target->set(c.name, v, Access::Engine);
            }
        } catch (const PropertyError& e) {
            ++skipped;
            write_failed_.fire(e.message);
        }
    };
    if (forward)
        for (const Change& c : changes) write(c, c.after);
    else
        for (auto it = changes.rbegin(); it != changes.rend(); ++it) write(*it, it->before);
    return skipped;
}

void History::push_undo_step(Step step) {
    undo_.push_back(std::move(step));
    while (undo_.size() > max_steps_) undo_.pop_front();
}

// ---------------------------------------------------------------- waypoints

void History::set_waypoint(std::string_view name) {
    if (pending_.empty()) return;
    push_undo_step(Step{std::string(name), std::move(pending_)});
    pending_.clear();
}

bool History::undo() {
    if (is_recording()) return false;
    set_waypoint("");  // unwaypointed changes are undone first, as one step
    if (undo_.empty()) return false;
    Step step = std::move(undo_.back());
    undo_.pop_back();
    apply(step.changes, false);
    std::string name = step.name;
    redo_.push_back(std::move(step));
    undone_.fire(name);
    return true;
}

bool History::redo() {
    if (is_recording() || redo_.empty()) return false;
    Step step = std::move(redo_.back());
    redo_.pop_back();
    apply(step.changes, true);
    std::string name = step.name;
    push_undo_step(std::move(step));
    redone_.fire(name);
    return true;
}

std::optional<std::string> History::can_undo() const {
    if (is_recording()) return std::nullopt;
    if (!pending_.empty()) return std::string();
    if (undo_.empty()) return std::nullopt;
    return undo_.back().name;
}

std::optional<std::string> History::can_redo() const {
    if (is_recording() || redo_.empty()) return std::nullopt;
    return redo_.back().name;
}

void History::reset() {
    pending_.clear();
    undo_.clear();
    redo_.clear();
}

void History::set_max_steps(std::size_t n) {
    max_steps_ = n;
    while (undo_.size() > max_steps_) undo_.pop_front();
}

// ---------------------------------------------------------------- recordings

std::optional<std::string> History::try_begin_recording(std::string_view name, std::string_view display_name,
                                                        std::string_view owner) {
    for (const Recording& r : recordings_)
        if (r.owner == owner) return std::nullopt;  // that owner left one open
    Recording r;
    r.id = "recording-" + std::to_string(next_recording_id_++);
    r.name = name;
    r.display_name = display_name;
    r.owner = owner;
    recordings_.push_back(std::move(r));
    // Copies: a handler may begin or finish recordings, moving the vector.
    std::string id = recordings_.back().id, n(name), d(display_name);
    recording_started_.fire(n, d);
    return id;
}

bool History::finish_recording(std::string_view id, FinishRecording op) {
    auto it = std::find_if(recordings_.begin(), recordings_.end(), [&](const Recording& r) { return r.id == id; });
    if (it == recordings_.end()) return false;
    Recording r = std::move(*it);
    recordings_.erase(it);

    switch (op) {
    case FinishRecording::Cancel:
        apply(r.changes, false);
        break;
    case FinishRecording::Commit:
    case FinishRecording::Append:
        if (r.changes.empty()) break;
        // Changes made before the recording started are older; close them
        // first so undo takes things back in the order they happened.
        set_waypoint("");
        if (op == FinishRecording::Append && !undo_.empty()) {
            auto& prev = undo_.back().changes;
            prev.insert(prev.end(), std::make_move_iterator(r.changes.begin()),
                        std::make_move_iterator(r.changes.end()));
        } else {
            push_undo_step(Step{r.name, std::move(r.changes)});
        }
        break;
    }
    recording_finished_.fire(r.name, r.display_name, r.id, op);
    return true;
}

bool History::is_recording(std::string_view id) const {
    if (id.empty()) return !recordings_.empty();
    return std::any_of(recordings_.begin(), recordings_.end(), [&](const Recording& r) { return r.id == id; });
}

}  // namespace goblocks
