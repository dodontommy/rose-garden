// license:BSD-3-Clause
// copyright-holders:David Haywood, Luca Elia, MetalliC
// Adapted from MAME 0.289 src/mame/cave/cv1k.cpp (see cv1k_bus.h).
#include "cv1k_bus.h"

#include <cstdio>

namespace ibara {
namespace {

constexpr uint32_t kRomRegionSize = 0x400000;  // map(0x00000000, 0x003fffff).rom(): ibara_u4, then ROM_RELOAD
constexpr uint32_t kFlashIo = 0x10000000;      // map(0x10000000, 0x10000007): flash_io_r / flash_io_w
constexpr uint32_t kSound = 0x10400000;        // map(0x10400000, 0x10400007).w("ymz770", ...write)
// The YMZ770's stream runs at 16,000 Hz and the CPU at 102.4 MHz: a stream sample every 6,400 cycles exactly, so the
// sample a CPU time falls in (get_current_sample_index, from attoseconds) is the cycle count over 6,400.
constexpr uint64_t kCyclesPerSample = 102'400'000 / Ymz770::kSampleRate;
static_assert(kCyclesPerSample * Ymz770::kSampleRate == 102'400'000);
constexpr uint32_t kRtcEeprom = 0x10c00000;    // map(0x10c00000, 0x10c00007): serial_rtc_eeprom_r / _w
constexpr uint32_t kCacheRam = 0xf0000000;     // map(0xf0000000, 0xf0ffffff).ram()
constexpr uint32_t kCacheRamSize = 0x1000000;

// install_speedups (the game's init function, game.h): a read handler over the 8 bytes of work RAM at the idle
// offset spins the CPU for 10 us when the PC is the idle PC or the one after it.
constexpr uint64_t kSpinCycles = 1024;  // attotime::from_usec(10) at 102.4 MHz, exactly

}  // namespace

// GUESS: the 16 MB at 0xF0000000 is zero at power-on, like work RAM (docs/notes/findings.md).
Cv1kBus::Cv1kBus(const Game &game, const std::vector<uint8_t> &rom, std::vector<uint8_t> &ram,
                 std::vector<uint8_t> &nand, const std::vector<uint8_t> &sound, const RtcTime &clock)
    : idle_ram_(kRamBase + game.idle_ram_offset),
      idle_pc_(game.idle_pc),
      rom_(rom),
      ram_(ram),
      cache_ram_(kCacheRamSize, 0),
      onchip_(*this),
      rtc_(clock),
      nand_(nand),
      blitter_(ram),
      sound_(sound),
      ram_written_(kRamSize >> kRamPageShift, 1),
      cache_written_(kCacheRamSize >> kRamPageShift, 1) {
  // What the CPU may reach without the calls below: work RAM but for the speedup's bytes, and the program ROM where it
  // repeats at a power-of-two size (as u4 does).
  direct.ram = ram_.data();
  direct.ram_base = kRamBase;
  direct.ram_size = kRamSize;
  direct.ram_written = ram_written_.data();
  direct.hooked = idle_ram_;
  if (!rom_.empty() && rom_.size() <= kRomRegionSize && (rom_.size() & (rom_.size() - 1)) == 0) {
    direct.rom = rom_.data();
    direct.rom_region = kRomRegionSize;
    direct.rom_mask = static_cast<uint32_t>(rom_.size() - 1);
  }
}

uint64_t Cv1kBus::sound_sample_at(uint64_t cycle) { return cycle / kCyclesPerSample; }

void Cv1kBus::attach(Sh3 &cpu) {
  cpu_ = &cpu;
  onchip_.attach(cpu);
  blitter_.attach(cpu);
  // install_speedups: sh2drc_add_pcflush(idlepc + 2), which only the recompiler uses (the CPU's cache timing).
  cpu.add_pc_flush(idle_pc_ + 2);
}

// speedup_r: the handler returns the RAM; before that it spins the CPU when it is in the idle loop. `now` is the
// scheduler's time, which the spin-end timer counts from.
void Cv1kBus::speedup(When now) {
  const uint32_t pc = cpu_->pc();
  if (pc == idle_pc_ || pc == idle_pc_ + 2) cpu_->spin_until({now.cycle + kSpinCycles, now.frac});
}

void Cv1kBus::read_work_ram_outside_cpu(When now) { speedup(now); }

// The devices' resets at power-on: the CPU's registers, the NAND's state, and cv1k_state::machine_reset's blitter
// reset.
void Cv1kBus::reset() {
  onchip_.reset();
  nand_.reset();
  blitter_.reset();
  sound_.reset();
}

void Cv1kBus::report(const char *what, uint32_t address) {
  if (reported_.size() >= 32 || !reported_.insert(address).second) return;
  std::fprintf(stderr, "ibara-headless: %s at %08X is not modelled\n", what, address);
}

// The CPU's port map. Ports C, D, F and L are the cv1ks input ports (PORT_C, PORT_D, PORT_F, PORT_L), every bit
// active low; port F's bits are the board's own test button and unused lines, which no scenario presses.
uint8_t Cv1kBus::read_port(char port) {
  switch (port) {
    case 'C': return port_c_;
    case 'D': return port_d_;
    case 'F': return 0xff;
    case 'L': return port_l_;
    case 'E':
      // flash_port_e_r: bit 5 is the NAND's ready line, the rest read 1.
      return static_cast<uint8_t>((!nand_.is_busy() ? 0x20 : 0x00) | 0xdf);
    case 'J':
      return blitter_.fpga_r();
    default:
      break;
  }
  const uint32_t bit = 1u << ((port - 'A') & 31);
  if (!(reported_ports_ & bit)) {
    reported_ports_ |= bit;
    std::fprintf(stderr, "ibara-headless: a read of SH-3 port %c is not modelled\n", port);
  }
  return 0;
}

void Cv1kBus::write_port(char port, uint8_t data) {
  if (port == 'J') blitter_.fpga_w(data);
  // Writes to the other ports reach nothing on the board (port_map has only readers there).
}

// m_eepromout->write(data, 0xff): ioport_port::write passes each output field (value ^ its default) to its line
// handler, in the order the fields are declared, and only when that field's value has changed
// (dynamic_field::write). Bit 0 is the data line, bit 1 the clock, bit 2 the chip select, which is active low.
void Cv1kBus::eeprom_out_w(uint8_t data) {
  const int lines[3] = {data & 1, (data >> 1) & 1, ((data >> 2) & 1) ^ 1};
  for (int i = 0; i < 3; ++i) {
    if (lines[i] == eeprom_lines_[i]) continue;
    eeprom_lines_[i] = lines[i];
    if (i == 0) rtc_.write_bit(lines[i]);
    if (i == 1) rtc_.set_clock_line(lines[i]);
    if (i == 2) rtc_.set_cs_line(lines[i]);
  }
}

// The byte-wide devices of base_map. A wider access reaches their handlers one byte lane at a time.
uint8_t Cv1kBus::read_device_byte(uint32_t a) {
  if (a - kRtcEeprom < 8) {
    // serial_rtc_eeprom_r
    if (a - kRtcEeprom == 1) return static_cast<uint8_t>(0xfe | rtc_.read_bit());
    return 0;
  }
  if (a - kFlashIo < 8) {
    // flash_io_r: offset 0 is the NAND's data port, the rest read 0xff.
    return a == kFlashIo ? nand_.data_r() : uint8_t{0xff};
  }
  if (a - kSound < 8) return 0;  // write-only
  report("a read", a);
  return 0;
}

void Cv1kBus::write_device_byte(uint32_t a, uint8_t d) {
  if (a - kRtcEeprom < 8) {
    // serial_rtc_eeprom_w: offset 1 drives the chip's lines; offset 3 is the NAND's chip enable, which MAME
    // ignores; the rest only log.
    if (a - kRtcEeprom == 1) eeprom_out_w(d);
    return;
  }
  if (a - kFlashIo < 8) {
    // flash_io_w: 0 data, 1 command, 2 address go to the NAND; the rest only log.
    if (a - kFlashIo == 0) nand_.data_w(d);
    if (a - kFlashIo == 1) nand_.command_w(d);
    if (a - kFlashIo == 2) nand_.address_w(d);
    return;
  }
  if (a - kSound < 8) {
    // ymz770_device::write at the CPU's time (MAME's scheduler time while the CPU runs is its local time). MAME skips
    // the stream update at time zero; no write can come then, the CPU having run instructions before it.
    sound_.write(a - kSound, d, sound_sample_at(cpu_->now()));
    return;
  }
  report("a write", a);
}

bool Cv1kBus::writable(uint32_t address) const { return address - kRamBase < kRamSize; }

// The SH7709S's own map (cache_7709s_map) takes 0xF0000000-0xF0FFFFFF over cv1k.cpp's RAM there: MAME builds the
// CPU's internal map last, so it wins (address_map's constructor, src/emu/addrmap.cpp). With the CPU's cache timing
// the runner does the same; without it the RAM stays, as the interpreter-matched runner had it. A 32-bit handler:
// an access reads or writes its bytes of the word it falls in.
bool Cv1kBus::cache_array(uint32_t address) const {
  return address - kCacheRam < kCacheRamSize && cpu_->cache_timing();
}

uint32_t Cv1kBus::read_other(uint32_t address, int size) {
  if (Sh7709sOnChip::claims(address)) return onchip_.read(address, size);
  if (cache_array(address)) {
    const int shift = 8 * (4 - size - static_cast<int>(address & 3));
    const uint32_t word = cpu_->cache_address_array_read((address - kCacheRam) >> 2);
    return size == 4 ? word : (word >> shift) & ((1u << (8 * size)) - 1);
  }
  if (address - Cv1kBlitter::kBase <= Cv1kBlitter::kLast - Cv1kBlitter::kBase) {
    // blitter_r is a 32-bit handler: the access reads its bytes of the word it falls in.
    const uint32_t offset = (address - Cv1kBlitter::kBase) & ~3u;
    const int shift = 8 * (4 - size - static_cast<int>(address & 3));
    const uint32_t word = blitter_.read(offset);
    return size == 4 ? word : (word >> shift) & ((1u << (8 * size)) - 1);
  }
  uint32_t v = 0;
  for (int i = 0; i < size; ++i) {
    const uint32_t a = address + static_cast<uint32_t>(i);
    uint8_t b = 0;
    if (a < kRomRegionSize)
      b = rom_[a % rom_.size()];
    else if (a - kRamBase < kRamSize)
      b = ram_[a - kRamBase];
    else if (a - kCacheRam < kCacheRamSize)
      b = cache_ram_[a - kCacheRam];
    else
      b = read_device_byte(a);
    v = (v << 8) | b;
  }
  return v;
}

void Cv1kBus::write_other(uint32_t address, int size, uint32_t data) {
  if (Sh7709sOnChip::claims(address)) {
    onchip_.write(address, size, data);
    return;
  }
  if (cache_array(address)) {
    const int shift = 8 * (4 - size - static_cast<int>(address & 3));
    cpu_->cache_address_array_write((address - kCacheRam) >> 2, size == 4 ? data : data << shift);
    return;
  }
  if (address - Cv1kBlitter::kBase <= Cv1kBlitter::kLast - Cv1kBlitter::kBase) {
    const uint32_t offset = (address - Cv1kBlitter::kBase) & ~3u;
    const int shift = 8 * (4 - size - static_cast<int>(address & 3));
    const uint32_t mask = size == 4 ? 0xffffffffu : ((1u << (8 * size)) - 1) << shift;
    blitter_.write(offset, size == 4 ? data : data << shift, mask);
    return;
  }
  // GUESS: a 16- or 32-bit write to the sound chip reaches its byte handler one lane at a time in address order. How
  // MAME orders the lanes was not read; the game's writes seen so far are bytes, and a wider one is reported.
  if (size != 1 && address - kSound < 8) report("a wider-than-byte sound chip write", address);
  for (int i = 0; i < size; ++i) {
    const uint32_t a = address + static_cast<uint32_t>(i);
    const auto b = static_cast<uint8_t>(data >> (8 * (size - 1 - i)));
    if (a < kRomRegionSize) continue;  // .nopw()
    if (a - kRamBase < kRamSize) {
      ram_[a - kRamBase] = b;
      ram_written_[(a - kRamBase) >> kRamPageShift] = 1;
    } else if (a - kCacheRam < kCacheRamSize) {
      cache_ram_[a - kCacheRam] = b;
      cache_written_[(a - kCacheRam) >> kRamPageShift] = 1;
    }
    else
      write_device_byte(a, b);
  }
}

// Reads of the 8 bytes at idle_ram_ go through speedup_r first (an aligned access of any size lies inside the 8 bytes
// or outside them).
uint8_t Cv1kBus::read8(uint32_t a) {
  if ((a & ~7u) == idle_ram_) speedup({cpu_->now(), 0});
  if (a - kRamBase < kRamSize) return ram_[a - kRamBase];
  return static_cast<uint8_t>(read_other(a, 1));
}

uint16_t Cv1kBus::read16(uint32_t a) {
  if ((a & ~7u) == idle_ram_) speedup({cpu_->now(), 0});
  if (a - kRamBase < kRamSize - 1) {
    const uint8_t *p = ram_.data() + (a - kRamBase);
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
  }
  if (a < kRomRegionSize - 1) {
    const uint8_t *p = rom_.data() + (a % rom_.size());
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
  }
  return static_cast<uint16_t>(read_other(a, 2));
}

uint32_t Cv1kBus::read32(uint32_t a) {
  if ((a & ~7u) == idle_ram_) speedup({cpu_->now(), 0});
  if (a - kRamBase < kRamSize - 3) {
    const uint8_t *p = ram_.data() + (a - kRamBase);
    return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3];
  }
  return read_other(a, 4);
}

void Cv1kBus::write8(uint32_t a, uint8_t d) {
  if (a - kRamBase < kRamSize) {
    ram_[a - kRamBase] = d;
    ram_written_[(a - kRamBase) >> kRamPageShift] = 1;
    return;
  }
  write_other(a, 1, d);
}

void Cv1kBus::write16(uint32_t a, uint16_t d) {
  if (a - kRamBase < kRamSize - 1) {
    uint8_t *p = ram_.data() + (a - kRamBase);
    p[0] = static_cast<uint8_t>(d >> 8);
    p[1] = static_cast<uint8_t>(d);
    ram_written_[(a - kRamBase) >> kRamPageShift] = 1;
    ram_written_[(a - kRamBase + 1) >> kRamPageShift] = 1;
    return;
  }
  write_other(a, 2, d);
}

void Cv1kBus::write32(uint32_t a, uint32_t d) {
  if (a - kRamBase < kRamSize - 3) {
    uint8_t *p = ram_.data() + (a - kRamBase);
    p[0] = static_cast<uint8_t>(d >> 24);
    p[1] = static_cast<uint8_t>(d >> 16);
    p[2] = static_cast<uint8_t>(d >> 8);
    p[3] = static_cast<uint8_t>(d);
    ram_written_[(a - kRamBase) >> kRamPageShift] = 1;
    ram_written_[(a - kRamBase + 3) >> kRamPageShift] = 1;
    return;
  }
  write_other(a, 4, d);
}

}  // namespace ibara
