// Tests for the property system. Plain asserts so it builds with no test
// framework; CTest runs it.
#include <cstdio>
#include <cstdlib>
#include <string>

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

int main() {
    // Defaults from the database.
    auto part = Instance::create("Part");
    CHECK(part->name() == "Part");
    CHECK(part->is_a("BasePart") && part->is_a("PVInstance") && part->is_a("Instance"));
    auto size = std::get<Vector3>(part->get("Size"));
    CHECK(size.x == 4 && size.y == 1 && size.z == 2);
    CHECK(std::get<bool>(part->get("Anchored")) == false);
    CHECK(std::get<EnumValue>(part->get("Shape")).value == 1);  // Block
    CHECK(std::get<EnumValue>(part->get("Material")).value == 256);  // Plastic
    auto color = std::get<Color3>(part->get("Color"));
    CHECK(color.r > 0.63f && color.r < 0.65f);

    // Writes are type checked.
    part->set("Anchored", true);
    CHECK(std::get<bool>(part->get("Anchored")));
    CHECK(!throws([&] { part->set("Anchored", 5.0); }).empty());
    CHECK(!throws([&] { part->set("Material", EnumValue{"Material", 9999}); }).empty());
    part->set("Material", EnumValue{"Material", 288});  // Neon
    CHECK(!throws([&] { part->set("Material", EnumValue{"PartType", 1}); }).empty());

    // Read-only for scripts, writable for the engine.
    CHECK(!throws([&] { part->set("Mass", 3.0); }).empty());
    part->set("Mass", 3.0, Access::Engine);

    // Unknown members give the familiar error text.
    CHECK(throws([&] { part->get("Bogus"); }) == "Bogus is not a valid member of Part");

    // Tree and Parent property.
    auto model = Instance::create("Model");
    part->set("Parent", InstanceRef{model.get()});
    CHECK(part->parent() == model.get());
    CHECK(model->find_first_child("Part") == part.get());
    CHECK(!throws([&] { model->set_parent(part.get()); }).empty());  // cycle
    part->set("Parent", InstanceRef{nullptr});
    CHECK(model->children().empty());

    // Ref properties check the class.
    auto folder = Instance::create("Folder");
    CHECK(!throws([&] { model->set("PrimaryPart", InstanceRef{folder.get()}); }).empty());
    model->set("PrimaryPart", InstanceRef{part.get()});

    // Abstract, service and offline classes.
    CHECK(!throws([] { Instance::create("BasePart"); }).empty());
    CHECK(!throws([] { Instance::create("Workspace"); }).empty());
    CHECK(throws([] { Instance::create("Workspace", Access::Engine); }).empty());
    CHECK(throws([] { Instance::create("MarketplaceService", Access::Engine); }) ==
          "MarketplaceService is not available in GoBlocks (offline engine)");

    // Only changed, saved properties are written to files.
    auto p2 = Instance::create("Part");
    CHECK(p2->modified_properties().empty());
    p2->set("Transparency", 0.5);
    p2->set("Position", Vector3{1, 2, 3});  // nosave: derived from CFrame
    auto mod = p2->modified_properties();
    CHECK(mod.size() == 1 && std::string(mod[0]->name) == "Transparency");

    // Every creatable class can be built and every default parses.
    const Reflection& r = Reflection::get();
    int created = 0;
    for (const auto& c : api::kClasses) {
        if (c.flags & api::Abstract) continue;
        auto inst = Instance::create(c.name, Access::Engine);
        for (const api::PropInfo* p : r.properties(c)) {
            if (!p->default_text || std::string(p->name) == "Name") continue;
            Value v = inst->get(p->name, Access::Engine);
            CHECK(!std::holds_alternative<Nil>(v));
            CHECK(r.type_matches(*p, v));
        }
        ++created;
    }
    // Script environment tables.
    CHECK(r.find_global("game") && r.find_global("game")->engine_provided);
    CHECK(r.find_global("pcall") && !r.find_global("pcall")->engine_provided);
    CHECK(r.find_global("task") && r.find_global("task")->kind == api::GlobalKind::Library);
    CHECK(r.find_global("Vector3") && r.find_global("Vector3")->kind == api::GlobalKind::DataType);
    CHECK(r.library_has("task", "wait") && r.library_has("math", "clamp"));
    CHECK(!r.library_has("os", "execute") && !r.library_has("math", "bogus"));
    CHECK(!r.find_global("loadstring") && r.excluded_global_reason("loadstring"));
    CHECK(!r.find_global("CatalogSearchParams") && r.excluded_global_reason("CatalogSearchParams"));
    CHECK(!r.find_global("io") && !r.excluded_global_reason("game"));

    std::printf("created %d classes; %d failure(s)\n", created, failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
