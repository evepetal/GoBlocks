#include "roblox_attributes.hpp"

#include <cstdint>
#include <cstring>

#include "../core/reflection.hpp"

namespace goblocks::formats {
namespace {

// Named apart from native_xml.cpp's Reader so the two files can share a
// unity-build batch (cmake/BuildSpeed.cmake).
class AttributeReader {
public:
    explicit AttributeReader(std::string_view b) : b_(b) {}
    bool ok() const { return ok_; }
    bool done() const { return pos_ >= b_.size(); }

    uint32_t u32() {
        if (!need(4)) return 0;
        uint32_t v = 0;
        for (int i = 3; i >= 0; --i) v = (v << 8) | static_cast<uint8_t>(b_[pos_ + static_cast<size_t>(i)]);
        pos_ += 4;
        return v;
    }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    uint8_t u8() {
        if (!need(1)) return 0;
        return static_cast<uint8_t>(b_[pos_++]);
    }
    float f32() {
        uint32_t bits = u32();
        float f;
        std::memcpy(&f, &bits, 4);
        return f;
    }
    double f64() {
        uint64_t lo = u32(), hi = u32();
        uint64_t bits = (hi << 32) | lo;
        double d;
        std::memcpy(&d, &bits, 8);
        return d;
    }
    std::string str() {
        uint32_t n = u32();
        if (!need(n)) return {};
        std::string s(b_.substr(pos_, n));
        pos_ += n;
        return s;
    }

private:
    bool need(size_t n) {
        if (!ok_ || b_.size() - pos_ < n) {
            ok_ = false;
            return false;
        }
        return true;
    }
    std::string_view b_;
    size_t pos_ = 0;
    bool ok_ = true;
};

}  // namespace

std::optional<std::vector<std::pair<std::string, Value>>> decode_roblox_attributes(std::string_view bytes,
                                                                                   std::string* why) {
    std::vector<std::pair<std::string, Value>> out;
    if (bytes.empty()) return out;  // no attributes at all
    AttributeReader r(bytes);
    uint32_t count = r.u32();
    for (uint32_t i = 0; i < count && r.ok(); ++i) {
        std::string name = r.str();
        uint8_t type = r.u8();
        Value v;
        switch (type) {
            case 0x02: v = r.str(); break;
            case 0x03: v = r.u8() != 0; break;
            case 0x04: v = static_cast<double>(r.i32()); break;  // attributes hold numbers as doubles
            case 0x05: v = static_cast<double>(r.f32()); break;
            case 0x06: v = r.f64(); break;
            case 0x09: {
                float s = r.f32();
                v = UDim{s, r.i32()};
                break;
            }
            case 0x0A: {
                float xs = r.f32();
                int32_t xo = r.i32();
                float ys = r.f32();
                v = UDim2{{xs, xo}, {ys, r.i32()}};
                break;
            }
            case 0x0E: v = BrickColor{static_cast<int32_t>(r.u32())}; break;
            case 0x0F: {
                float cr = r.f32(), cg = r.f32();
                v = Color3{cr, cg, r.f32()};
                break;
            }
            case 0x10: {
                float x = r.f32();
                v = Vector2{x, r.f32()};
                break;
            }
            case 0x11: {
                float x = r.f32(), y = r.f32();
                v = Vector3{x, y, r.f32()};
                break;
            }
            case 0x14: {
                CFrame c;
                c.pos.x = r.f32();
                c.pos.y = r.f32();
                c.pos.z = r.f32();
                // A non-zero byte names one of the axis-aligned rotations by
                // number. That table is not confirmed yet, so such blobs are
                // kept raw rather than guessed at.
                if (r.u8() != 0) {
                    if (why) *why = "CFrame with a packed rotation";
                    return std::nullopt;
                }
                for (float& f : c.rot) f = r.f32();
                v = c;
                break;
            }
            case 0x15: {
                std::string enum_name = r.str();
                uint32_t value = r.u32();
                const api::EnumInfo* info = Reflection::get().find_enum(enum_name);
                bool known = false;
                for (uint16_t k = 0; info && k < info->count; ++k) known |= info->items[k].value == static_cast<int32_t>(value);
                if (!known) {
                    if (why) *why = "Enum." + enum_name + " value " + std::to_string(value);
                    return std::nullopt;
                }
                v = EnumValue{info->name, static_cast<int32_t>(value)};
                break;
            }
            case 0x1C: {
                float x0 = r.f32(), y0 = r.f32(), x1 = r.f32();
                v = Rect{{x0, y0}, {x1, r.f32()}};
                break;
            }
            default:
                if (why) *why = "attribute type " + std::to_string(type) + " not supported yet";
                return std::nullopt;
        }
        out.emplace_back(std::move(name), std::move(v));
    }
    if (!r.ok()) {
        if (why) *why = "attribute data is cut short";
        return std::nullopt;
    }
    return out;
}

}  // namespace goblocks::formats
