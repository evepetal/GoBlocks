// Property values for the GoBlocks object model.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

namespace goblocks {

class Instance;

struct Color3 { float r = 0, g = 0, b = 0; };          // 0..1 per channel
struct Vector2 { float x = 0, y = 0; };
struct Vector3 { float x = 0, y = 0, z = 0; };
struct UDim { float scale = 0; int32_t offset = 0; };
struct UDim2 { UDim x, y; };
struct Rect { Vector2 min, max; };
struct BrickColor { int32_t number = 194; };
struct Faces { uint8_t mask = 0; };                     // bit per NormalId
struct CFrame {                                         // position + 3x3 rotation
    Vector3 pos;
    std::array<float, 9> rot{1, 0, 0, 0, 1, 0, 0, 0, 1};
};
struct PhysicalProperties {
    float density = 0.7f, friction = 0.3f, elasticity = 0.5f,
          friction_weight = 1, elasticity_weight = 1;
};
struct EnumValue { const char* enum_name = nullptr; int32_t value = 0; };
struct InstanceRef { Instance* ptr = nullptr; };
struct Nil {};

using Value = std::variant<
    Nil, bool, int64_t, double, std::string, Color3, Vector2, Vector3, UDim,
    UDim2, Rect, BrickColor, Faces, CFrame, std::optional<PhysicalProperties>,
    EnumValue, InstanceRef>;

// True when two values hold the same type and the same contents. Doubles
// differ by at most `tolerance`. Writes compare exactly (the default), so a
// script nudging a value in tiny steps is never ignored; saving passes a
// small tolerance so float round trips do not count as edits.
bool values_equal(const Value& a, const Value& b, double tolerance = 0.0);

}  // namespace goblocks
