// Contract: engine/formats saves and reopens every saved property of every
// class in the database (see tests/contracts/README.md).
//
// For each class that can be created, the test gives every saved property a
// value other than its default, saves all the instances in one native XML
// model, opens the file again and compares. A class or property added to
// api/*.gbapi with a type the file format cannot carry fails here.
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "engine/core/instance.hpp"
#include "engine/core/instance_id.hpp"
#include "engine/core/reflection.hpp"
#include "engine/formats/files.hpp"
#include "tests/check.hpp"

using namespace goblocks;

// A value of the property's type that differs from the usual defaults.
// Returns Nil for types the test cannot pick a value for (references).
static Value non_default(const api::PropInfo& p, const Reflection& r) {
    switch (p.type) {
    case api::ValueType::Bool: {
        Value d = r.default_value(p);
        return !(std::holds_alternative<bool>(d) && std::get<bool>(d));
    }
    case api::ValueType::Int: return int64_t{7};
    case api::ValueType::Float:
    case api::ValueType::Double: return 0.75;
    case api::ValueType::String:
    case api::ValueType::Source:
    case api::ValueType::Content: return std::string("contract test");
    case api::ValueType::Color3: return Color3{0.25f, 0.5f, 0.75f};
    case api::ValueType::BrickColor: return BrickColor{21};
    case api::ValueType::Vector2: return Vector2{1.5f, 2.5f};
    case api::ValueType::Vector3: return Vector3{1.5f, 2.5f, 3.5f};
    case api::ValueType::CFrame: return CFrame{{1, 2, 3}, {0, 0, 1, 0, 1, 0, -1, 0, 0}};
    case api::ValueType::UDim: return UDim{0.5f, 3};
    case api::ValueType::UDim2: return UDim2{{0.5f, 3}, {0.25f, 4}};
    case api::ValueType::Rect: return Rect{{1, 2}, {3, 4}};
    case api::ValueType::Faces: return Faces{0b000101};
    case api::ValueType::NumberRange: return NumberRange{1.5f, 2.5f};
    case api::ValueType::NumberSequence: return NumberSequence{{{0, 1, 0.5f}, {0.25f, 2, 0}, {1, 3, 0}}};
    case api::ValueType::ColorSequence: return ColorSequence{{{0, {1, 0, 0}}, {0.5f, {0, 1, 0}}, {1, {0, 0, 1}}}};
    case api::ValueType::PhysicalProperties:
        return std::optional<PhysicalProperties>(PhysicalProperties{1.5f, 0.4f, 0.2f, 1, 1});
    case api::ValueType::Enum: {
        const api::EnumInfo* e = r.find_enum(p.type_arg);
        if (!e || e->count < 2) return Nil{};
        return EnumValue{e->name, e->items[1].value};
    }
    case api::ValueType::Ref: return Nil{};
    }
    return Nil{};
}

static bool saved(const api::PropInfo& p) {
    return !(p.flags & api::NoSave) && std::string_view(p.name) != "Parent";
}

// Archivable = false means "do not save this instance", so it stays true.
static bool changeable(const api::PropInfo& p) {
    return saved(p) && std::string_view(p.name) != "Archivable";
}

int main() {
    namespace fs = std::filesystem;
    const Reflection& r = Reflection::get();
    auto model = Instance::create("Model", Access::Engine);

    int classes = 0, values = 0;
    for (const api::ClassInfo& c : r.classes()) {
        if (c.flags & (api::Abstract | api::NoCreate)) continue;
        auto inst = Instance::create(c.name, Access::Engine);
        for (const api::PropInfo* p : r.properties(c)) {
            if (!changeable(*p)) continue;
            Value v = non_default(*p, r);
            if (std::holds_alternative<Nil>(v)) continue;
            // Some properties refuse some values (a minimum Size, a fixed
            // range); keeping the default is fine for those.
            try { inst->set(p->name, v, Access::Engine); ++values; } catch (const PropertyError&) {}
        }
        inst->set_parent(model.get());
        ++classes;
    }

    fs::path dir = fs::temp_directory_path() / ("goblocks-contract-" + InstanceId::generate().to_string());
    fs::create_directories(dir);
    Instance* roots[] = {model.get()};
    formats::save_file(dir / "all-classes.gbmx", roots);
    formats::LoadResult loaded = formats::open_file(dir / "all-classes.gbmx");
    fs::remove_all(dir);

    CHECK(loaded.roots.size() == 1);
    if (loaded.roots.size() != 1) return failures;
    const auto& before = model->children();
    const auto& after = loaded.roots[0]->children();
    CHECK(before.size() == after.size());
    for (size_t i = 0; i < before.size() && i < after.size(); ++i) {
        const Instance& a = *before[i];
        const Instance& b = *after[i];
        CHECK(a.class_name() == b.class_name());
        const api::ClassInfo* c = r.find_class(a.class_name());
        for (const api::PropInfo* p : r.properties(*c)) {
            if (!saved(*p) || p->type == api::ValueType::Ref) continue;
            if (!values_equal(a.get(p->name, Access::Engine), b.get(p->name, Access::Engine), 1e-4)) {
                std::fprintf(stderr, "FAIL %.*s.%s did not survive save and open\n",
                             int(a.class_name().size()), a.class_name().data(), p->name);
                ++failures;
            }
        }
    }
    std::printf("contract_files: %d classes, %d non-default values, %d failures\n", classes, values, failures);
    return failures;
}
