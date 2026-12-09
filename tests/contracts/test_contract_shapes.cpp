// Contract: engine/modeling gives a valid mesh for every part shape and for
// a union (see tests/contracts/README.md). The renderer draws these meshes
// and physics builds collision shapes from the same parts, so both rely on
// every triangle pointing at real vertices with finite positions and unit
// normals.
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>

#include "engine/core/instance.hpp"
#include "engine/core/reflection.hpp"
#include "engine/geometry/mesh.hpp"
#include "engine/modeling/solid_modeling.hpp"
#include "tests/check.hpp"

using namespace goblocks;

static bool finite(Vector3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

static void check_mesh(const std::optional<geometry::Mesh>& mesh, const char* what) {
    if (!mesh) {
        std::fprintf(stderr, "FAIL %s: no mesh\n", what);
        ++failures;
        return;
    }
    CHECK(mesh->triangle_count() > 0);
    CHECK(mesh->indices.size() % 3 == 0);
    CHECK(mesh->normals.size() == mesh->positions.size());
    for (uint32_t index : mesh->indices) CHECK(index < mesh->positions.size());
    for (Vector3 p : mesh->positions) CHECK(finite(p));
    for (Vector3 n : mesh->normals) {
        double length = std::sqrt(double(n.x) * n.x + double(n.y) * n.y + double(n.z) * n.z);
        CHECK(std::fabs(length - 1.0) < 1e-3);
    }
}

int main() {
    const api::EnumInfo* shapes = Reflection::get().find_enum("PartType");
    CHECK(shapes != nullptr);
    for (uint16_t i = 0; shapes && i < shapes->count; ++i) {
        auto part = Instance::create("Part", Access::Engine);
        part->set("Shape", EnumValue{"PartType", shapes->items[i].value}, Access::Engine);
        check_mesh(modeling::mesh_for(*part), shapes->items[i].name);
    }

    auto a = Instance::create("Part", Access::Engine);
    auto b = Instance::create("Part", Access::Engine);
    b->set("CFrame", CFrame{{1, 0, 0}}, Access::Engine);
    modeling::OperationResult u = modeling::union_parts({a.get(), b.get()});
    CHECK(u.result != nullptr);
    if (u.result) check_mesh(modeling::mesh_for(*u.result), "union");
    return failures;
}
