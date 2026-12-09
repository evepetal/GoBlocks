// Little-endian byte reading and writing shared by the binary formats.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "format_error.hpp"

namespace goblocks::formats {

class ByteWriter {
public:
    void u8(uint8_t v) { out_ += static_cast<char>(v); }
    void u16(uint16_t v) { put(v, 2); }
    void u32(uint32_t v) { put(v, 4); }
    void u64(uint64_t v) { put(v, 8); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void i64(int64_t v) { u64(static_cast<uint64_t>(v)); }
    void f32(float v) {
        uint32_t b;
        std::memcpy(&b, &v, 4);
        u32(b);
    }
    void f64(double v) {
        uint64_t b;
        std::memcpy(&b, &v, 8);
        u64(b);
    }
    void bytes(std::string_view s) { out_.append(s); }
    // A string as a u32 length and its bytes.
    void str(std::string_view s) {
        u32(static_cast<uint32_t>(s.size()));
        out_.append(s);
    }
    std::string& data() { return out_; }

private:
    void put(uint64_t v, int n) {
        for (int i = 0; i < n; ++i) out_ += static_cast<char>((v >> (8 * i)) & 0xFF);
    }
    std::string out_;
};

// Every read is bounds-checked and throws FormatError when the data runs
// out, so damaged files fail cleanly.
class ByteReader {
public:
    explicit ByteReader(std::string_view data) : d_(data) {}

    bool done() const { return pos_ >= d_.size(); }
    size_t remaining() const { return d_.size() - pos_; }
    size_t position() const { return pos_; }

    uint8_t u8() { return static_cast<uint8_t>(take(1)[0]); }
    uint16_t u16() { return static_cast<uint16_t>(get(2)); }
    uint32_t u32() { return static_cast<uint32_t>(get(4)); }
    uint64_t u64() { return get(8); }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    int64_t i64() { return static_cast<int64_t>(u64()); }
    float f32() {
        uint32_t b = u32();
        float f;
        std::memcpy(&f, &b, 4);
        return f;
    }
    double f64() {
        uint64_t b = u64();
        double d;
        std::memcpy(&d, &b, 8);
        return d;
    }
    std::string_view take(size_t n) {
        if (n > remaining()) throw FormatError{"The file ends too early; it is damaged or cut short."};
        std::string_view s = d_.substr(pos_, n);
        pos_ += n;
        return s;
    }
    std::string str() { return std::string(take(u32())); }

private:
    uint64_t get(int n) {
        std::string_view b = take(static_cast<size_t>(n));
        uint64_t v = 0;
        for (int i = n - 1; i >= 0; --i) v = (v << 8) | static_cast<uint8_t>(b[static_cast<size_t>(i)]);
        return v;
    }
    std::string_view d_;
    size_t pos_ = 0;
};

}  // namespace goblocks::formats
