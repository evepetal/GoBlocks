// Tests for the property system. Plain asserts so it builds with no test
// framework; CTest runs it.
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../engine/core/brickcolor.hpp"
#include "../engine/core/collision_groups.hpp"
#include "../engine/core/instance.hpp"
#include "../engine/core/lighting.hpp"
#include "../engine/core/reflection.hpp"

using namespace goblocks;

static int failures = 0;

// Numeric value of an enum item from the generated database, or INT_MIN if
// the enum or item is missing. Binary place files store these numbers, so
// they are pinned here against the Creator Hub enum pages.
static int enum_value(const char* enum_name, const char* item) {
    const api::EnumInfo* e = Reflection::get().find_enum(enum_name);
    if (!e) return INT_MIN;
    for (int i = 0; i < e->count; ++i) {
        if (std::strcmp(e->items[i].name, item) == 0) return e->items[i].value;
    }
    return INT_MIN;
}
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

// find_property looks a name up in a table. Walking the class's list and
// taking the first match is the slow, plainly right way: check that the two
// agree for every property of every class, and for names that are not there.
static void test_find_property_matches_a_walk() {
    const Reflection& r = Reflection::get();
    size_t checked = 0;
    for (const api::ClassInfo& c : r.classes()) {
        for (const api::PropInfo* p : r.properties(c)) {
            const api::PropInfo* first = nullptr;
            for (const api::PropInfo* q : r.properties(c))
                if (!first && std::strcmp(q->name, p->name) == 0) first = q;
            // Asked with a copy of the name, so the answer cannot depend on
            // being handed the table's own pointer.
            std::string name = p->name;
            CHECK(r.find_property(c, name) == first);
            // A space is in no property name, so neither of these exists.
            CHECK(r.find_property(c, name + " ") == nullptr);
            CHECK(r.find_property(c, name.substr(0, name.size() - 1) + " ") == nullptr);
            ++checked;
        }
        CHECK(r.find_property(c, "") == nullptr);
        CHECK(r.find_property(c, "NoSuchProperty") == nullptr);
    }
    CHECK(checked > 1000);  // the database was really walked
    // A property is found on the class that has it and on classes below,
    // not on the ones above.
    const api::ClassInfo* instance = r.find_class("Instance");
    const api::ClassInfo* base_part = r.find_class("BasePart");
    const api::ClassInfo* part = r.find_class("Part");
    CHECK(instance && base_part && part);
    if (instance && base_part && part) {
        CHECK(r.find_property(*instance, "Anchored") == nullptr);
        CHECK(r.find_property(*base_part, "Anchored") != nullptr);
        CHECK(r.find_property(*part, "Anchored") == r.find_property(*base_part, "Anchored"));
        CHECK(r.find_property(*part, "Name") == r.find_property(*instance, "Name"));
        CHECK(r.find_property(*part, "anchored") == nullptr);  // names are case-sensitive
    }
}

// The collision group table kept on Workspace (collision_groups.hpp).
static void test_collision_groups() {
    auto error_of = [](auto&& f) -> std::string {
        try { f(); } catch (const Error& e) { return e.message; }
        return "";
    };
    CollisionGroups g;
    CHECK(g.format().empty());
    CHECK(g.groups().size() == 1 && g.groups()[0].name == "Default" && g.id_of("Nope") == 0);
    g.add("Red");
    g.add("Blue");
    g.add("Red");  // already there: nothing happens
    CHECK(g.groups().size() == 3 && g.id_of("Red") == 1 && g.id_of("Blue") == 2);
    CHECK(g.are_collidable("Red", "Blue") && g.are_collidable("Red", "Red"));
    g.set_collidable("Red", "Blue", false);
    CHECK(!g.are_collidable("Blue", "Red") && !g.collides(1, 2) && !g.collides(2, 1));
    g.set_collidable("Red", "Red", false);
    CHECK(!g.collides(1, 1) && g.collides(1, 0));

    // Round trip through the Workspace text, and bad text.
    CollisionGroups back = CollisionGroups::parse(g.format());
    CHECK(back.format() == g.format() && !back.collides(2, 1));
    CollisionGroups junk = CollisionGroups::parse("nonsense\n40 ff Big\n3 1\n5 ffffffff Has space\n6 0 Has space\n");
    CHECK(junk.groups().size() == 2 && junk.id_of("Has space") == 5);
    // A one-sided mask is made to agree: the pair collides.
    CollisionGroups lopsided = CollisionGroups::parse("0 ffffffff Default\n1 fffffffe A\n");
    CHECK(lopsided.collides(1, 0) && lopsided.collides(0, 1));

    // Removing frees the id; a new group there collides with everything.
    g.remove("Red");
    g.remove("Nope");
    g.add("Green");
    CHECK(g.id_of("Green") == 1 && g.are_collidable("Green", "Blue") && g.are_collidable("Green", "Green"));
    g.rename("Green", "Lime");
    CHECK(g.find("Lime") && !g.find("Green"));

    CHECK(error_of([&] { g.remove("Default"); }) == "Cannot unregister the Default collision group");
    CHECK(error_of([&] { g.rename("Default", "X"); }) == "Cannot rename the Default collision group");
    CHECK(error_of([&] { g.rename("Lime", "Blue"); }) == "Collision group \"Blue\" is already registered");
    CHECK(error_of([&] { g.set_collidable("Lime", "Nope", true); }) == "Collision group \"Nope\" is not registered");
    CHECK(error_of([&] { g.are_collidable("Nope", "Lime"); }) == "Collision group \"Nope\" is not registered");
    CHECK(error_of([&] { g.add(""); }) == "Collision group name cannot be empty");
    CHECK(error_of([&] { g.add("a\nb"); }) == "Collision group name cannot contain a line break");
    CollisionGroups full;
    for (int i = 1; i < CollisionGroups::kMax; ++i) full.add("G" + std::to_string(i));
    CHECK(error_of([&] { full.add("One too many"); }) == "Cannot register more than 32 collision groups");
}

// Lighting's ClockTime and TimeOfDay follow each other, and odd values are
// stored the way Studio stores them (research/studio-observations.md §2).
static void test_lighting_clock() {
    auto l = Instance::create("Lighting", Access::Engine);
    auto clock = [&] { return std::get<double>(l->get("ClockTime")); };
    auto text = [&] { return std::get<std::string>(l->get("TimeOfDay")); };
    CHECK(clock() == 14 && text() == "14:00:00");
    l->set("ClockTime", 6.5);
    CHECK(text() == "06:30:00");
    for (double odd : {24.0, 25.0, -1.0, 1e6, std::nan("")}) {
        l->set("ClockTime", odd);
        CHECK(clock() == 0 && text() == "00:00:00");
    }
    l->set("ClockTime", 12.0001);
    CHECK(clock() == 12);
    const char* cases[][2] = {{"25:61:00", "02:01:00"}, {"-1:00:00", "23:00:00"}, {"7", "07:00:00"},
                              {"12:00", "12:00:00"}, {"08:15:30.9", "08:15:30"}};
    for (auto& c : cases) {
        l->set("TimeOfDay", std::string(c[0]));
        CHECK(text() == c[1]);
    }
    l->set("TimeOfDay", std::string("18:45:00"));
    CHECK(clock() == 18.75);
    CHECK(!throws([&] { l->set("TimeOfDay", std::string("abc")); }).empty());
    CHECK(!throws([&] { l->set("TimeOfDay", std::string("1:2:3:4")); }).empty());
    CHECK(text() == "18:45:00");  // a refused value changes nothing

    // Sun and moon: at latitude 23.5 the path is upright, rising in +X.
    auto near = [](Vector3 v, float x, float y, float z) {
        return std::fabs(v.x - x) < 1e-5f && std::fabs(v.y - y) < 1e-5f && std::fabs(v.z - z) < 1e-5f;
    };
    CHECK(near(sun_direction(6, 23.5), 1, 0, 0));
    CHECK(near(sun_direction(12, 23.5), 0, 1, 0));
    CHECK(near(moon_direction(12, 23.5), 0, -1, 0));
    // At latitude 0 the noon sun leans 23.5 degrees toward -Z.
    CHECK(near(sun_direction(12, 0), 0, std::cos(0.41015237f), -std::sin(0.41015237f)));
}

int main() {
    test_find_property_matches_a_walk();
    test_collision_groups();
    test_lighting_clock();
    // Defaults from the database.
    auto part = Instance::create("Part");
    CHECK(part->name() == "Part");
    CHECK(part->is_a("BasePart") && part->is_a("PVInstance") && part->is_a("Instance"));
    auto size = std::get<Vector3>(part->get("Size"));
    CHECK(size.x == 4 && size.y == 1 && size.z == 2);
    CHECK(std::get<bool>(part->get("Anchored")) == false);
    CHECK(std::get<EnumValue>(part->get("Shape")).value == 1);  // Block
    CHECK(std::get<EnumValue>(part->get("Material")).value == 256);  // Plastic

    // A subclass can give an inherited property its own default (the
    // `Name = value` lines in classes.gbapi), without changing its siblings.
    CHECK(std::get<bool>(Instance::create("TextButton")->get("Active")));
    CHECK(std::get<bool>(Instance::create("TextBox")->get("Active")));
    CHECK(!std::get<bool>(Instance::create("TextLabel")->get("Active")));
    CHECK(std::get<bool>(Instance::create("ScrollingFrame")->get("ClipsDescendants")));
    CHECK(!std::get<bool>(Instance::create("Frame")->get("ClipsDescendants")));
    CHECK(std::get<EnumValue>(Instance::create("TrussPart")->get("TopSurface")).value ==
          enum_value("SurfaceType", "Universal"));
    CHECK(std::get<EnumValue>(Instance::create("CornerWedgePart")->get("TopSurface")).value ==
          enum_value("SurfaceType", "Smooth"));
    // Studio's Part has studs on top and an inlet underneath; a Seat inherits that.
    CHECK(std::get<EnumValue>(Instance::create("Part")->get("TopSurface")).value == enum_value("SurfaceType", "Studs"));
    CHECK(std::get<EnumValue>(Instance::create("Seat")->get("BottomSurface")).value == enum_value("SurfaceType", "Inlet"));
    CHECK(std::get<EnumValue>(Instance::create("UnionOperation")->get("CollisionFidelity")).value ==
          enum_value("CollisionFidelity", "Box"));
    CHECK(std::get<double>(Instance::create("NegateOperation")->get("Transparency")) > 0.09);

    // Enum numbers checked against create.roblox.com enum pages (2026-12-09).
    CHECK(enum_value("Material", "Plastic") == 256);
    CHECK(enum_value("Material", "Water") == 2048);
    CHECK(enum_value("Material", "Cardboard") == 2304);
    CHECK(enum_value("Material", "Rubber") == 2311);
    CHECK(enum_value("SurfaceType", "SmoothNoOutlines") == 10);
    CHECK(enum_value("TextXAlignment", "Left") == 0);
    CHECK(enum_value("TextXAlignment", "Center") == 2);
    CHECK(enum_value("ModelLevelOfDetail", "SLIM") == 4);
    CHECK(enum_value("CollisionFidelity", "Tunable") == 4);
    CHECK(enum_value("RollOffMode", "InverseTapered") == 3);
    CHECK(enum_value("ScrollingDirection", "XY") == 4);
    CHECK(enum_value("Material", "NoSuchItem") == INT_MIN);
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
    part->set("Parent", InstanceRef{model});
    CHECK(part->parent() == model.get());
    CHECK(model->find_first_child("Part") == part.get());
    CHECK(!throws([&] { model->set_parent(part.get()); }).empty());  // cycle
    part->set("Parent", InstanceRef{nullptr});
    CHECK(model->children().empty());

    // Ref properties check the class.
    auto folder = Instance::create("Folder");
    CHECK(!throws([&] { model->set("PrimaryPart", InstanceRef{folder}); }).empty());
    model->set("PrimaryPart", InstanceRef{part});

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
    p2->set("Position", Vector3{1, 2, 3});  // nosave itself, but moves CFrame, which is saved
    auto mod = p2->modified_properties();
    CHECK(mod.size() == 2 && std::string(mod[0]->name) == "Transparency" && std::string(mod[1]->name) == "CFrame");

    // Every creatable class can be built and every default parses.
    const Reflection& r = Reflection::get();
    int created = 0;
    for (const auto& c : Reflection::get().classes()) {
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

    // CFrame, Position and Orientation stay in step on parts.
    {
        auto pt = Instance::create("Part");
        std::vector<std::string> fired;
        pt->changed().connect([&](const std::string& n) { fired.push_back(n); });
        pt->set("Position", Vector3{1, 2, 3});
        CHECK((fired == std::vector<std::string>{"Position", "CFrame"}));
        auto cf = std::get<CFrame>(pt->get("CFrame"));
        CHECK(cf.pos.x == 1 && cf.pos.y == 2 && cf.pos.z == 3);
        fired.clear();
        pt->set("Orientation", Vector3{0, 90, 0});  // a quarter turn about Y
        CHECK((fired == std::vector<std::string>{"Orientation", "CFrame"}));
        cf = std::get<CFrame>(pt->get("CFrame"));
        CHECK(std::fabs(cf.rot[2] - 1.f) < 1e-5f && std::fabs(cf.rot[6] + 1.f) < 1e-5f);
        CHECK(cf.pos.x == 1);  // position untouched
        fired.clear();
        pt->set("CFrame", CFrame{{7, 8, 9}, {1, 0, 0, 0, 1, 0, 0, 0, 1}});
        auto pos = std::get<Vector3>(pt->get("Position"));
        auto ori = std::get<Vector3>(pt->get("Orientation"));
        CHECK(pos.x == 7 && pos.z == 9 && std::fabs(ori.y) < 1e-4f);
        CHECK((fired == std::vector<std::string>{"CFrame", "Position", "Orientation"}));
    }

    // Orientation at and near X = +-90 degrees (gimbal lock). There Y and Z
    // turn about the same axis, so the angles must be read differently or
    // they describe another rotation. Every case is checked by building
    // the rotation again from the angles and comparing matrices.
    {
        using Rot = std::array<float, 9>;
        auto times = [](const Rot& a, const Rot& b) {
            Rot r{};
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
            return r;
        };
        auto transpose = [](const Rot& m) { return Rot{m[0], m[3], m[6], m[1], m[4], m[7], m[2], m[5], m[8]}; };
        // Ry(y) * Rx(x) * Rz(z) worked out in double, angles in radians.
        auto rotation = [](double x, double y, double z) {
            double cx = std::cos(x), sx = std::sin(x), cy = std::cos(y), sy = std::sin(y);
            double cz = std::cos(z), sz = std::sin(z);
            return Rot{float(cy * cz + sy * sx * sz), float(-cy * sz + sy * sx * cz), float(sy * cx),
                       float(cx * sz),                float(cx * cz),                 float(-sx),
                       float(-sy * cz + cy * sx * sz), float(sy * sz + cy * sx * cz), float(cy * cx)};
        };
        auto orientation_of = [](const Rot& rot) {
            auto p = Instance::create("Part");
            p->set("CFrame", CFrame{{0, 0, 0}, rot});
            return std::get<Vector3>(p->get("Orientation"));
        };
        // How far the rotation rebuilt from a part's Orientation is from
        // the rotation it was given (largest difference of any entry).
        auto rebuild_error = [&](const Rot& rot) {
            auto p = Instance::create("Part");
            p->set("Orientation", orientation_of(rot));
            Rot back = std::get<CFrame>(p->get("CFrame")).rot;
            float worst = 0;
            for (int i = 0; i < 9; ++i) worst = std::fmax(worst, std::fabs(back[i] - rot[i]));
            return worst;
        };
        const double pi = 3.14159265358979323846;

        // Known cases with exact matrices, as a place file's axis-aligned
        // rotations are. A quarter turn about X, then about Y as well.
        const Rot quarter_x{1, 0, 0, 0, 0, -1, 0, 1, 0};
        const Rot quarter_y{0, 0, 1, 0, 1, 0, -1, 0, 0};
        Vector3 o = orientation_of(quarter_x);
        CHECK(std::fabs(o.x - 90) < 1e-4f && std::fabs(o.y) < 1e-4f && std::fabs(o.z) < 1e-4f);
        o = orientation_of(times(quarter_y, quarter_x));
        CHECK(std::fabs(o.x - 90) < 1e-4f && std::fabs(o.y - 90) < 1e-4f && std::fabs(o.z) < 1e-4f);
        o = orientation_of(times(quarter_y, transpose(quarter_x)));
        CHECK(std::fabs(o.x + 90) < 1e-4f && std::fabs(o.y - 90) < 1e-4f && std::fabs(o.z) < 1e-4f);
        // At the lock Z is reported as 0 and Y carries the whole turn:
        // (90, 45, 30) is the same rotation as (90, 15, 0).
        o = orientation_of(rotation(pi / 2, pi / 4, pi / 6));
        CHECK(std::fabs(o.x - 90) < 1e-3f && std::fabs(o.y - 15) < 1e-3f && std::fabs(o.z) < 1e-3f);
        o = orientation_of(rotation(-pi / 2, pi / 4, pi / 6));
        CHECK(std::fabs(o.x + 90) < 1e-3f && std::fabs(o.y - 75) < 1e-3f && std::fabs(o.z) < 1e-3f);
        // Just off the lock the angle is kept, not rounded to 90.
        o = orientation_of(rotation(89.99 * pi / 180, 0.5, 0));
        CHECK(std::fabs(o.x - 89.99f) < 1e-3f);
        // Away from the lock nothing changes: angles come back as given.
        o = orientation_of(rotation(30 * pi / 180, 45 * pi / 180, 60 * pi / 180));
        CHECK(std::fabs(o.x - 30) < 1e-3f && std::fabs(o.y - 45) < 1e-3f && std::fabs(o.z - 60) < 1e-3f);

        // Numerical sweep: random yaw and roll at many distances from the
        // lock, on both sides. Half the matrices are the product of two
        // unrelated rotations, so every entry carries float rounding
        // error, as a rotation built up by a tool or a script does.
        unsigned seed = 2024;
        auto random01 = [&] {
            seed = seed * 1664525u + 1013904223u;
            return (seed >> 8) / double(1 << 24);
        };
        float worst = 0;
        for (double gap : {0.0, 1e-7, 1e-6, 1e-5, 3e-5, 1e-4, 1e-3, 5e-3, 1e-2, 2e-2, 0.1, 0.7, 1.5}) {
            for (int i = 0; i < 400; ++i) {
                double x = (i % 2 ? 1 : -1) * (pi / 2 - gap);
                double y = random01() * 2 * pi - pi, z = random01() * 2 * pi - pi;
                Rot rot = rotation(x, y, z);
                if (i % 4 < 2) {
                    Rot other = rotation(random01() * 3 - 1.5, random01() * 6 - 3, random01() * 6 - 3);
                    rot = times(other, times(transpose(other), rot));
                }
                worst = std::fmax(worst, rebuild_error(rot));
            }
        }
        CHECK(worst < 1e-4f);
    }

    // BrickColor and Color stay in step on parts.
    {
        auto brick = Instance::create("Part");
        CHECK(std::get<BrickColor>(brick->get("BrickColor")).number == 194);
        std::vector<std::string> fired;
        brick->changed().connect([&](const std::string& n) { fired.push_back(n); });
        brick->set("BrickColor", BrickColor{1004});  // Really red
        auto c = std::get<Color3>(brick->get("Color"));
        CHECK(c.r == 1.f && c.g == 0.f && c.b == 0.f);
        CHECK((fired == std::vector<std::string>{"BrickColor", "Color"}));
        // Color keeps its exact value; BrickColor moves to the nearest entry.
        fired.clear();
        brick->set("Color", Color3{0.05f, 0.4f, 0.7f});
        c = std::get<Color3>(brick->get("Color"));
        CHECK(c.r == 12 / 255.f && c.g == 102 / 255.f && c.b == 178 / 255.f);  // stored as 8 bits
        CHECK(std::get<BrickColor>(brick->get("BrickColor")).number == 23);  // Bright blue
        CHECK((fired == std::vector<std::string>{"BrickColor", "Color"}));  // Studio's order
        // A small Color change that keeps the same nearest entry fires once.
        fired.clear();
        brick->set("Color", Color3{0.06f, 0.4f, 0.7f});
        CHECK((fired == std::vector<std::string>{"Color"}));
        // Writing the current BrickColor again resets a custom Color to it.
        CHECK(std::get<BrickColor>(brick->get("BrickColor")).number == 23);
        fired.clear();
        brick->set("BrickColor", BrickColor{23});
        c = std::get<Color3>(brick->get("Color"));
        CHECK(c.r == 13 / 255.f && c.g == 105 / 255.f && c.b == 172 / 255.f);
        CHECK((fired == std::vector<std::string>{"Color"}));
        brick->set("BrickColor", BrickColor{23});  // now nothing changes
        CHECK(fired.size() == 1);
        // A handler that frees the part between the two events is safe.
        {
            auto holder = Instance::create("Model");
            auto doomed = Instance::create("Part");
            doomed->set_parent(holder.get());
            Instance* raw = doomed.get();
            doomed.reset();  // the model is the only owner now
            raw->property_changed_signal("BrickColor").connect([raw] { raw->set_parent(nullptr); });
            raw->set("BrickColor", BrickColor{1004});  // also changes Color
            CHECK(holder->children().empty());
        }
        // Unknown numbers become the default, as BrickColor.new does.
        brick->set("BrickColor", BrickColor{99999});
        CHECK(std::get<BrickColor>(brick->get("BrickColor")).number == 194);
        // That also reset Color, so nothing differs from the defaults. (Color
        // is what gets saved; BrickColor is !nosave.)
        CHECK(brick->modified_properties().size() == 0);
        // Palette lookups.
        CHECK(brick_colors().size() == 208 && find_brick_color(1) && !find_brick_color(4));
        CHECK(nearest_brick_color(Color3{1, 0, 0}).number == 1004);
        // Studio probe cases (research/studio-observations.md): Manhattan
        // distance over all 208 colours, so off-palette colours can win.
        auto rgb = [](int r, int g, int b) { return Color3{r / 255.f, g / 255.f, b / 255.f}; };
        CHECK(nearest_brick_color(rgb(0, 0, 51)).number == 149);
        CHECK(nearest_brick_color(rgb(51, 0, 102)).number == 268);
        CHECK(nearest_brick_color(rgb(0, 0, 0)).number == 1003);
        // Part colours are stored as 8 bits: floor(x * 255) wrapped mod 256.
        struct Case { Color3 set; int r, g, b, brick; };
        const Case cases[] = {
            {{-1, 0, 0.5f}, 1, 0, 127, 1011},
            {{2, 1.5f, 1}, 254, 126, 255, 330},
            {{0.1234567f, 0.5f, 0.9999f}, 31, 127, 254, 315},
            {{std::nanf(""), 0, 0}, 0, 0, 0, 1003},
            {rgb(13, 200, 77), 13, 200, 77, 28},
        };
        for (const Case& k : cases) {
            brick->set("Color", k.set);
            Color3 got = std::get<Color3>(brick->get("Color"));
            CHECK(got.r == k.r / 255.f && got.g == k.g / 255.f && got.b == k.b / 255.f);
            CHECK(std::get<BrickColor>(brick->get("BrickColor")).number == k.brick);
        }
        // Other Color3 properties keep the full float.
        auto light = Instance::create("PointLight");
        light->set("Color", Color3{2, 0.5f, -1});
        CHECK(std::get<Color3>(light->get("Color")).r == 2);
    }

    // Engine errors are std::exceptions, so generic handlers catch them.
    try {
        part->get("Bogus");
        CHECK(false);
    } catch (const std::exception& e) {
        CHECK(std::string(e.what()) == "Bogus is not a valid member of Part");
        CHECK(dynamic_cast<const Error*>(&e) != nullptr);
    }

    // Values stored the way Studio stores them.
    {
        auto p = Instance::create("Part");
        p->set("Name", std::string(150, 'a'));
        CHECK(p->name().size() == 100);
        p->set("Name", std::string("ab\0cd", 5));
        CHECK(p->name() == "ab");
        // 99 ASCII bytes then a 2-byte character: cut before it, not inside it.
        p->set("Name", std::string(99, 'a') + "\xc3\xa9");
        CHECK(p->name().size() == 99);
        p->set("Name", std::string(150, '\x80'));  // invalid UTF-8: cut at 100, not to empty
        CHECK(p->name().size() == 100);
        p->set("Name", std::string("Part"));
        CHECK(throws([&] { p->set_parent(p.get()); }) == "Attempt to set Part as its own parent");
    }

    // References are weak: a freed instance reads as nil, never as a
    // dangling pointer (ASan would catch one here).
    {
        auto holder = Instance::create("Model");
        auto target = Instance::create("Part");
        holder->set("PrimaryPart", InstanceRef{target});
        CHECK(std::get<InstanceRef>(holder->get("PrimaryPart")).get() == target.get());
        target.reset();  // last owner gone, as when the Luau collector frees it
        Value v = holder->get("PrimaryPart");
        CHECK(std::get<InstanceRef>(v).get() == nullptr && !std::get<InstanceRef>(v));
        CHECK(values_equal(v, InstanceRef{}));  // a freed ref equals nil
        CHECK(holder->modified_properties().empty());
    }

    // A child kept alive elsewhere outlives its parent and is detached.
    {
        auto root = Instance::create("Folder");
        auto kept = Instance::create("Folder");
        kept->set_parent(root.get());
        root.reset();
        CHECK(kept->parent() == nullptr);
        CHECK(std::get<InstanceRef>(kept->get("Parent")).get() == nullptr);
    }

    // Depth limit, and freeing a deep tree does not recurse.
    {
        auto root = Instance::create("Folder");
        Instance* tip = root.get();
        for (int i = 0; i < kMaxTreeDepth - 1; ++i) {
            auto f = Instance::create("Folder");
            f->set_parent(tip);
            tip = f.get();
        }  // tip is on the last allowed level
        auto extra = Instance::create("Folder");
        CHECK(!throws([&] { extra->set_parent(tip); }).empty());
        CHECK(extra->parent() == nullptr);
        // Moving a subtree checks its height too.
        auto a = Instance::create("Folder");
        auto b = Instance::create("Folder");
        b->set_parent(a.get());
        CHECK(!throws([&] { a->set_parent(tip->parent()); }).empty());
        CHECK(throws([&] { a->set_parent(tip->parent()->parent()); }).empty());
        root.reset();  // frees all kMaxTreeDepth levels without recursing
    }
    {
        // Built from the leaf upward: every step reparents the whole chain
        // so far, which exercises the subtree height check.
        std::shared_ptr<Instance> chain = Instance::create("Folder");
        for (int i = 0; i < kMaxTreeDepth - 2; ++i) {
            auto up = Instance::create("Folder");
            chain->set_parent(up.get());
            chain = up;
        }
        CHECK(throws([&] { Instance::create("Folder")->set_parent(chain.get()); }).empty());
        chain.reset();  // frees all kMaxTreeDepth levels
    }

    std::printf("created %d classes; %d failure(s)\n", created, failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
