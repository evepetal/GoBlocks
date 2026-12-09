#include "compression.hpp"

#include <array>

#include <lz4.h>
#include <lz4hc.h>
#include <zstd.h>

#include "format_error.hpp"

namespace goblocks::formats {

std::string compress(Codec codec, std::string_view data) {
    switch (codec) {
        case Codec::None: return std::string(data);
        case Codec::Lz4: {
            if (data.size() > static_cast<size_t>(LZ4_MAX_INPUT_SIZE)) throw FormatError{"Chunk too large for LZ4."};
            std::string out(static_cast<size_t>(LZ4_compressBound(static_cast<int>(data.size()))), '\0');
            int n = LZ4_compress_HC(data.data(), out.data(), static_cast<int>(data.size()),
                                    static_cast<int>(out.size()), LZ4HC_CLEVEL_DEFAULT);
            if (n <= 0) throw FormatError{"LZ4 compression failed."};
            out.resize(static_cast<size_t>(n));
            return out;
        }
        case Codec::Zstd: {
            std::string out(ZSTD_compressBound(data.size()), '\0');
            // Level 6: a good size for places that are saved often.
            size_t n = ZSTD_compress(out.data(), out.size(), data.data(), data.size(), 6);
            if (ZSTD_isError(n)) throw FormatError{std::string("Zstandard compression failed: ") + ZSTD_getErrorName(n)};
            out.resize(n);
            return out;
        }
    }
    throw FormatError{"Unknown compression codec."};
}

std::string decompress(Codec codec, std::string_view data, uint32_t raw_size) {
    if (raw_size > kMaxChunkSize) throw FormatError{"A chunk claims to be larger than GoBlocks allows; the file is damaged."};
    switch (codec) {
        case Codec::None:
            if (data.size() != raw_size) throw FormatError{"A chunk has the wrong size; the file is damaged."};
            return std::string(data);
        case Codec::Lz4: {
            std::string out(raw_size, '\0');
            if (data.size() > static_cast<size_t>(LZ4_MAX_INPUT_SIZE))
                throw FormatError{"A compressed chunk is too large; the file is damaged."};
            int n = LZ4_decompress_safe(data.data(), out.data(), static_cast<int>(data.size()), static_cast<int>(raw_size));
            if (n < 0 || static_cast<uint32_t>(n) != raw_size)
                throw FormatError{"A compressed chunk could not be expanded; the file is damaged."};
            return out;
        }
        case Codec::Zstd: {
            std::string out(raw_size, '\0');
            size_t n = ZSTD_decompress(out.data(), out.size(), data.data(), data.size());
            if (ZSTD_isError(n) || n != raw_size)
                throw FormatError{"A compressed chunk could not be expanded; the file is damaged."};
            return out;
        }
    }
    throw FormatError{"A chunk uses a compression method this GoBlocks does not know."};
}

uint32_t crc32(std::string_view data) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (char ch : data) c = table[(c ^ static_cast<uint8_t>(ch)) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

}  // namespace goblocks::formats
