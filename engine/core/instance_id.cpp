#include "instance_id.hpp"

#include <random>

namespace goblocks {

InstanceId InstanceId::generate() {
    // One generator per thread, seeded from the OS. Not cryptographic: the
    // IDs only need to be unique, not secret.
    thread_local std::mt19937_64 rng = [] {
        std::random_device rd;
        std::seed_seq seq{rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd()};
        return std::mt19937_64(seq);
    }();
    InstanceId id;
    do {
        id.hi = rng();
        id.lo = rng();
    } while (id.is_null());  // null is reserved for "no ID"
    return id;
}

std::optional<InstanceId> InstanceId::parse(std::string_view hex) {
    if (hex.size() != 32) return std::nullopt;
    InstanceId id;
    for (size_t i = 0; i < 32; ++i) {
        char c = hex[i];
        uint64_t d;
        if (c >= '0' && c <= '9') d = static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<uint64_t>(c - 'A' + 10);
        else return std::nullopt;
        uint64_t& half = i < 16 ? id.hi : id.lo;
        half = (half << 4) | d;
    }
    return id;
}

std::string InstanceId::to_string() const {
    static const char digits[] = "0123456789abcdef";
    std::string s(32, '0');
    for (int i = 0; i < 16; ++i) {
        s[static_cast<size_t>(15 - i)] = digits[(hi >> (4 * i)) & 0xF];
        s[static_cast<size_t>(31 - i)] = digits[(lo >> (4 * i)) & 0xF];
    }
    return s;
}

}  // namespace goblocks
