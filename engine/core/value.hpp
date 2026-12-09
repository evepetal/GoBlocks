// Property values for the GoBlocks object model.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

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
// Particle and beam settings. A range is picked from at random; a sequence
// changes over a particle's life (time 0 to 1), with keypoints in time order
// from 0 to 1 and an envelope that adds random spread around each value.
struct NumberRange { float min = 0, max = 0; };
struct NumberSequenceKeypoint { float time = 0, value = 0, envelope = 0; };
struct NumberSequence { std::vector<NumberSequenceKeypoint> keys; };
struct ColorSequenceKeypoint { float time = 0; Color3 value; };
struct ColorSequence { std::vector<ColorSequenceKeypoint> keys; };
struct EnumValue { const char* enum_name = nullptr; int32_t value = 0; };
// A reference from a property (Parent, PrimaryPart, ObjectValue.Value) to an
// instance. Weak on purpose: a property must not keep an instance alive, and
// once the instance is freed (for example by the Luau collector) the
// reference reads as nil instead of pointing at freed memory.
class InstanceRef {
public:
    InstanceRef() = default;
    InstanceRef(std::nullptr_t) {}
    InstanceRef(const std::shared_ptr<Instance>& p) : weak_(p) {}
    // From a raw pointer to an instance made by Instance::create. Defined in
    // instance.cpp, where Instance is complete.
    InstanceRef(Instance* p);

    // The instance, or nullptr if it was never set or has been freed. Hold
    // lock() instead when the call that follows could free it.
    Instance* get() const { return weak_.lock().get(); }
    std::shared_ptr<Instance> lock() const { return weak_.lock(); }
    explicit operator bool() const { return !weak_.expired(); }

private:
    std::weak_ptr<Instance> weak_;
};
struct Nil {};

using Value = std::variant<
    Nil, bool, int64_t, double, std::string, Color3, Vector2, Vector3, UDim,
    UDim2, Rect, BrickColor, Faces, CFrame, std::optional<PhysicalProperties>,
    EnumValue, InstanceRef, NumberRange, NumberSequence, ColorSequence>;

// True when two values hold the same type and the same contents. Doubles
// differ by at most `tolerance`. Writes compare exactly (the default), so a
// script nudging a value in tiny steps is never ignored; saving passes a
// small tolerance so float round trips do not count as edits.
bool values_equal(const Value& a, const Value& b, double tolerance = 0.0);

}  // namespace goblocks
