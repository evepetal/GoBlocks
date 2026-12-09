// Tests for signals, property change events and attributes.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../engine/core/instance.hpp"

using namespace goblocks;

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

template <class F>
static std::string throws(F&& f) {
    try { f(); } catch (const PropertyError& e) { return e.message; }
    return "";
}

static void test_signal() {
    Signal<int> s;
    std::vector<int> seen;
    Connection a = s.connect([&](int v) { seen.push_back(v); });
    s.fire(1);
    CHECK(seen == std::vector<int>{1});
    CHECK(a.connected() && s.connection_count() == 1);

    a.disconnect();
    CHECK(!a.connected());
    s.fire(2);
    CHECK(seen.size() == 1);

    // A handler connected while firing waits for the next fire; one
    // disconnected while firing is skipped.
    int late = 0, victim = 0;
    Connection v;
    s.connect([&](int) {
        s.connect([&](int) { ++late; });
        v.disconnect();
    });
    v = s.connect([&](int) { ++victim; });
    s.fire(3);
    CHECK(late == 0 && victim == 0);
    s.fire(4);
    CHECK(late == 1);

    // Dropping a Connection handle leaves the handler connected.
    int kept = 0;
    { Connection tmp = s.connect([&](int) { ++kept; }); }
    s.fire(5);
    CHECK(kept == 1);

    s.disconnect_all();
    CHECK(s.connection_count() == 0);
    Connection empty;
    CHECK(!empty.connected());
    empty.disconnect();  // harmless
}

static void test_property_changed() {
    auto part = Instance::create("Part");
    std::vector<std::string> changed;
    part->changed().connect([&](const std::string& p) { changed.push_back(p); });
    int transparency_fires = 0;
    part->property_changed_signal("Transparency").connect([&] { ++transparency_fires; });

    part->set("Transparency", 0.5);
    CHECK(transparency_fires == 1);
    CHECK(changed == std::vector<std::string>{"Transparency"});

    // Same value again: nothing fires.
    part->set("Transparency", 0.5);
    CHECK(transparency_fires == 1 && changed.size() == 1);

    // The new value is visible inside the handler.
    double seen = -1;
    part->property_changed_signal("Transparency").connect(
        [&] { seen = std::get<double>(part->get("Transparency")); });
    part->set("Transparency", 0.25);
    CHECK(seen == 0.25);

    // Tiny changes are real writes: a slow tween must not get stuck.
    part->set("Transparency", 0.0);
    int before_tiny = transparency_fires;
    for (int i = 0; i < 1000; ++i)
        part->set("Transparency", std::get<double>(part->get("Transparency")) + 5e-7);
    CHECK(transparency_fires == before_tiny + 1000);
    CHECK(std::get<double>(part->get("Transparency")) > 4.9e-4);
    part->set("Transparency", 0.25);

    // Other properties fire Changed but not the Transparency signal.
    int before_anchored = transparency_fires;
    part->set("Anchored", true);
    CHECK(changed.back() == "Anchored" && transparency_fires == before_anchored);

    // Name and Parent fire too.
    part->set("Name", std::string("Brick"));
    CHECK(changed.back() == "Name");
    auto model = Instance::create("Model");
    int parent_fires = 0;
    part->property_changed_signal("Parent").connect([&] { ++parent_fires; });
    part->set("Parent", InstanceRef{model});
    CHECK(parent_fires == 1 && changed.back() == "Parent");
    part->set_parent(model.get());  // same parent: no event
    CHECK(parent_fires == 1);

    CHECK(throws([&] { part->property_changed_signal("Bogus"); }) == "Bogus is not a valid property name.");

    // Failed writes fire nothing.
    std::size_t before = changed.size();
    throws([&] { part->set("Anchored", 5.0); });
    CHECK(changed.size() == before);

    // A handler that releases the last reference must not crash the setter.
    auto orphan = Instance::create("Folder");
    orphan->set_parent(model.get());
    Instance* raw = orphan.get();
    orphan.reset();
    raw->changed().connect([&](const std::string&) { raw->set_parent(nullptr); });
    raw->set("Name", std::string("Gone"));
    CHECK(model->find_first_child("Gone") == nullptr);
}

static void test_attributes() {
    auto part = Instance::create("Part");
    CHECK(std::holds_alternative<Nil>(part->get_attribute("Speed")));
    CHECK(part->attributes().empty());

    std::vector<std::string> changed;
    part->attribute_changed().connect([&](const std::string& n) { changed.push_back(n); });
    int speed_fires = 0;
    part->attribute_changed_signal("Speed").connect([&] { ++speed_fires; });

    part->set_attribute("Speed", 16.0);
    CHECK(std::get<double>(part->get_attribute("Speed")) == 16.0);
    CHECK(speed_fires == 1 && changed == std::vector<std::string>{"Speed"});
    part->set_attribute("Speed", 16.0);  // unchanged: no event
    CHECK(speed_fires == 1);

    // A change smaller than any save tolerance still counts.
    part->set_attribute("Speed", 16.0000005);
    CHECK(std::get<double>(part->get_attribute("Speed")) == 16.0000005);
    CHECK(speed_fires == 2);

    // Integers are stored as numbers.
    part->set_attribute("Lives", int64_t{3});
    CHECK(std::get<double>(part->get_attribute("Lives")) == 3.0);

    // Many types are allowed, and a type can change.
    part->set_attribute("Team", std::string("Red"));
    part->set_attribute("Tint", Color3{1, 0, 0});
    part->set_attribute("Spawn", Vector3{0, 5, 0});
    part->set_attribute("Enabled", true);
    part->set_attribute("Speed", std::string("fast"));
    CHECK(speed_fires == 3);

    // GetAttributes lists them sorted by name.
    std::vector<std::string> names;
    for (const auto& [n, v] : part->attributes()) names.push_back(n);
    CHECK((names == std::vector<std::string>{"Enabled", "Lives", "Spawn", "Speed", "Team", "Tint"}));

    // nil removes, and removing something absent is silent.
    part->set_attribute("Speed", Nil{});
    CHECK(std::holds_alternative<Nil>(part->get_attribute("Speed")));
    CHECK(speed_fires == 4 && changed.back() == "Speed");
    part->set_attribute("Speed", Nil{});
    CHECK(speed_fires == 4);

    // Name and type rules.
    CHECK(!throws([&] { part->set_attribute("", 1.0); }).empty());
    CHECK(!throws([&] { part->set_attribute("has space", 1.0); }).empty());
    CHECK(!throws([&] { part->set_attribute("RBXThing", 1.0); }).empty());
    CHECK(!throws([&] { part->set_attribute("caf\xc3\xa9", 1.0); }).empty());  // non-ASCII
    CHECK(throws([&] { part->set_attribute("9-lives.v2", 1.0); }).empty());  // '-', '.', leading digit
    CHECK(throws([&] { part->set_attribute("rbxLower", 1.0); }).empty());   // only "RBX" is reserved
    CHECK(!throws([&] { part->set_attribute(std::string(101, 'a'), 1.0); }).empty());
    CHECK(throws([&] { part->set_attribute(std::string(100, 'a'), 1.0); }).empty());
    CHECK(!throws([&] { part->set_attribute("Owner", InstanceRef{part}); }).empty());
    CHECK(!throws([&] { part->set_attribute("Sides", Faces{1}); }).empty());
    CHECK(!throws([&] { part->attribute_changed_signal("bad name"); }).empty());

    // Attributes are not properties: they never show up as modified ones.
    CHECK(part->modified_properties().empty());
}

// Tags live in the Tags property; DescendantAdded and DescendantRemoving
// reach every ancestor for the whole moved subtree; tag changes bubble up.
static void test_tags_and_descendants() {
    auto root = Instance::create("Folder");
    auto mid = Instance::create("Folder");
    mid->set_parent(root.get());
    std::vector<std::string> log;
    root->descendant_added().connect([&](Instance* i) { log.push_back("+" + i->name()); });
    root->descendant_removing().connect([&](Instance* i) { log.push_back("-" + i->name()); });
    root->tag_changed_below().connect([&](Instance* i, const std::string& t, bool added) {
        log.push_back(i->name() + (added ? " tag+" : " tag-") + t);
    });

    auto box = Instance::create("Model");
    box->set("Name", std::string("Box"));
    auto lid = Instance::create("Part");
    lid->set("Name", std::string("Lid"));
    lid->set_parent(box.get());
    box->set_parent(mid.get());
    CHECK((log == std::vector<std::string>{"+Box", "+Lid"}));

    log.clear();
    lid->add_tag("Red");
    lid->add_tag("Red");  // already there: no event
    lid->add_tag("Hot");
    CHECK((lid->tags() == std::vector<std::string>{"Red", "Hot"}));
    CHECK(lid->has_tag("Hot") && !lid->has_tag("Cold"));
    lid->remove_tag("Red");
    lid->remove_tag("Nope");
    CHECK((log == std::vector<std::string>{"Lid tag+Red", "Lid tag+Hot", "Lid tag-Red"}));
    CHECK(!throws([&] { lid->add_tag("two\nlines"); }).empty());

    // Clone keeps tags (they are a property).
    CHECK(lid->clone()->has_tag("Hot"));

    log.clear();
    box->set_parent(nullptr);
    CHECK((log == std::vector<std::string>{"-Box", "-Lid"}));
    lid->add_tag("Gone");  // outside the tree now: root hears nothing
    CHECK(log.size() == 2);
}

int main() {
    test_signal();
    test_property_changed();
    test_attributes();
    test_tags_and_descendants();
    std::printf("signals and attributes: %d failure(s)\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
