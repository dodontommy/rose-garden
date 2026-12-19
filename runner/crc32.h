// CRC-32 as zlib computes it (reflected polynomial 0xEDB88320), the hash the trace uses (docs/spec/trace-format.md).
#pragma once
#include <cstddef>
#include <cstdint>

namespace ibara {

// Continue a CRC over more bytes: crc32(crc32(0, a), b) == crc32 of a followed by b. Start with 0.
uint32_t crc32(uint32_t crc, const void *data, size_t size);

}  // namespace ibara
