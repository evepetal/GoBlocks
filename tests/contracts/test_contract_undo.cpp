// Contract: engine/history records every change made through engine/core,
// without the code that makes the change reporting it (see
// tests/contracts/README.md). Editor tools, scripts and plugins only change
// instances and name the step; this test changes instances the same way
// and checks that one undo puts everything back and one redo repeats it.
#include <memory>
#include <string>

#include "engine/core/instance.hpp"
#include "engine/history/history.hpp"
#include "tests/check.hpp"

using namespace goblocks;

static std::shared_ptr<Instance> make(const char* cls, Instance* parent, const char* name) {
    auto i = Instance::create(cls, Access::Engine);
    i->set("Name", std::string(name), Access::Engine);
    if (parent) i->set_parent(parent);
    return i;
}

static std::string name_of(const Value& v) { return std::get<std::string>(v); }

int main() {
    auto place = make("Model", nullptr, "Place");
    auto folder = make("Folder", place.get(), "Folder");
    auto part = make("Part", place.get(), "Part");
    auto doomed = make("Part", place.get(), "Doomed");
    History history(place);

    // One step of every kind of change a caller can make.
    part->set("Transparency", 0.5, Access::Script);       // a property
    part->set_attribute("Health", 42.0);                   // an attribute
    part->set_parent(folder.get());                        // a reparent
    auto added = make("Part", place.get(), "Added");       // an insert
    Instance* doomed_raw = doomed.get();
    doomed->set_parent(nullptr);                           // a delete
    doomed.reset();  // the caller lets go; history must keep it alive
    history.set_waypoint("Everything");

    CHECK(history.can_undo() == std::optional<std::string>("Everything"));
    CHECK(history.undo());

    CHECK(values_equal(part->get("Transparency", Access::Engine), 0.0));
    CHECK(std::holds_alternative<Nil>(part->get_attribute("Health")));
    CHECK(part->parent() == place.get());
    CHECK(added->parent() == nullptr);
    Instance* back = place->find_first_child("Doomed");
    CHECK(back == doomed_raw);  // the same object, not a copy
    CHECK(back && name_of(back->get("Name", Access::Engine)) == "Doomed");

    CHECK(history.redo());
    CHECK(values_equal(part->get("Transparency", Access::Engine), 0.5));
    CHECK(values_equal(part->get_attribute("Health"), 42.0));
    CHECK(part->parent() == folder.get());
    CHECK(added->parent() == place.get());
    CHECK(place->find_first_child("Doomed") == nullptr);
    return failures;
}
