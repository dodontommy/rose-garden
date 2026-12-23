// What the SH-3 sees on its bus (Sh3Bus), and the plain memory on it the CPU reaches without the bus's calls
// (Sh3Bus::Direct, direct_read, direct_write): the same bytes the calls would reach, only sooner.
#pragma once
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ibara {

// What the CPU sees on its bus: MAME's AS_PROGRAM address space, after the CPU's own address translation
// (addresses at 0xE0000000 and above unchanged, the rest masked to 29 bits).
class Sh3Bus {
 public:
  // Plain memory the CPU reads and writes itself, without the calls below: the same bytes, in the same big-endian
  // order, those calls would reach (an optimisation; the bus fills it in, and anything it leaves out takes the calls).
  static constexpr uint32_t kRamPageShift = 12, kRamPage = 1u << kRamPageShift;
  struct Direct {
    uint8_t *ram = nullptr;  // RAM at ram_base: reads (but those of the 8 bytes at `hooked`) and writes
    uint32_t ram_base = 0, ram_size = 0;
    uint8_t *ram_written = nullptr;  // a flag per kRamPage bytes of RAM, set by a write there (the trace's hash)
    uint32_t hooked = 1;           // an 8-byte-aligned address whose reads have a side effect (1: none)
    const uint8_t *rom = nullptr;  // ROM read at 0 to rom_region - 1, mirrored every rom_mask + 1 bytes
    uint32_t rom_region = 0, rom_mask = 0;
  };
  Direct direct;

  virtual ~Sh3Bus() = default;
  virtual uint8_t read8(uint32_t address) = 0;
  virtual uint16_t read16(uint32_t address) = 0;
  virtual uint32_t read32(uint32_t address) = 0;
  virtual void write8(uint32_t address, uint8_t data) = 0;
  virtual void write16(uint32_t address, uint16_t data) = 0;
  virtual void write32(uint32_t address, uint32_t data) = 0;
  // Whether `address` is memory the CPU can write as plain RAM (MAME's get_write_ptr gives a pointer): the
  // recompiler checks that code compiled from there has not changed (cache timing only).
  virtual bool writable(uint32_t address) const = 0;
};

static_assert(std::endian::native == std::endian::little || std::endian::native == std::endian::big);

// N (1, 2 or 4) big-endian bytes.
template <int N>
inline uint32_t load_be(const uint8_t *p) {
  if constexpr (N == 1) {
    return p[0];
  } else if constexpr (N == 2) {
    uint16_t v;
    std::memcpy(&v, p, 2);
    if constexpr (std::endian::native == std::endian::little) v = static_cast<uint16_t>((v >> 8) | (v << 8));
    return v;
  } else {
    uint32_t v;
    std::memcpy(&v, p, 4);
    if constexpr (std::endian::native == std::endian::little) {
#if defined(_MSC_VER)
      v = _byteswap_ulong(v);
#else
      v = __builtin_bswap32(v);
#endif
    }
    return v;
  }
}

template <int N>
inline void store_be(uint8_t *p, uint32_t v) {
  if constexpr (N == 1) {
    p[0] = static_cast<uint8_t>(v);
  } else if constexpr (N == 2) {
    p[0] = static_cast<uint8_t>(v >> 8);
    p[1] = static_cast<uint8_t>(v);
  } else {
    if constexpr (std::endian::native == std::endian::little) {
#if defined(_MSC_VER)
      v = _byteswap_ulong(v);
#else
      v = __builtin_bswap32(v);
#endif
    }
    std::memcpy(p, &v, 4);
  }
}

// A read of N bytes at the bus address `a` from Sh3Bus::Direct, when it covers them: the RAM's bytes but the hooked
// ones, or the ROM's within one mirror. False sends the read to the bus's calls.
template <int N>
inline bool direct_read(const Sh3Bus::Direct &d, uint32_t a, uint32_t &v) {
  if ((a & ~7u) == d.hooked) return false;
  const uint32_t off = a - d.ram_base;
  if (off < d.ram_size && d.ram_size - off >= N) {
    v = load_be<N>(d.ram + off);
    return true;
  }
  if (a < d.rom_region && d.rom_region - a >= N) {
    const uint32_t r = a & d.rom_mask;
    if (d.rom_mask - r >= N - 1) {
      v = load_be<N>(d.rom + r);
      return true;
    }
  }
  return false;
}

template <int N>
inline bool direct_write(const Sh3Bus::Direct &d, uint32_t a, uint32_t v) {
  const uint32_t off = a - d.ram_base;
  if (off >= d.ram_size || d.ram_size - off < N) return false;
  store_be<N>(d.ram + off, v);
  d.ram_written[off >> Sh3Bus::kRamPageShift] = 1;
  if constexpr (N > 1) d.ram_written[(off + N - 1) >> Sh3Bus::kRamPageShift] = 1;
  return true;
}

}  // namespace ibara
