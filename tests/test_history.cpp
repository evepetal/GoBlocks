// Tests for undo and redo (engine/history).
#include <cstdio>
#include <string>
#include <vector>

#include "../engine/history/history.hpp"

using namespace goblocks;

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static std::shared_ptr<Instance> make(const char* cls, Instance* parent = nullptr, const char* name = nullptr) {
    auto i = Instance::create(cls, Access::Engine);
    if (name) i->set("Name", std::string(name));
    if (parent) i->set_parent(parent);
    return i;
}

static bool anchored(const std::shared_ptr<Instance>& p) { return std::get<bool>(p->get("Anchored")); }

// ChildAdded and ChildRemoved, which History relies on to see inserts.
static void test_tree_signals() {
    auto a = make("Folder"), b = make("Folder"), c = make("Part");
    std::vector<std::string> log;
    a->child_added().connect([&](Instance* i) { log.push_back("a+" + i->name()); });
    a->child_removed().connect([&](Instance* i) { log.push_back("a-" + i->name()); });
    b->child_added().connect([&](Instance* i) { log.push_back("b+" + i->name()); });
    c->changed().connect([&](const std::string& p) {
        // The tree is already updated when the child's own Changed fires.
        if (p == "Parent") log.push_back("parent=" + (c->parent() ? c->parent()->name() : std::string("nil")));
    });
    c->set_parent(a.get());
    c->set_parent(b.get());
    c->set_parent(b.get());  // no move, no events
    CHECK((log == std::vector<std::string>{"a+Part", "parent=Folder", "a-Part", "b+Part", "parent=Folder"}));
    CHECK(a->children().empty() && b->children().size() == 1);

    // A ChildRemoved handler that moves the child again: the outer move
    // must not report ChildAdded on a parent the child never stayed in.
    auto d = make("Folder", nullptr, "D");
    auto e = make("Folder", nullptr, "E");
    auto x = make("Part", d.get(), "X");
    int added_to_e = 0, parent_events = 0;
    Connection redirect = d->child_removed().connect([&](Instance* i) { i->set_parent(b.get()); });
    e->child_added().connect([&](Instance*) { ++added_to_e; });
    x->changed().connect([&](const std::string& p) { parent_events += p == "Parent"; });
    x->set_parent(e.get());
    CHECK(x->parent() == b.get() && e->children().empty());
    CHECK(added_to_e == 0 && parent_events == 1);
    redirect.disconnect();
}

static void test_property_undo_redo() {
    auto place = make("DataModel");
    auto ws = make("Workspace", place.get());
    auto part = make("Part", ws.get());
    History h(place);
    CHECK(!h.can_undo() && !h.can_redo());

    part->set("Anchored", true);
    part->set("Name", std::string("Floor"));
    h.set_waypoint("Edit floor");
    CHECK(h.can_undo() == std::optional<std::string>("Edit floor"));
    CHECK(h.undo_steps().size() == 1 && h.undo_steps().back().changes.size() == 2);

    std::vector<std::string> undone;
    h.undone().connect([&](const std::string& n) { undone.push_back(n); });
    CHECK(h.undo());
    CHECK(!anchored(part) && part->name() == "Part");
    CHECK(undone == std::vector<std::string>{"Edit floor"});
    CHECK(h.can_redo() == std::optional<std::string>("Edit floor"));
    CHECK(!h.undo());  // nothing left

    CHECK(h.redo());
    CHECK(anchored(part) && part->name() == "Floor");
    CHECK(!h.redo());

    // A new change after an undo drops the redo future.
    CHECK(h.undo());
    part->set("Transparency", 0.5);
    CHECK(!h.can_redo());
    // Unwaypointed changes are undone first, as one step.
    CHECK(h.can_undo() == std::optional<std::string>(""));
    CHECK(h.undo());
    CHECK(std::get<double>(part->get("Transparency")) == 0.0);
}

static void test_coalescing_and_waypoint_rules() {
    auto place = make("DataModel");
    auto part = make("Part", place.get());
    History h(place);

    h.set_waypoint("Nothing");  // no changes: no empty step
    CHECK(h.undo_steps().empty());

    // A drag: many writes, one change with first old and last new values.
    for (int i = 1; i <= 10; ++i) part->set("Size", Vector3{float(i), 1, 1});
    h.set_waypoint("Resize");
    CHECK(h.undo_steps().back().changes.size() == 1);
    CHECK(h.undo());
    CHECK(std::get<Vector3>(part->get("Size")).x == 4);

    // A write that returns to the start leaves nothing to undo.
    part->set("Anchored", true);
    part->set("Anchored", false);
    CHECK(h.pending().empty());

    // Derived (nosave) and read-only properties are not recorded.
    part->set("LocalTransparencyModifier", 0.5, Access::Engine);
    CHECK(h.pending().empty());
    // Position is nosave too, but it moves CFrame, which is recorded.
    part->set("Position", Vector3{1, 2, 3}, Access::Engine);
    CHECK(h.pending().size() == 1);
    h.set_waypoint("Move");
    CHECK(h.undo());

    // Disabled history records nothing.
    h.set_enabled(false);
    part->set("Anchored", true);
    CHECK(h.pending().empty());
    h.set_enabled(true);

    // Step limit drops the oldest.
    h.reset();
    h.set_max_steps(3);
    for (int i = 0; i < 5; ++i) {
        part->set("Name", "P" + std::to_string(i));
        h.set_waypoint("Rename " + std::to_string(i));
    }
    CHECK(h.undo_steps().size() == 3 && h.undo_steps().front().name == "Rename 2");
}

static void test_insert_delete_reparent() {
    auto place = make("DataModel");
    auto ws = make("Workspace", place.get());
    auto folder = make("Folder", ws.get(), "Stuff");
    History h(place);

    // Insert: build outside the place, then parent in. Changes made before
    // entering are part of the new instance, not separate steps.
    std::weak_ptr<Instance> weak;
    {
        auto model = make("Model", nullptr, "House");
        auto wall = make("Part", model.get(), "Wall");
        wall->set("Anchored", true);
        model->set_parent(ws.get());
        weak = model;
    }
    h.set_waypoint("Insert");
    CHECK(h.undo_steps().back().changes.size() == 1);
    auto house = weak.lock();
    CHECK(house && house->parent() == ws.get());

    // Undo the insert: it leaves the place but History keeps it alive.
    house.reset();
    CHECK(h.undo());
    CHECK(ws->find_first_child("House") == nullptr);
    CHECK(!weak.expired());
    CHECK(h.redo());
    house = weak.lock();
    CHECK(house && house->parent() == ws.get());
    Instance* wall = house->find_first_child("Wall");
    CHECK(wall && std::get<bool>(wall->get("Anchored")));

    // Edits to a re-inserted instance are recorded again.
    wall->set("Anchored", false);
    h.set_waypoint("Unanchor");
    CHECK(h.undo_steps().back().changes.size() == 1);

    // Move within the place.
    house->set_parent(folder.get());
    h.set_waypoint("Move");
    CHECK(h.undo());
    CHECK(house->parent() == ws.get());
    CHECK(h.redo());
    CHECK(house->parent() == folder.get());

    // Delete, then undo: the same instance comes back, with its children.
    house->set_parent(nullptr);
    h.set_waypoint("Delete");
    house.reset();
    CHECK(!weak.expired());  // held by the step
    // Edits while outside the place are not recorded.
    weak.lock()->set("Name", std::string("Shed"));
    CHECK(h.pending().empty());
    CHECK(h.undo());
    house = weak.lock();
    CHECK(house->parent() == folder.get() && house->find_first_child("Wall"));
    // Undo the move, then the unanchor, then the insert: all in order.
    CHECK(h.undo() && house->parent() == ws.get());
    CHECK(h.undo() && std::get<bool>(house->find_first_child("Wall")->get("Anchored")));
    CHECK(h.undo() && house->parent() == nullptr);
    CHECK(!h.can_undo());
}

static void test_delete_keeps_references_alive() {
    auto place = make("DataModel");
    auto model = make("Model", place.get());
    History h(place);

    std::weak_ptr<Instance> weak;
    {
        auto part = make("Part", nullptr);
        part->set_parent(model.get());
        model->set("PrimaryPart", InstanceRef{part.get()});
        weak = part;
    }
    h.set_waypoint("Add primary");
    model->set("PrimaryPart", InstanceRef{nullptr});
    weak.lock()->set_parent(nullptr);
    h.set_waypoint("Delete primary");
    CHECK(!weak.expired());

    // Drop both steps' worth of history except the reference itself: undo
    // must still be able to point PrimaryPart at a live part.
    CHECK(h.undo());
    CHECK(std::get<InstanceRef>(model->get("PrimaryPart")).get() == weak.lock().get());

    // Resetting forgets the steps and releases what only they held.
    h.reset();
    CHECK(!weak.expired());  // it is back in the place
}

static void test_attributes() {
    auto place = make("DataModel");
    auto part = make("Part", place.get());
    History h(place);

    part->set_attribute("Health", 100.0);
    part->set_attribute("Health", 50.0);
    h.set_waypoint("Set health");
    part->set_attribute("Health", Nil{});
    h.set_waypoint("Remove health");
    CHECK(h.undo());
    CHECK(std::get<double>(part->get_attribute("Health")) == 50.0);
    CHECK(h.undo());
    CHECK(std::holds_alternative<Nil>(part->get_attribute("Health")));
    CHECK(h.redo() && h.redo());
    CHECK(std::holds_alternative<Nil>(part->get_attribute("Health")));
}

static void test_recordings() {
    auto place = make("DataModel");
    auto part = make("Part", place.get());
    History h(place);

    std::vector<std::string> started, finished;
    h.recording_started().connect([&](const std::string& n, const std::string&) { started.push_back(n); });
    h.recording_finished().connect([&](const std::string& n, const std::string&, const std::string&, FinishRecording) {
        finished.push_back(n);
    });

    // Commit: one step under the recording's name.
    auto id = h.try_begin_recording("Paint", "Paint parts", "plugin-a");
    CHECK(id && h.is_recording() && h.is_recording(*id));
    CHECK(!h.try_begin_recording("Again", "", "plugin-a"));  // one per owner
    CHECK(!h.can_undo() && !h.undo());                     // not while recording
    part->set("Color", Color3{1, 0, 0});
    CHECK(h.pending().empty());
    CHECK(h.finish_recording(*id, FinishRecording::Commit));
    CHECK(!h.is_recording());
    CHECK(h.can_undo() == std::optional<std::string>("Paint"));
    CHECK(started == std::vector<std::string>{"Paint"} && finished == std::vector<std::string>{"Paint"});
    CHECK(!h.finish_recording(*id, FinishRecording::Commit));  // already finished

    // Cancel: changes are put back and nothing is recorded.
    id = h.try_begin_recording("Try", "", "plugin-a");
    part->set("Anchored", true);
    CHECK(h.finish_recording(*id, FinishRecording::Cancel));
    CHECK(!anchored(part));
    CHECK(h.undo_steps().size() == 1);

    // Append: joins the previous step.
    id = h.try_begin_recording("More paint", "", "plugin-a");
    part->set("Transparency", 0.25);
    CHECK(h.finish_recording(*id, FinishRecording::Append));
    CHECK(h.undo_steps().size() == 1 && h.undo_steps().back().changes.size() == 2);

    // Changes made before a recording are older and undo after it.
    part->set("Name", std::string("Before"));
    id = h.try_begin_recording("After", "", "");
    part->set("Name", std::string("After"));
    CHECK(h.finish_recording(*id, FinishRecording::Commit));
    CHECK(h.undo() && part->name() == "Before");
    CHECK(h.undo() && part->name() == "Part");
    CHECK(h.undo() && std::get<double>(part->get("Transparency")) == 0.0);
}

// A write the place now refuses must not lose the step or stop the rest
// of it from applying.
static void test_refused_write() {
    auto place = make("DataModel");
    auto a = make("Folder", place.get(), "A");
    auto b = make("Folder", place.get(), "B");
    History h(place);
    std::vector<std::string> errors;
    h.write_failed().connect([&](const std::string& m) { errors.push_back(m); });

    b->set("Name", std::string("Bee"));
    b->set_parent(a.get());
    h.set_waypoint("Move B into A");

    // Unrecorded edits put A under B, so redoing "B into A" makes a cycle.
    h.set_enabled(false);
    b->set_parent(place.get());
    h.set_enabled(true);
    CHECK(h.undo());  // B back under the place (already there), name back to B
    CHECK(b->name() == "B");
    h.set_enabled(false);
    a->set_parent(b.get());
    h.set_enabled(true);

    CHECK(h.redo());
    CHECK(errors.size() == 1);
    CHECK(b->name() == "Bee");             // the rest of the step applied
    CHECK(a->parent() == b.get());          // the refused move did not
    CHECK(h.undo_steps().size() == 1 && h.redo_steps().empty());  // step kept

    // Cancelling a recording reports refused writes the same way.
    a->set_parent(place.get());
    auto c = make("Folder", a.get(), "C");
    h.reset();
    errors.clear();
    auto id = h.try_begin_recording("Lift C", "", "");
    c->set("Name", std::string("See"));
    c->set_parent(place.get());
    h.set_enabled(false);
    a->set_parent(c.get());  // now putting C back under A is a cycle
    h.set_enabled(true);
    CHECK(id && h.finish_recording(*id, FinishRecording::Cancel));
    CHECK(errors.size() == 1 && c->name() == "C" && !h.is_recording());
}

static void test_ignored() {
    auto place = make("DataModel");
    auto ws = make("Workspace", place.get());
    auto cam = make("Camera", ws.get());
    auto guides = make("Folder", ws.get(), "EditorGuides");
    auto box = make("Part", guides.get());
    History h(place);

    // Where a camera looks is view state and is never recorded...
    cam->set("CFrame", CFrame{Vector3{1, 2, 3}, {}});
    cam->set("Focus", CFrame{Vector3{4, 5, 6}, {}});
    CHECK(h.pending().empty());
    // ...but its other settings, and the camera itself, are ordinary edits.
    cam->set("FieldOfView", 50.0);
    h.set_waypoint("Zoom setting");
    CHECK(h.undo() && std::get<double>(cam->get("FieldOfView")) == 70.0);
    cam->set_parent(nullptr);
    h.set_waypoint("Delete camera");
    CHECK(h.undo() && cam->parent() == ws.get());
    cam->set("CFrame", CFrame{Vector3{7, 8, 9}, {}});  // re-watched, still view-only
    CHECK(h.pending().empty());
    auto cam2 = make("Camera");
    cam2->set_parent(ws.get());
    h.set_waypoint("Insert camera");
    CHECK(h.undo() && cam2->parent() == nullptr);
    CHECK(h.redo() && cam2->parent() == ws.get());
    h.reset();

    // ignore() covers an instance and its descendants.
    h.ignore(guides);
    box->set("Anchored", true);
    make("Part", guides.get());
    guides->set("Name", std::string("Guides"));
    CHECK(h.pending().empty());

    // Moving a part into an ignored folder counts as removing it.
    auto crate = make("Part", ws.get(), "Crate");
    h.set_waypoint("Add crate");
    crate->set_parent(guides.get());
    CHECK(h.pending().size() == 1);
    crate->set("Anchored", true);
    CHECK(h.pending().size() == 1);
    CHECK(h.undo() && crate->parent() == ws.get());
    h.reset();

    // unignore() starts recording again from the current state.
    h.unignore(guides);
    box->set("Anchored", false);
    CHECK(h.pending().size() == 1);
    CHECK(h.undo() && anchored(box));
}

static void test_history_destroyed_first() {
    auto place = make("DataModel");
    auto part = make("Part", place.get());
    { History h(place); part->set("Anchored", true); }
    // Signals must not call into the dead history.
    part->set("Anchored", false);
    make("Part", place.get());
}

int main() {
    test_tree_signals();
    test_property_undo_redo();
    test_coalescing_and_waypoint_rules();
    test_insert_delete_reparent();
    test_delete_keeps_references_alive();
    test_attributes();
    test_recordings();
    test_refused_write();
    test_ignored();
    test_history_destroyed_first();
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("history: all checks passed");
    return 0;
}
