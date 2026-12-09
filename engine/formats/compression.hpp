// Chunk compression and checksums for binary place files.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace goblocks::formats {

// Numbers are stored in native binary files; never renumber them.
enum class Codec : uint8_t { None = 0, Lz4 = 1, Zstd = 2 };

std::string compress(Codec codec, std::string_view data);
// Throws FormatError if the data is damaged or does not expand to exactly
// raw_size bytes. raw_size comes from the file, so it is capped to stop a
// damaged header from asking for gigabytes.
std::string decompress(Codec codec, std::string_view data, uint32_t raw_size);

// CRC-32 (the zlib / PNG polynomial), used as each chunk's checksum.
uint32_t crc32(std::string_view data);

// The largest chunk the readers will expand.
inline constexpr uint32_t kMaxChunkSize = 1u << 30;

}  // namespace goblocks::formats
