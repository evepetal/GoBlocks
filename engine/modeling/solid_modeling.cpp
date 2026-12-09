// Union, Intersect, Negate and Separate on instances. The geometry itself is
// done by engine/geometry; this file decides which parts go in, where the
// result sits and which properties it inherits.
#include "solid_modeling.hpp"

#include <cmath>
#include <variant>

#include "../geometry/cframe_math.hpp"

namespace goblocks::modeling {
namespace {

using geometry::PartShape;
using geometry::Solid;

OperationResult failed(std::string message) {
    OperationResult r;
    r.error = std::move(message);
    return r;
}
OperationResult made(std::shared_ptr<Instance> result, Instance* main_part) {
    OperationResult r;
    r.result = std::move(result);
    r.main_part = main_part;
    return r;
}

// Properties the result copies from the main part. Shape, size and place
// come from the geometry instead.
constexpr const char* kCarriedOver[] = {
    "Color",     "Material",   "MaterialVariant", "Transparency",   "Reflectance",
    "CastShadow", "Anchored",  "Massless",        "RootPriority",   "CanCollide",
    "CanTouch",  "CanQuery",   "CollisionGroup",  "CustomPhysicalProperties", "Locked",
};

template <class T>
T get(const Instance& i, const char* prop) {
    return std::get<T>(i.get(prop, Access::Engine));
}

bool is_operation(const Instance& i) { return i.is_a("PartOperation"); }
bool is_negated(const Instance& i) { return i.is_a("NegateOperation"); }

std::optional<PartShape> shape_of(const Instance& i) {
    if (i.is_a("WedgePart")) return PartShape::Wedge;
    if (i.is_a("CornerWedgePart")) return PartShape::CornerWedge;
    if (i.is_a("TrussPart")) return PartShape::Block;
    if (i.is_a("Part")) return static_cast<PartShape>(get<EnumValue>(i, "Shape").value);
    return std::nullopt;
}

// Size / original size per axis, guarding against a zero original.
Vector3 scale_since_made(const Instance& op, const OperationData& data) {
    Vector3 now = get<Vector3>(op, "Size");
    auto ratio = [](float a, float b) { return b != 0 ? a / b : 1.0f; };
    return {ratio(now.x, data.original_size.x), ratio(now.y, data.original_size.y),
            ratio(now.z, data.original_size.z)};
}

// The part as a solid in world space, or an error message.
std::variant<Solid, std::string> solid_of(const Instance& part) {
    // Scripts can make NaN or infinite values (a divide by zero); refuse
    // them here with a message rather than build geometry from them.
    if (part.is_a("BasePart") &&
        (!geometry::is_finite(get<Vector3>(part, "Size")) || !geometry::is_finite(get<CFrame>(part, "CFrame"))))
        return part.name() + " has an invalid position or size.";
    if (is_operation(part)) {
        auto data = operation_data(part);
        if (!data) return part.name() + " has no geometry to work with.";
        Solid s = data->solid.transformed(get<CFrame>(part, "CFrame"), scale_since_made(part, *data));
        if (!s.is_valid()) return part.name() + " has an invalid position or size.";
        if (get<bool>(part, "UsePartColor")) s = s.recolored(get<Color3>(part, "Color"));
        return s;
    }
    if (auto shape = shape_of(part))
        return Solid::from_part(*shape, get<Vector3>(part, "Size"), get<CFrame>(part, "CFrame"),
                                get<Color3>(part, "Color"));
    return part.name() + " (" + std::string(part.class_name()) + ") cannot be used in solid modeling.";
}

void copy_carried_properties(const Instance& from, Instance& to) {
    const Reflection& r = Reflection::get();
    for (const char* prop : kCarriedOver)
        if (r.find_property(to.class_info(), prop) && r.find_property(from.class_info(), prop))
            to.set(prop, from.get(prop, Access::Engine), Access::Engine);
}

// Builds the operation instance around a world-space solid. It sits at the
// centre of the solid's bounding box, turned like the main part, so a union
// of rotated parts keeps their rotation instead of snapping to the world axes.
std::shared_ptr<Instance> make_operation(const char* class_name, const Instance& main, const Solid& world,
                                         std::vector<std::shared_ptr<Instance>> sources) {
    CFrame main_cf = get<CFrame>(main, "CFrame");
    Solid::Box box = world.bounds_in(main_cf);
    CFrame cf = geometry::multiply(main_cf, geometry::translation(box.centre));

    auto op = Instance::create(class_name, Access::Engine);
    copy_carried_properties(main, *op);
    op->set("Size", box.size, Access::Engine);
    op->set("CFrame", cf, Access::Engine);
    op->set("TriangleCount", int64_t{world.triangle_count()}, Access::Engine);

    auto data = std::make_shared<OperationData>(OperationData{
        world.transformed(geometry::inverse(cf)), box.size, cf, std::move(sources)});
    set_operation_data(*op, std::move(data));
    return op;
}

OperationResult combine_parts(geometry::Combine how, const std::vector<Instance*>& parts, int limit) {
    if (parts.size() < 2) return failed("Select at least two parts.");
    std::vector<geometry::CombineInput> inputs;
    std::vector<std::shared_ptr<Instance>> sources;
    Instance* main = nullptr;
    for (Instance* p : parts) {
        auto solid = solid_of(*p);
        if (auto* msg = std::get_if<std::string>(&solid)) return failed(*msg);
        inputs.push_back({std::get<Solid>(solid), is_negated(*p)});
        sources.push_back(clone(*p));
        if (!main && !is_negated(*p)) main = p;
    }
    auto combined = geometry::combine(how, inputs, limit);
    if (!combined.solid) return failed(combined.error);

    bool is_union = how == geometry::Combine::Union;
    auto op = make_operation(is_union ? "UnionOperation" : "IntersectOperation", *main, *combined.solid,
                             std::move(sources));
    op->set("Name", std::string(is_union ? "Union" : "Intersect"), Access::Engine);
    return made(op, main);
}

// A copy of one of an operation's sources, moved and resized the way the
// operation has been since it was made.
std::shared_ptr<Instance> restore_source(const Instance& source, const OperationData& data,
                                         const CFrame& op_cf, Vector3 scale) {
    using namespace geometry;
    CFrame local = multiply(inverse(data.original_cframe), get<CFrame>(source, "CFrame"));
    local.pos = scaled(local.pos, scale);
    // Each axis of the part stretches by how much the operation's scale
    // stretches that axis's direction; exact when they line up.
    Vector3 size = get<Vector3>(source, "Size");
    auto stretch = [&](int col) {
        Vector3 axis{local.rot[col], local.rot[3 + col], local.rot[6 + col]};
        return length(scaled(axis, scale));
    };
    size = {size.x * stretch(0), size.y * stretch(1), size.z * stretch(2)};

    auto out = clone(source);
    out->set("CFrame", multiply(op_cf, local), Access::Engine);
    out->set("Size", size, Access::Engine);
    return out;
}

}  // namespace

OperationResult union_parts(const std::vector<Instance*>& parts, int triangle_limit) {
    return combine_parts(geometry::Combine::Union, parts, triangle_limit);
}

OperationResult intersect_parts(const std::vector<Instance*>& parts, int triangle_limit) {
    return combine_parts(geometry::Combine::Intersect, parts, triangle_limit);
}

OperationResult negate(Instance& part) {
    if (is_negated(part)) {  // un-negate: hand back what was negated
        auto data = operation_data(part);
        if (!data || data->sources.size() != 1) return failed(part.name() + " has no part to restore.");
        return made(restore_source(*data->sources[0], *data, get<CFrame>(part, "CFrame"),
                                   scale_since_made(part, *data)),
                    &part);
    }
    auto solid = solid_of(part);
    if (auto* msg = std::get_if<std::string>(&solid)) return failed(*msg);
    auto op = make_operation("NegateOperation", part, std::get<Solid>(solid), {clone(part)});
    op->set("Name", part.name(), Access::Engine);
    return made(op, &part);
}

SeparateResult separate(const Instance& operation) {
    if (!operation.is_a("UnionOperation") && !operation.is_a("IntersectOperation"))
        return {{}, "Only unions and intersections can be separated."};
    auto data = operation_data(operation);
    if (!data) return {{}, operation.name() + " has no parts to separate into."};
    SeparateResult out;
    CFrame cf = get<CFrame>(operation, "CFrame");
    Vector3 scale = scale_since_made(operation, *data);
    for (const auto& source : data->sources) out.parts.push_back(restore_source(*source, *data, cf, scale));
    return out;
}

std::optional<geometry::Mesh> mesh_for(const Instance& part) {
    if (is_operation(part)) {
        auto data = operation_data(part);
        if (!data) return std::nullopt;
        Solid local = data->solid.transformed({}, scale_since_made(part, *data));
        if (!local.is_valid()) return std::nullopt;
        std::optional<Color3> one_color;
        if (get<bool>(part, "UsePartColor")) one_color = get<Color3>(part, "Color");
        float angle = static_cast<float>(get<double>(part, "SmoothingAngle"));
        return local.to_mesh(angle, one_color);
    }
    if (auto shape = shape_of(part)) {
        Vector3 size = get<Vector3>(part, "Size");
        if (!geometry::is_finite(size)) return std::nullopt;
        return geometry::make_part_mesh(*shape, size, get<Color3>(part, "Color"));
    }
    return std::nullopt;
}

std::shared_ptr<Instance> clone(const Instance& original) {
    auto copy = Instance::create(original.class_name(), Access::Engine);
    for (const api::PropInfo* p : original.modified_properties())
        copy->set(p->name, original.get(p->name, Access::Engine), Access::Engine);
    if (is_operation(original))  // derived, so not in modified_properties, but still true of the copy
        copy->set("TriangleCount", original.get("TriangleCount", Access::Engine), Access::Engine);
    for (const auto& [name, value] : original.attributes()) copy->set_attribute(name, value);
    for (const auto& child : original.children()) clone(*child)->set_parent(copy.get());
    if (auto data = operation_data(original)) set_operation_data(*copy, data);  // immutable, so shared
    return copy;
}

}  // namespace goblocks::modeling
