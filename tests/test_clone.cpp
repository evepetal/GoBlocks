// Tests for Instance::clone and the engine-data slot.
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

struct TestData : EngineData {
    int value = 0;
};

int main() {
    // A model with two parts; PrimaryPart points inside, another ref outside.
    auto outside = Instance::create("Part");
    auto model = Instance::create("Model");
    model->set("Name", std::string("Car"));
    auto body = Instance::create("Part");
    body->set("Name", std::string("Body"));
    body->set("Transparency", 0.5);
    body->set("Position", Vector3{1, 2, 3});  // nosave, copied anyway
    body->set_attribute("Speed", 16.0);
    body->set_parent(model.get());
    auto wheel = Instance::create("Part");
    wheel->set("Name", std::string("Wheel"));
    wheel->set_parent(model.get());
    model->set("PrimaryPart", InstanceRef{body});
    auto value = Instance::create("ObjectValue");
    value->set("Value", InstanceRef{outside});
    value->set_parent(model.get());
    auto data = std::make_shared<TestData>();
    data->value = 7;
    body->set_engine_data(data);
    body->preserved_data().original_class = "Kept";

    int fired = 0;
    model->changed().connect([&](const std::string&) { ++fired; });

    auto copy = model->clone();
    CHECK(copy && copy.get() != model.get());
    CHECK(copy->parent() == nullptr);
    CHECK(copy->name() == "Car" && copy->id() != model->id());
    CHECK(copy->children().size() == 3);
    Instance* body_copy = copy->find_first_child("Body");
    CHECK(body_copy && body_copy != body.get() && body_copy->parent() == copy.get());
    CHECK(copy->children()[0]->name() == "Body" && copy->children()[1]->name() == "Wheel");  // order kept
    CHECK(std::get<double>(body_copy->get("Transparency")) == 0.5);
    auto pos = std::get<Vector3>(body_copy->get("Position"));
    CHECK(pos.x == 1 && pos.y == 2 && pos.z == 3);
    CHECK(std::get<double>(body_copy->get_attribute("Speed")) == 16.0);
    // Refs inside the copy move to the copies; refs outside stay.
    CHECK(std::get<InstanceRef>(copy->get("PrimaryPart")).get() == body_copy);
    Instance* value_copy = copy->find_first_child("ObjectValue");
    CHECK(std::get<InstanceRef>(value_copy->get("Value")).get() == outside.get());
    // Engine data is shared; preserved data is copied.
    CHECK(body_copy->engine_data() == body->engine_data());
    CHECK(body_copy->preserved() && body_copy->preserved()->original_class == "Kept");
    // Connections are not copied, and copying fires nothing on the original.
    copy->set("Name", std::string("Other"));
    CHECK(fired == 0);
    CHECK(model->name() == "Car");

    // Archivable: scripts skip it, the engine copies everything.
    wheel->set("Archivable", false);
    CHECK(model->clone()->children().size() == 2);
    CHECK(model->clone(Access::Engine)->children().size() == 3);
    model->set("Archivable", false);
    CHECK(model->clone() == nullptr);
    CHECK(model->clone(Access::Engine) != nullptr);

    // The engine-data slot dies with its instance.
    std::weak_ptr<const EngineData> watch = data;
    data.reset();
    body.reset();
    copy.reset();
    model.reset();
    CHECK(watch.expired());

    // A deep chain copies without recursion.
    auto root = Instance::create("Folder");
    Instance* tip = root.get();
    for (int i = 0; i < kMaxTreeDepth - 1; ++i) {
        auto f = Instance::create("Folder");
        f->set_parent(tip);
        tip = f.get();
    }
    auto deep = root->clone();
    int depth = 1;
    for (Instance* i = deep.get(); !i->children().empty(); i = i->children()[0].get()) ++depth;
    CHECK(depth == kMaxTreeDepth);

    std::printf("clone: %d failure(s)\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
