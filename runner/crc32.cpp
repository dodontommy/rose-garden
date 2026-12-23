// CRC-32 (zlib). The runner hashes 8 MB of work RAM every frame for its trace, so the bulk of a long buffer is folded
// with carry-less multiplication where the processor has it (x86-64 with PCLMULQDQ and SSE4.1: Intel's "Fast CRC
// Computation for Generic Polynomials Using PCLMULQDQ Instruction", 2009, its bit-reflected constants for this
// polynomial), and the rest, and everything on other processors, goes through tables, eight bytes at a time. Both give
// the same CRC for the same bytes.
#include "crc32.h"

#include <array>

#if defined(_M_X64) || defined(__x86_64__)
#define IBARA_CRC_CLMUL 1
#include <immintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

namespace ibara {
namespace {

using Tables = std::array<std::array<uint32_t, 256>, 8>;

constexpr Tables make_tables() {
  Tables t{};
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t c = i;
    for (int k = 0; k < 8; ++k) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    t[0][i] = c;
  }
  for (uint32_t i = 0; i < 256; ++i)
    for (size_t s = 1; s < 8; ++s) t[s][i] = (t[s - 1][i] >> 8) ^ t[0][t[s - 1][i] & 0xFF];
  return t;
}

constexpr Tables kTables = make_tables();

// The CRC register (inverted, as zlib keeps it between bytes) carried over `size` more bytes.
uint32_t crc32_tables(uint32_t crc, const uint8_t *p, size_t size) {
  const auto &t = kTables;
  while (size >= 8) {
    // Bytes in order; assembled explicitly so the result does not depend on the host's byte order.
    uint32_t lo = crc ^ (uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24);
    crc = t[7][lo & 0xFF] ^ t[6][(lo >> 8) & 0xFF] ^ t[5][(lo >> 16) & 0xFF] ^ t[4][lo >> 24] ^ t[3][p[4]] ^
          t[2][p[5]] ^ t[1][p[6]] ^ t[0][p[7]];
    p += 8;
    size -= 8;
  }
  while (size--) crc = (crc >> 8) ^ t[0][(crc ^ *p++) & 0xFF];
  return crc;
}

#ifdef IBARA_CRC_CLMUL

bool has_clmul() {
  // CPUID leaf 1, ECX: bit 1 PCLMULQDQ, bit 19 SSE4.1.
  unsigned ecx = 0;
#if defined(_MSC_VER)
  int regs[4] = {};
  __cpuid(regs, 1);
  ecx = static_cast<unsigned>(regs[2]);
#else
  unsigned eax = 0, ebx = 0, edx = 0;
  if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return false;
#endif
  return (ecx & (1u << 1)) && (ecx & (1u << 19));
}

const bool kHasClmul = has_clmul();

#if defined(__GNUC__) || defined(__clang__)
#define IBARA_CLMUL_TARGET __attribute__((target("pclmul,sse4.1")))
#else
#define IBARA_CLMUL_TARGET
#endif

// One 128-bit lane folded forward over the distance the constants `k` stand for, then the next 16 bytes added.
IBARA_CLMUL_TARGET inline __m128i fold(__m128i x, __m128i k, __m128i next) {
  const __m128i lo = _mm_clmulepi64_si128(x, k, 0x00);
  const __m128i hi = _mm_clmulepi64_si128(x, k, 0x11);
  return _mm_xor_si128(_mm_xor_si128(lo, hi), next);
}

// The CRC register carried over `size` bytes, `size` a multiple of 16 and at least 64.
IBARA_CLMUL_TARGET uint32_t crc32_clmul(uint32_t crc, const uint8_t *p, size_t size) {
  // x^(512+64) and x^512 mod P (four lanes 64 bytes apart), x^(128+64) and x^128 (one lane), x^64 for the step to 64
  // bits, then P and floor(x^64 / P) for Barrett's reduction; all bit-reflected and shifted as the paper gives them.
  const __m128i k1k2 = _mm_set_epi64x(0x01c6e41596, 0x0154442bd4);
  const __m128i k3k4 = _mm_set_epi64x(0x00ccaa009e, 0x01751997d0);
  const __m128i k5 = _mm_set_epi64x(0, 0x0163cd6124);
  const __m128i poly = _mm_set_epi64x(0x01f7011641, 0x01db710641);
  const __m128i low32 = _mm_setr_epi32(-1, 0, -1, 0);

  auto load = [](const uint8_t *q) { return _mm_loadu_si128(reinterpret_cast<const __m128i *>(q)); };
  __m128i x1 = _mm_xor_si128(load(p), _mm_cvtsi32_si128(static_cast<int>(crc)));
  __m128i x2 = load(p + 16), x3 = load(p + 32), x4 = load(p + 48);
  p += 64;
  size -= 64;
  while (size >= 64) {
    x1 = fold(x1, k1k2, load(p));
    x2 = fold(x2, k1k2, load(p + 16));
    x3 = fold(x3, k1k2, load(p + 32));
    x4 = fold(x4, k1k2, load(p + 48));
    p += 64;
    size -= 64;
  }
  x1 = fold(x1, k3k4, x2);
  x1 = fold(x1, k3k4, x3);
  x1 = fold(x1, k3k4, x4);
  while (size >= 16) {
    x1 = fold(x1, k3k4, load(p));
    p += 16;
    size -= 16;
  }
  // 128 bits to 64.
  __m128i x2r = _mm_clmulepi64_si128(x1, k3k4, 0x10);
  x1 = _mm_xor_si128(_mm_srli_si128(x1, 8), x2r);
  x2r = _mm_srli_si128(x1, 4);
  x1 = _mm_and_si128(x1, low32);
  x1 = _mm_clmulepi64_si128(x1, k5, 0x00);
  x1 = _mm_xor_si128(x1, x2r);
  // Barrett's reduction to 32 bits.
  __m128i t = _mm_and_si128(x1, low32);
  t = _mm_clmulepi64_si128(t, poly, 0x10);
  t = _mm_and_si128(t, low32);
  t = _mm_clmulepi64_si128(t, poly, 0x00);
  x1 = _mm_xor_si128(x1, t);
  return static_cast<uint32_t>(_mm_extract_epi32(x1, 1));
}

#endif

}  // namespace

uint32_t crc32(uint32_t crc, const void *data, size_t size) {
  const auto *p = static_cast<const uint8_t *>(data);
  crc = ~crc;
#ifdef IBARA_CRC_CLMUL
  if (kHasClmul && size >= 64) {
    const size_t bulk = size & ~size_t{15};
    crc = crc32_clmul(crc, p, bulk);
    p += bulk;
    size -= bulk;
  }
#endif
  return ~crc32_tables(crc, p, size);
}

namespace {

// The register carried over kCrcPageSize zero bytes is linear in the register: four tables of 256 entries, one per
// byte of it, each entry the sum (XOR) of what the bits it holds become.
struct PageShift {
  uint32_t t[4][256];
  PageShift() : t{} {
    uint32_t bit_image[32];
    for (int k = 0; k < 32; ++k) {
      uint32_t r = 1u << k;
      for (size_t i = 0; i < kCrcPageSize; ++i) r = (r >> 8) ^ kTables[0][r & 0xFF];
      bit_image[k] = r;
    }
    for (int j = 0; j < 4; ++j)
      for (uint32_t b = 0; b < 256; ++b) {
        uint32_t v = 0;
        for (int i = 0; i < 8; ++i)
          if (b & (1u << i)) v ^= bit_image[8 * j + i];
        t[j][b] = v;
      }
  }
  uint32_t operator()(uint32_t r) const {
    return t[0][r & 0xFF] ^ t[1][(r >> 8) & 0xFF] ^ t[2][(r >> 16) & 0xFF] ^ t[3][r >> 24];
  }
};
const PageShift kPageShift;

}  // namespace

// The register after the page when it starts at zero.
uint32_t crc32_page(const void *page) { return ~crc32(0xFFFFFFFFu, page, kCrcPageSize); }

uint32_t crc32_of_pages(const uint32_t *parts, size_t count) {
  uint32_t r = 0xFFFFFFFFu;  // crc32's register at the start, for a CRC started with 0
  for (size_t i = 0; i < count; ++i) r = kPageShift(r) ^ parts[i];
  return ~r;
}

}  // namespace ibara
