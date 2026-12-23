// CRC-32 as zlib computes it (reflected polynomial 0xEDB88320), the hash the trace uses (docs/spec/trace-format.md).
#pragma once
#include <cstddef>
#include <cstdint>

namespace ibara {

// Continue a CRC over more bytes: crc32(crc32(0, a), b) == crc32 of a followed by b. Start with 0.
uint32_t crc32(uint32_t crc, const void *data, size_t size);

// The same CRC of a buffer made of whole pages of kCrcPageSize bytes, from one part per page, so that a page that has
// not changed need not be hashed again: crc32_of_pages(parts, n) == crc32(0, buffer, n * kCrcPageSize) when
// parts[i] == crc32_page(the buffer's page i). (The CRC is linear: the register after a page is the register before
// it carried over that many zero bytes, plus the page's own part.)
constexpr size_t kCrcPageSize = 4096;
uint32_t crc32_page(const void *page);
uint32_t crc32_of_pages(const uint32_t *parts, size_t count);

}  // namespace ibara
