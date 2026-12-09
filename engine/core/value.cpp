// Comparing property values: used to skip change events and to find which
// properties differ from their defaults.
#include "value.hpp"

#include <algorithm>
#include <cmath>

namespace goblocks {

bool values_equal(const Value& a, const Value& b, double tolerance) {
    if (a.index() != b.index()) return false;
    return std::visit(
        [&](const auto& x) -> bool {
            using X = std::decay_t<decltype(x)>;
            const auto& y = std::get<X>(b);
            if constexpr (std::is_same_v<X, Nil>) return true;
            else if constexpr (std::is_same_v<X, bool> || std::is_same_v<X, int64_t> ||
                               std::is_same_v<X, std::string>) return x == y;
            else if constexpr (std::is_same_v<X, double>) return std::fabs(x - y) <= tolerance;
            else if constexpr (std::is_same_v<X, Color3>) return x.r == y.r && x.g == y.g && x.b == y.b;
            else if constexpr (std::is_same_v<X, Vector2>) return x.x == y.x && x.y == y.y;
            else if constexpr (std::is_same_v<X, Vector3>) return x.x == y.x && x.y == y.y && x.z == y.z;
            else if constexpr (std::is_same_v<X, UDim>) return x.scale == y.scale && x.offset == y.offset;
            else if constexpr (std::is_same_v<X, UDim2>)
                return x.x.scale == y.x.scale && x.x.offset == y.x.offset &&
                       x.y.scale == y.y.scale && x.y.offset == y.y.offset;
            else if constexpr (std::is_same_v<X, Rect>)
                return x.min.x == y.min.x && x.min.y == y.min.y && x.max.x == y.max.x && x.max.y == y.max.y;
            else if constexpr (std::is_same_v<X, BrickColor>) return x.number == y.number;
            else if constexpr (std::is_same_v<X, Faces>) return x.mask == y.mask;
            else if constexpr (std::is_same_v<X, CFrame>)
                return x.pos.x == y.pos.x && x.pos.y == y.pos.y && x.pos.z == y.pos.z && x.rot == y.rot;
            else if constexpr (std::is_same_v<X, std::optional<PhysicalProperties>>)
                return x.has_value() == y.has_value() &&
                       (!x || (x->density == y->density && x->friction == y->friction &&
                               x->elasticity == y->elasticity));
            else if constexpr (std::is_same_v<X, EnumValue>) return x.value == y.value;
            else if constexpr (std::is_same_v<X, InstanceRef>) return x.get() == y.get();  // freed == nil
            else if constexpr (std::is_same_v<X, NumberRange>) return x.min == y.min && x.max == y.max;
            else if constexpr (std::is_same_v<X, NumberSequence>)
                return std::equal(x.keys.begin(), x.keys.end(), y.keys.begin(), y.keys.end(), [](auto& k, auto& l) {
                    return k.time == l.time && k.value == l.value && k.envelope == l.envelope;
                });
            else if constexpr (std::is_same_v<X, ColorSequence>)
                return std::equal(x.keys.begin(), x.keys.end(), y.keys.begin(), y.keys.end(), [](auto& k, auto& l) {
                    return k.time == l.time && k.value.r == l.value.r && k.value.g == l.value.g &&
                           k.value.b == l.value.b;
                });
            else return false;
        },
        a);
}

}  // namespace goblocks
