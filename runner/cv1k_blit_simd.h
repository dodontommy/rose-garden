// The blitter's fast path (cv1k_blitter.cpp) works on four pens at a time through this small wrapper: SSE2 on x86-64
// (its baseline: no later instruction set, no check of the processor at run time) and NEON on arm64. Elsewhere
// IBARA_BLIT_SIMD is 0 and the blitter draws with its plain loop only.
//
// Both halves are proven by `ibara-blit prove` (on the owner's Mac for NEON: `uv run ibara mac prove --blit`;
// docs/notes/findings.md, "A faster blitter"). IBARA_BLIT_NO_SIMD (CMake: -DIBARA_BLIT_SIMD=OFF) turns the fast path
// off everywhere (the plain loop only, as on any other processor).
//
// A pen is "--t- ---- rrrr r--- gggg g--- bbbb b---": in memory (little-endian) the bytes blue, green, red, then the
// opaque bit's byte. Ch8 holds two pens' four bytes as eight 16-bit lanes (blue, green, red, opaque byte; then the
// second pen's), shifted down to the 5-bit channel values the colour tables are indexed by. The arithmetic is the
// tables' (cv1k_blitter.cpp, Tables) as a formula, for lanes of 0-31 (a tint lane 0-63):
//   mul(x, y) = min(x * y / 31, 31)          colrtable[x][y]; mul31 the same without the clamp, for x, y <= 31
//   mul31(inv(x), y), inv(x) = 31 - x        colrtable_rev[x][y] (x <= 31, y <= 31)
//   add(x, y) = min(x + y, 31)               colrtable_add[x][y]
// with x * y / 31 rounded down, as (x * y * 2115) >> 16, which is exact for every product up to 31 * 63 (2115 is the
// only such multiplier near 65536 / 31).
// `ibara-blit prove` (blit_tool.cpp) checks every channel value against the tables. The opaque-byte lanes compute
// nonsense, which pack() drops.
#pragma once
#include <cstdint>

#if defined(IBARA_BLIT_NO_SIMD)
#define IBARA_BLIT_SIMD 0
#elif defined(_M_X64) || defined(__x86_64__) || defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#define IBARA_BLIT_SIMD 1
#define IBARA_BLIT_SSE2 1
#include <emmintrin.h>
#elif defined(__aarch64__) || defined(_M_ARM64)
#define IBARA_BLIT_SIMD 1
#define IBARA_BLIT_NEON 1
#include <arm_neon.h>
#else
#define IBARA_BLIT_SIMD 0
#endif

#if IBARA_BLIT_SIMD
namespace ibara::blit_simd {

constexpr uint32_t kOpaqueBit = 0x20000000;

#if IBARA_BLIT_SSE2
constexpr const char *kName = "SSE2";

struct Px4 {  // four pens
  __m128i v;
};
struct Ch8 {  // two pens' channels, eight 16-bit lanes
  __m128i v;
};

inline Px4 load4(const uint32_t *p) { return {_mm_loadu_si128(reinterpret_cast<const __m128i *>(p))}; }
inline Px4 load2(const uint32_t *p) { return {_mm_loadl_epi64(reinterpret_cast<const __m128i *>(p))}; }
inline Px4 load1(const uint32_t *p) { return {_mm_cvtsi32_si128(static_cast<int>(*p))}; }
inline void store4(uint32_t *p, Px4 x) { _mm_storeu_si128(reinterpret_cast<__m128i *>(p), x.v); }
inline void store2(uint32_t *p, Px4 x) { _mm_storel_epi64(reinterpret_cast<__m128i *>(p), x.v); }
inline void store1(uint32_t *p, Px4 x) { *p = static_cast<uint32_t>(_mm_cvtsi128_si32(x.v)); }
// The four pens in the other order; reverse2: the low two swapped.
inline Px4 reverse4(Px4 x) { return {_mm_shuffle_epi32(x.v, _MM_SHUFFLE(0, 1, 2, 3))}; }
inline Px4 reverse2(Px4 x) { return {_mm_shuffle_epi32(x.v, _MM_SHUFFLE(3, 2, 0, 1))}; }
// All ones in each pen with the opaque bit, zero in the others.
inline Px4 opaque(Px4 x) {
  const __m128i bit = _mm_set1_epi32(static_cast<int>(kOpaqueBit));
  return {_mm_cmpeq_epi32(_mm_and_si128(x.v, bit), bit)};
}
inline Px4 opaque_bits(Px4 x) { return {_mm_and_si128(x.v, _mm_set1_epi32(static_cast<int>(kOpaqueBit)))}; }
inline Px4 select(Px4 mask, Px4 a, Px4 b) {
  return {_mm_or_si128(_mm_and_si128(mask.v, a.v), _mm_andnot_si128(mask.v, b.v))};
}
inline Px4 operator|(Px4 a, Px4 b) { return {_mm_or_si128(a.v, b.v)}; }
inline bool none(Px4 mask) { return _mm_movemask_epi8(mask.v) == 0; }
inline bool all(Px4 mask) { return _mm_movemask_epi8(mask.v) == 0xffff; }

// Pens 0-1 (lo) or 2-3 (hi) as channels, and back: pack() keeps the low 5 bits' worth of each colour lane (values of
// 0-31) and clears the opaque byte.
inline Ch8 lo(Px4 x) { return {_mm_srli_epi16(_mm_unpacklo_epi8(x.v, _mm_setzero_si128()), 3)}; }
inline Ch8 hi(Px4 x) { return {_mm_srli_epi16(_mm_unpackhi_epi8(x.v, _mm_setzero_si128()), 3)}; }
inline Px4 pack(Ch8 a, Ch8 b) {
  const __m128i bytes = _mm_packus_epi16(_mm_slli_epi16(a.v, 3), _mm_slli_epi16(b.v, 3));
  return {_mm_and_si128(bytes, _mm_set1_epi32(0x00ffffff))};
}
// Every lane `v`; a pen's colour as (blue, green, red, 0) twice.
inline Ch8 splat(int v) { return {_mm_set1_epi16(static_cast<short>(v))}; }
inline Ch8 colour(int r, int g, int b) {
  return {_mm_setr_epi16(static_cast<short>(b), static_cast<short>(g), static_cast<short>(r), 0,
                         static_cast<short>(b), static_cast<short>(g), static_cast<short>(r), 0)};
}

// x * y / 31 rounded down, without the clamp: mul() where both lanes are 0-31 (the result is then 0-31 too).
inline Ch8 mul31(Ch8 x, Ch8 y) { return {_mm_mulhi_epu16(_mm_mullo_epi16(x.v, y.v), _mm_set1_epi16(2115))}; }
inline Ch8 mul(Ch8 x, Ch8 y) { return {_mm_min_epi16(mul31(x, y).v, _mm_set1_epi16(31))}; }
inline Ch8 inv(Ch8 x) { return {_mm_sub_epi16(_mm_set1_epi16(31), x.v)}; }  // 31 - x
inline Ch8 add(Ch8 x, Ch8 y) { return {_mm_min_epi16(_mm_add_epi16(x.v, y.v), _mm_set1_epi16(31))}; }
// Each pen's red lane in all four of its lanes.
inline Ch8 red(Ch8 x) {
  return {_mm_shufflehi_epi16(_mm_shufflelo_epi16(x.v, _MM_SHUFFLE(2, 2, 2, 2)), _MM_SHUFFLE(2, 2, 2, 2))};
}

#else  // NEON (A64)
constexpr const char *kName = "NEON";

struct Px4 {
  uint32x4_t v;
};
struct Ch8 {
  uint16x8_t v;
};

inline Px4 load4(const uint32_t *p) { return {vld1q_u32(p)}; }
inline Px4 load2(const uint32_t *p) { return {vcombine_u32(vld1_u32(p), vdup_n_u32(0))}; }
inline Px4 load1(const uint32_t *p) { return {vsetq_lane_u32(*p, vdupq_n_u32(0), 0)}; }
inline void store4(uint32_t *p, Px4 x) { vst1q_u32(p, x.v); }
inline void store2(uint32_t *p, Px4 x) { vst1_u32(p, vget_low_u32(x.v)); }
inline void store1(uint32_t *p, Px4 x) { *p = vgetq_lane_u32(x.v, 0); }
inline Px4 reverse4(Px4 x) {
  const uint32x4_t pairs = vrev64q_u32(x.v);  // 1 0 3 2
  return {vextq_u32(pairs, pairs, 2)};        // 3 2 1 0
}
inline Px4 reverse2(Px4 x) { return {vrev64q_u32(x.v)}; }
inline Px4 opaque(Px4 x) { return {vtstq_u32(x.v, vdupq_n_u32(kOpaqueBit))}; }
inline Px4 opaque_bits(Px4 x) { return {vandq_u32(x.v, vdupq_n_u32(kOpaqueBit))}; }
inline Px4 select(Px4 mask, Px4 a, Px4 b) { return {vbslq_u32(mask.v, a.v, b.v)}; }
inline Px4 operator|(Px4 a, Px4 b) { return {vorrq_u32(a.v, b.v)}; }
inline bool none(Px4 mask) { return vmaxvq_u32(mask.v) == 0; }
inline bool all(Px4 mask) { return vminvq_u32(mask.v) == 0xffffffffu; }

inline Ch8 lo(Px4 x) { return {vshrq_n_u16(vmovl_u8(vget_low_u8(vreinterpretq_u8_u32(x.v))), 3)}; }
inline Ch8 hi(Px4 x) { return {vshrq_n_u16(vmovl_u8(vget_high_u8(vreinterpretq_u8_u32(x.v))), 3)}; }
inline Px4 pack(Ch8 a, Ch8 b) {
  const uint8x16_t bytes = vcombine_u8(vqmovn_u16(vshlq_n_u16(a.v, 3)), vqmovn_u16(vshlq_n_u16(b.v, 3)));
  return {vandq_u32(vreinterpretq_u32_u8(bytes), vdupq_n_u32(0x00ffffff))};
}
inline Ch8 splat(int v) { return {vdupq_n_u16(static_cast<uint16_t>(v))}; }
inline Ch8 colour(int r, int g, int b) {
  const uint16_t lanes[8] = {static_cast<uint16_t>(b), static_cast<uint16_t>(g), static_cast<uint16_t>(r), 0,
                             static_cast<uint16_t>(b), static_cast<uint16_t>(g), static_cast<uint16_t>(r), 0};
  return {vld1q_u16(lanes)};
}

inline Ch8 mul31(Ch8 x, Ch8 y) {
  const uint16x8_t p = vmulq_u16(x.v, y.v);
  const uint16x4_t m = vdup_n_u16(2115);
  return {vcombine_u16(vshrn_n_u32(vmull_u16(vget_low_u16(p), m), 16),
                       vshrn_n_u32(vmull_u16(vget_high_u16(p), m), 16))};
}
inline Ch8 mul(Ch8 x, Ch8 y) { return {vminq_u16(mul31(x, y).v, vdupq_n_u16(31))}; }
inline Ch8 inv(Ch8 x) { return {vsubq_u16(vdupq_n_u16(31), x.v)}; }
inline Ch8 add(Ch8 x, Ch8 y) { return {vminq_u16(vaddq_u16(x.v, y.v), vdupq_n_u16(31))}; }
inline Ch8 red(Ch8 x) {
  static const uint8_t kRed[16] = {4, 5, 4, 5, 4, 5, 4, 5, 12, 13, 12, 13, 12, 13, 12, 13};
  return {vreinterpretq_u16_u8(vqtbl1q_u8(vreinterpretq_u8_u16(x.v), vld1q_u8(kRed)))};
}
#endif

}  // namespace ibara::blit_simd
#endif
