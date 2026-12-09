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

    auto data = std::make_shared<OperationData>(world.transformed(geometry::inverse(cf)), box.size,
                                                cf, std::move(sources));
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
        sources.push_back(p->clone(Access::Engine));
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

    auto out = source.clone(Access::Engine);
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
    auto op = make_operation("NegateOperation", part, std::get<Solid>(solid), {part.clone(Access::Engine)});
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

RebuildResult rebuild_operation_data(const Instance& operation, std::vector<std::shared_ptr<Instance>> sources,
                                     Vector3 original_size, const CFrame& original_cframe, int triangle_limit) {
    // The world-space result the operation had when it was made: its
    // sources are stored where they were then.
    auto world = [&]() -> std::variant<Solid, std::string> {
        if (operation.is_a("NegateOperation")) {
            if (sources.size() != 1) return std::string("a negated part needs exactly one source part");
            return solid_of(*sources[0]);
        }
        bool is_union = operation.is_a("UnionOperation");
        if (!is_union && !operation.is_a("IntersectOperation"))
            return std::string(operation.class_name()) + " is not a solid modelling operation";
        std::vector<geometry::CombineInput> inputs;
        for (const auto& source : sources) {
            auto solid = solid_of(*source);
            if (auto* msg = std::get_if<std::string>(&solid)) return *msg;
            inputs.push_back({std::get<Solid>(solid), is_negated(*source)});
        }
        auto combined = geometry::combine(is_union ? geometry::Combine::Union : geometry::Combine::Intersect,
                                          inputs, triangle_limit);
        if (!combined.solid) return combined.error;
        return *combined.solid;
    }();

    RebuildResult out;
    std::optional<Solid> local;
    if (auto* solid = std::get_if<Solid>(&world)) {
        local = solid->transformed(geometry::inverse(original_cframe));
    } else {
        out.error = std::get<std::string>(world);
        // A stand-in box keeps the operation visible and its sources safe.
        local = Solid::from_part(PartShape::Block, original_size, CFrame{}, get<Color3>(operation, "Color"));
    }
    out.data = std::make_shared<OperationData>(*local, original_size, original_cframe, std::move(sources));
    return out;
}

std::optional<geometry::Mesh> mesh_for(const Instance& part, double tolerance) {
    if (is_operation(part)) {
        auto data = operation_data(part);
        if (!data) return std::nullopt;
        Solid local = data->solid.transformed({}, scale_since_made(part, *data));
        if (!local.is_valid()) return std::nullopt;
        // Simplified at the current size, so the tolerance is in real studs.
        // If simplifying ever left nothing, draw full detail instead.
        if (tolerance > 0) {
            Solid simple = local.simplified(tolerance);
            if (simple.is_valid() && !simple.is_empty()) local = simple;
        }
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

}  // namespace goblocks::modeling
