// license:BSD-3-Clause
// copyright-holders:R. Belmont
// Adapted from MAME 0.289 src/devices/cpu/sh/sh4.cpp, sh3comn.cpp, sh4comn.cpp, sh4tmu.cpp and sh4dmac.cpp (see
// sh7709s_onchip.h).
#include "sh7709s_onchip.h"

#include <cstdio>
#include <iterator>

namespace ibara {
namespace {

// Registers whose MAME handlers only keep what is written (COMBINE_DATA) and give it back, with the values
// sh3_base_device::device_start and device_reset give them. Address, size in bytes, value at reset.
struct PlainReg {
  uint32_t address;
  uint8_t size;
  uint32_t reset;
};

constexpr PlainReg kPlainRegs[] = {
    // CCN (sh34_base_device::device_reset: m_ccr = 0; device_start: m_tea = 0)
    {0xffffffec, 4, 0x00000000},  // CCR
    {0xfffffffc, 4, 0x00000000},  // TEA
    // CPG
    {0xffffff80, 2, 0x0102},  // FRQCR
    // BSC
    {0xffffff60, 2, 0x0000},  // BCR1
    {0xffffff62, 2, 0x3ff0},  // BCR2
    {0xffffff64, 2, 0x3ff3},  // WCR1
    {0xffffff66, 2, 0xffff},  // WCR2
    {0xffffff68, 2, 0x0000},  // MCR
    {0xffffff6c, 2, 0x0000},  // PCR
    {0xffffff6e, 2, 0x0000},  // RTCSR
    {0xffffff70, 2, 0x0000},  // RTCNT
    {0xffffff72, 2, 0x0000},  // RTCOR
    {0xffffff74, 2, 0x0000},  // RFCR
    // INTC
    {0xfffffee0, 2, 0x0000},  // ICR0
    {0xfffffee4, 2, 0x0000},  // IPRB
    {0x04000010, 2, 0x0000},  // ICR1
    // PORT control
    {0x04000100, 2, 0x0000},  // PACR
    {0x04000102, 2, 0x0000},  // PBCR
    {0x04000104, 2, 0xaaaa},  // PCCR
    {0x04000106, 2, 0xaa8a},  // PDCR
    {0x04000108, 2, 0xaaaa},  // PECR
    {0x0400010a, 2, 0xaaaa},  // PFCR
    {0x0400010c, 2, 0xaaaa},  // PGCR
    {0x0400010e, 2, 0xaaaa},  // PHCR
    {0x04000110, 2, 0x0000},  // PJCR
    {0x04000112, 2, 0x0000},  // PKCR
    {0x04000114, 2, 0x0000},  // PLCR
    {0x04000116, 2, 0xa888},  // SCPCR
    {0x04000136, 1, 0x00},    // SCPDR (scpdr_r gives back m_scpdr, not the port)
};
static_assert(std::size(kPlainRegs) == 29, "kPlainRegCount in sh7709s_onchip.h");
// Where some of them are in the table.
constexpr size_t kCcr = 0, kBcr2 = 4, kWcr1 = 5, kWcr2 = 6, kMcr = 7;
static_assert(kPlainRegs[kCcr].address == 0xffffffec && kPlainRegs[kBcr2].address == 0xffffff62 &&
              kPlainRegs[kWcr1].address == 0xffffff64 && kPlainRegs[kWcr2].address == 0xffffff66 &&
              kPlainRegs[kMcr].address == 0xffffff68);
constexpr uint32_t kBscFirst = 0xffffff62, kBscLast = 0xffffff69;  // BCR2 to MCR
constexpr uint32_t kCcrLow = 0xffffffef;                            // CCR's low byte (CE, WT, CB, CF, RA)

constexpr uint32_t kWtcnt = 0xffffff84;  // read as a byte at 84, written as a word at 84-85
constexpr uint32_t kWtcsr = 0xffffff86;  // read as a byte at 86, written as a word at 86-87
// Port data registers PADR-PLDR (port_map: 0x04000120 to 0x04000134, one byte every two): padr_r..pldr_r read
// the board's port, padr_w..pldr_w keep the value (which the reads do not give back) and write the port.
constexpr uint32_t kPortDataFirst = 0x04000120, kPortDataLast = 0x04000134;
constexpr char kPortNames[] = "ABCDEFGHJKL";
static_assert(std::size(kPortNames) - 1 == (kPortDataLast - kPortDataFirst) / 2 + 1, "one name per port");

// The port whose data register is at a, or 0.
char port_at(uint32_t a) {
  if (a < kPortDataFirst || a > kPortDataLast || (a & 1)) return 0;
  return kPortNames[(a - kPortDataFirst) / 2];
}
constexpr uint32_t kSdmrFirst = 0xfffd0000, kSdmrLast = 0xffffeffe;  // SDRAM mode: the address is the data

// Registers whose handlers do more than keep the value: one handler call per access, with the bytes it covers.
enum class Reg {
  tra, expevt, intevt, intevt2, irr0, ipra, iprc,
  tocr, tstr, tcor, tcnt, tcr, tcpr2,
  sar, dar, dmatcr, chcr, dmaor,
};

struct HandlerReg {
  uint32_t address;
  uint8_t size;
  Reg reg;
  int unit;  // the TMU or DMA channel
};

constexpr HandlerReg kHandlerRegs[] = {
    // ccn_map
    {0xffffffd0, 4, Reg::tra, 0},
    {0xffffffd4, 4, Reg::expevt, 0},
    {0xffffffd8, 4, Reg::intevt, 0},
    // intc_map, intc_7709_map
    {0x04000000, 4, Reg::intevt2, 0},
    {0x04000004, 1, Reg::irr0, 0},
    {0xfffffee2, 2, Reg::ipra, 0},
    {0x04000016, 2, Reg::iprc, 0},
    // tmu_map
    {0xfffffe90, 1, Reg::tocr, 0},
    {0xfffffe92, 1, Reg::tstr, 0},
    {0xfffffe94, 4, Reg::tcor, 0},
    {0xfffffe98, 4, Reg::tcnt, 0},
    {0xfffffe9c, 2, Reg::tcr, 0},
    {0xfffffea0, 4, Reg::tcor, 1},
    {0xfffffea4, 4, Reg::tcnt, 1},
    {0xfffffea8, 2, Reg::tcr, 1},
    {0xfffffeac, 4, Reg::tcor, 2},
    {0xfffffeb0, 4, Reg::tcnt, 2},
    {0xfffffeb4, 2, Reg::tcr, 2},
    {0xfffffeb8, 4, Reg::tcpr2, 0},
    // dmac_7709_map
    {0x04000020, 4, Reg::sar, 0},
    {0x04000024, 4, Reg::dar, 0},
    {0x04000028, 4, Reg::dmatcr, 0},
    {0x0400002c, 4, Reg::chcr, 0},
    {0x04000030, 4, Reg::sar, 1},
    {0x04000034, 4, Reg::dar, 1},
    {0x04000038, 4, Reg::dmatcr, 1},
    {0x0400003c, 4, Reg::chcr, 1},
    {0x04000040, 4, Reg::sar, 2},
    {0x04000044, 4, Reg::dar, 2},
    {0x04000048, 4, Reg::dmatcr, 2},
    {0x0400004c, 4, Reg::chcr, 2},
    {0x04000050, 4, Reg::sar, 3},
    {0x04000054, 4, Reg::dar, 3},
    {0x04000058, 4, Reg::dmatcr, 3},
    {0x0400005c, 4, Reg::chcr, 3},
    {0x04000060, 2, Reg::dmaor, 0},
};

const HandlerReg *find_handler(uint32_t a) {
  for (const HandlerReg &r : kHandlerRegs)
    if (a >= r.address && a < r.address + r.size) return &r;
  return nullptr;
}

void combine(uint32_t &target, uint32_t data, uint32_t mask) { target = (target & ~mask) | (data & mask); }

constexpr int kTimerTmu0 = 0, kTimerDma0 = 3;

// The TMU's clock: MAME's sh4_parse_configuration with the board's MD0-MD2 all 0 gives m_pm_clock = 102.4 MHz / 4,
// so one count is 4 CPU cycles (attotime::from_hz(25,600,000) is 39,062,500,000 attoseconds, 4 cycles exactly).
constexpr uint32_t kPmClock = 25'600'000;
constexpr uint64_t kCyclesPerPmTick = 4;
constexpr uint64_t kCpuClock = 102'400'000;
static_assert(kAttosecondsPerCycle == 9'765'625'000);  // event_time.h
constexpr uint32_t kTcntDiv[8] = {4, 16, 64, 256, 1024, 1, 1, 1};

// sh4dmac.h
constexpr uint32_t CHCR_DM = 0x0000c000, CHCR_SM = 0x00003000, CHCR_RS = 0x00000f00;
constexpr uint32_t CHCR_IE = 0x00000004, CHCR_TE = 0x00000002;
constexpr uint32_t DMAOR_DDT = 0x8000, DMAOR_AE = 0x0004, DMAOR_NMIF = 0x0002, DMAOR_DME = 0x0001;
constexpr int kSh3DmaSize[4] = {1, 2, 4, 16};
constexpr uint32_t SH34_AM = 0x1fffffff;

}  // namespace

void Sh7709sOnChip::reset() {
  for (size_t i = 0; i < std::size(kPlainRegs); ++i) values_[i] = kPlainRegs[i].reset;
  wtcnt_ = 0;
  wtcsr_ = 0;
  // sh34_base_device::device_reset: IPRA, IPRC 0; TCOR/TCNT 0xffffffff, TCR/TOCR/TSTR/TCPR2 0; the DMA registers 0;
  // every timer off. sh3_base_device::device_reset: IRR0 0.
  ipra_ = 0;
  iprc_ = 0;
  irr0_ = 0;
  tmu_ = Tmu{};
  for (int i = 0; i < 3; ++i) tmu_.tcor[i] = tmu_.tcnt[i] = 0xffffffff;
  dmac_ = Dmac{};
  for (int i = 0; i < kTimerCount; ++i) timer_set_[i] = false;
}

void Sh7709sOnChip::report(const char *what, uint32_t address) {
  if (reported_.size() >= 32 || !reported_.insert(address).second) return;
  std::fprintf(stderr, "ibara-headless: %s of on-chip register %08X is not modelled\n", what, address);
}

std::optional<uint64_t> Sh7709sOnChip::timer_expiry(int timer) const {
  if (!timer_set_[timer]) return std::nullopt;
  return timer_expire_[timer];
}

void Sh7709sOnChip::timer_fire(int timer) {
  if (timer < kTimerDma0)
    tmu_underflow(timer - kTimerTmu0);
  else
    dma_end(timer - kTimerDma0);
}

// emu_timer::adjust. It aborts the CPU's timeslice when the timer becomes the earliest; the machine then looks for
// its next event again, which comes to the same thing when it is not the earliest, so every adjust aborts here.
void Sh7709sOnChip::set_timer(int timer, uint64_t when) {
  timer_set_[timer] = true;
  timer_expire_[timer] = when;
  cpu_->abort_timeslice();
}

// ---- TMU (sh4tmu.cpp) ----

// compute_ticks_timer: the count left, from the time left until the channel's timer fires, in floating point as MAME
// computes it: (remaining().as_double() * hertz / divisor) - 1, converted to uint32_t.
uint32_t Sh7709sOnChip::tmu_ticks(int which, uint32_t tcr) const {
  const uint64_t now = cpu_->now();
  const uint64_t expire = timer_expire_[kTimerTmu0 + which];
  const uint64_t left = expire > now ? expire - now : 0;  // remaining(): zero once due
  // attotime::as_double: double(seconds) + double(attoseconds) * 1e-18
  const uint64_t seconds = left / kCpuClock;
  const uint64_t attoseconds = (left % kCpuClock) * kAttosecondsPerCycle;
  const double remaining = static_cast<double>(seconds) + static_cast<double>(attoseconds) * 1e-18;
  const double ret = ((remaining * static_cast<double>(kPmClock)) / static_cast<double>(kTcntDiv[tcr & 7])) - 1;
  // GUESS: MAME converts a double of -1 (no time left) straight to uint32_t, which C++ leaves undefined; an x86-64
  // build converts through a 64-bit integer, giving 0xFFFFFFFF.
  return static_cast<uint32_t>(static_cast<int64_t>(ret));
}

// sh4_timer_recompute: the channel's timer fires (TCNT + 1) counts from `now`.
void Sh7709sOnChip::tmu_recompute(int which, uint64_t now) {
  const uint64_t counts = uint64_t{tmu_.tcnt[which]} + 1;
  set_timer(kTimerTmu0 + which, now + counts * kCyclesPerPmTick * kTcntDiv[tmu_.tcr[which] & 7]);
}

// sh4_timer_callback
void Sh7709sOnChip::tmu_underflow(int which) {
  const uint64_t when = timer_expire_[kTimerTmu0 + which];
  tmu_.tcnt[which] = tmu_.tcor[which];
  tmu_recompute(which, when);
  tmu_.tcr[which] |= 0x100;
  if (tmu_.tcr[which] & 0x20) cpu_->exception_request(Sh3::kIntcTuni0 + which);
}

void Sh7709sOnChip::tstr_w(uint8_t data) {
  const uint32_t chg = tmu_.tstr ^ data;
  tmu_.tstr = data;
  for (int i = 0; i < 3; ++i) {
    if (!(chg & (1u << i))) continue;
    if (!(tmu_.tstr & (1u << i))) {
      tmu_.tcnt[i] = tmu_ticks(i, tmu_.tcr[i]);
      timer_set_[kTimerTmu0 + i] = false;  // adjust(attotime::never)
    } else {
      tmu_recompute(i, cpu_->now());
    }
  }
}

void Sh7709sOnChip::tcr_w(int which, uint32_t data, uint32_t mask) {
  const uint32_t old = tmu_.tcr[which];
  combine(tmu_.tcr[which], data, mask);
  if (tmu_.tstr & (1u << which)) {
    tmu_.tcnt[which] = tmu_ticks(which, old);
    tmu_recompute(which, cpu_->now());
  }
  if (!(tmu_.tcr[which] & 0x20) || !(tmu_.tcr[which] & 0x100)) cpu_->exception_unrequest(Sh3::kIntcTuni0 + which);
}

void Sh7709sOnChip::tcnt_w(int which, uint32_t data, uint32_t mask) {
  combine(tmu_.tcnt[which], data, mask);
  if (tmu_.tstr & (1u << which)) tmu_recompute(which, cpu_->now());
}

// ---- DMAC (sh4dmac.cpp) ----

// sh4_dmac_callback
void Sh7709sOnChip::dma_end(int channel) {
  timer_set_[kTimerDma0 + channel] = false;
  dmac_.dmatcr[channel] = 0;
  dmac_.chcr[channel] |= CHCR_TE;
  if (dmac_.chcr[channel] & CHCR_IE) cpu_->exception_request(Sh3::kIntcDmte0 + channel);
}

// sh4_dmac_check
void Sh7709sOnChip::dmac_check(int channel) {
  const uint32_t chcr = dmac_.chcr[channel];
  if (chcr & dmac_.dmaor & DMAOR_DME) {
    const uint32_t rs = (chcr & CHCR_RS) >> 8;
    if (rs < 2 || rs > 6) return;
    if (!timer_set_[kTimerDma0 + channel] && !(chcr & CHCR_TE) && !(dmac_.dmaor & (DMAOR_AE | DMAOR_NMIF))) {
      if (rs > 3) {
        dma_transfer(channel);
      } else if ((dmac_.dmaor & DMAOR_DDT) == 0) {
        // sh4_dma_transfer_device: the channel waits for a device the board does not have (nothing is mapped at
        // SH4_IOPORT_DMA), so it stays busy.
        std::fprintf(stderr, "ibara-headless: DMA channel %d waits for a device, which is not modelled\n", channel);
        timer_set_[kTimerDma0 + channel] = true;
        timer_expire_[kTimerDma0 + channel] = UINT64_MAX;
      }
    }
  } else if (timer_set_[kTimerDma0 + channel]) {
    timer_set_[kTimerDma0 + channel] = false;  // cancelled in flight, all data already moved
  }
}

// sh4_dma_transfer with timermode 1: all the data moves now, through the CPU's program space, and the channel's end
// comes 2 x count + 1 CPU cycles later. MAME works on copies of SAR, DAR and DMATCR (sh4_dmac_check passes locals),
// so the registers keep what was written; DMATCR becomes 0 at the end. A transfer size of 16 bytes moves nothing
// (MAME's switch has no case for it).
void Sh7709sOnChip::dma_transfer(int channel) {
  const uint32_t chcr = dmac_.chcr[channel];
  const uint32_t incd = (chcr & CHCR_DM) >> 14;
  const uint32_t incs = (chcr & CHCR_SM) >> 12;
  const int size = kSh3DmaSize[(chcr >> 3) & 3];
  if (incd == 3 || incs == 3) return;  // bad increment values

  uint32_t src = dmac_.sar[channel];
  uint32_t dst = dmac_.dar[channel];
  uint32_t count = dmac_.dmatcr[channel];
  if (!count) count = 0x1000000;

  set_timer(kTimerDma0 + channel, cpu_->now() + 2 * uint64_t{count} + 1);

  Sh3Bus &bus = cpu_->bus();
  src &= SH34_AM;
  dst &= SH34_AM;
  switch (size) {
    case 1:
      for (; count > 0; count--) {
        if (incs == 2) src--;
        if (incd == 2) dst--;
        bus.write8(dst & SH34_AM, bus.read8(src & SH34_AM));
        if (incs == 1) src++;
        if (incd == 1) dst++;
      }
      break;
    case 2:
      src &= ~1u;
      dst &= ~1u;
      for (; count > 0; count--) {
        if (incs == 2) src -= 2;
        if (incd == 2) dst -= 2;
        bus.write16(dst & SH34_AM, bus.read16(src & SH34_AM));
        if (incs == 1) src += 2;
        if (incd == 1) dst += 2;
      }
      break;
    case 4:
      src &= ~3u;
      dst &= ~3u;
      for (; count > 0; count--) {
        if (incs == 2) src -= 4;
        if (incd == 2) dst -= 4;
        bus.write32(dst & SH34_AM, bus.read32(src & SH34_AM));
        if (incs == 1) src += 4;
        if (incd == 1) dst += 4;
      }
      break;
    default:
      break;
  }
}

void Sh7709sOnChip::dmaor_w(uint32_t data, uint32_t mask) {
  const uint32_t old = dmac_.dmaor;
  combine(dmac_.dmaor, data, mask);
  if ((dmac_.dmaor & DMAOR_AE) && (~old & DMAOR_AE)) dmac_.dmaor &= ~DMAOR_AE;
  if ((dmac_.dmaor & DMAOR_NMIF) && (~old & DMAOR_NMIF)) dmac_.dmaor &= ~DMAOR_NMIF;
  for (int i = 0; i < 4; ++i) dmac_check(i);
}

// ---- INTC ----

// sh34_base_device::ipra_w: TMU0, TMU1, TMU2 and RTC priorities, four bits each from the top.
void Sh7709sOnChip::ipra_w(uint32_t data, uint32_t mask) {
  uint32_t v = ipra_;
  combine(v, data, mask);
  ipra_ = static_cast<uint16_t>(v);
  for (int e : {Sh3::kIntcAti, Sh3::kIntcPri, Sh3::kIntcCui}) cpu_->set_exception_priority(e, ipra_ & 0x000f);
  cpu_->set_exception_priority(Sh3::kIntcTuni0 + 2, (ipra_ & 0x00f0) >> 4);
  cpu_->set_exception_priority(Sh3::kIntcTicpi2, (ipra_ & 0x00f0) >> 4);
  cpu_->set_exception_priority(Sh3::kIntcTuni0 + 1, (ipra_ & 0x0f00) >> 8);
  cpu_->set_exception_priority(Sh3::kIntcTuni0 + 0, (ipra_ & 0xf000) >> 12);
  cpu_->exception_recompute();
}

// sh3_base_device::iprc_w: IRL0-IRL3 priorities, four bits each from the bottom.
void Sh7709sOnChip::iprc_w(uint32_t data, uint32_t mask) {
  uint32_t v = iprc_;
  combine(v, data, mask);
  iprc_ = static_cast<uint16_t>(v);
  for (int i = 0; i < 4; ++i) cpu_->set_exception_priority(Sh3::kIntcIrl0 + i, (iprc_ >> (4 * i)) & 0xf);
  cpu_->exception_recompute();
}

// sh3_base_device::irr0_w: keeps the value; a 0 in bits 0-3 clears that IRL line (execute_set_input).
void Sh7709sOnChip::irr0_w(uint32_t data, uint32_t mask) {
  uint32_t v = irr0_;
  combine(v, data, mask);
  irr0_ = static_cast<uint8_t>(v);
  for (int i = 0; i < 4; ++i)
    if (!(data & (1u << i))) cpu_->execute_set_input(i, false);
}

// ---- Access ----

bool Sh7709sOnChip::handler_read(uint32_t a, uint8_t &out) {
  const HandlerReg *r = find_handler(a);
  if (!r) return false;
  const int u = r->unit;
  uint32_t v = 0;
  switch (r->reg) {
    case Reg::tra: v = cpu_->tra(); break;
    case Reg::expevt: v = cpu_->expevt(); break;
    case Reg::intevt: v = cpu_->intevt(); break;
    case Reg::intevt2: v = cpu_->intevt2(); break;
    case Reg::irr0: v = irr0_; break;
    case Reg::ipra: v = ipra_; break;
    case Reg::iprc: v = iprc_; break;
    case Reg::tocr: v = tmu_.tocr; break;
    case Reg::tstr: v = tmu_.tstr; break;
    case Reg::tcor: v = tmu_.tcor[u]; break;
    case Reg::tcnt: v = (tmu_.tstr & (1u << u)) ? tmu_ticks(u, tmu_.tcr[u]) : tmu_.tcnt[u]; break;
    case Reg::tcr: v = tmu_.tcr[u]; break;
    case Reg::tcpr2: v = tmu_.tcpr2; break;
    case Reg::sar: v = dmac_.sar[u]; break;
    case Reg::dar: v = dmac_.dar[u]; break;
    case Reg::dmatcr: v = dmac_.dmatcr[u]; break;
    case Reg::chcr: v = dmac_.chcr[u]; break;
    case Reg::dmaor: v = dmac_.dmaor; break;
  }
  out = static_cast<uint8_t>(v >> (8 * (r->address + r->size - 1 - a)));
  return true;
}

// Calls each handler register's write handler once, with the bytes of the access that fall in it.
bool Sh7709sOnChip::handler_write(uint32_t address, int size, uint32_t data) {
  bool any = false;
  for (const HandlerReg &r : kHandlerRegs) {
    uint32_t rdata = 0, rmask = 0;
    for (int i = 0; i < size; ++i) {
      const uint32_t a = address + static_cast<uint32_t>(i);
      if (a < r.address || a >= r.address + r.size) continue;
      const int shift = 8 * static_cast<int>(r.address + r.size - 1 - a);
      rdata |= ((data >> (8 * (size - 1 - i))) & 0xff) << shift;
      rmask |= uint32_t{0xff} << shift;
    }
    if (!rmask) continue;
    any = true;
    const int u = r.unit;
    auto cpu_reg = [&](uint32_t (Sh3::*get)() const, void (Sh3::*set)(uint32_t)) {
      uint32_t v = (cpu_->*get)();
      combine(v, rdata, rmask);
      (cpu_->*set)(v);
    };
    switch (r.reg) {
      case Reg::tra: cpu_reg(&Sh3::tra, &Sh3::set_tra); break;
      case Reg::expevt: cpu_reg(&Sh3::expevt, &Sh3::set_expevt); break;
      case Reg::intevt: cpu_reg(&Sh3::intevt, &Sh3::set_intevt); break;
      case Reg::intevt2: cpu_reg(&Sh3::intevt2, &Sh3::set_intevt2); break;
      case Reg::irr0: irr0_w(rdata, rmask); break;
      case Reg::ipra: ipra_w(rdata, rmask); break;
      case Reg::iprc: iprc_w(rdata, rmask); break;
      case Reg::tocr: tmu_.tocr = static_cast<uint8_t>(rdata); break;
      case Reg::tstr: tstr_w(static_cast<uint8_t>(rdata)); break;
      case Reg::tcor: combine(tmu_.tcor[u], rdata, rmask); break;
      case Reg::tcnt: tcnt_w(u, rdata, rmask); break;
      case Reg::tcr: tcr_w(u, rdata, rmask); break;
      case Reg::tcpr2: combine(tmu_.tcpr2, rdata, rmask); break;
      case Reg::sar: combine(dmac_.sar[u], rdata, rmask); break;
      case Reg::dar: combine(dmac_.dar[u], rdata, rmask); break;
      case Reg::dmatcr: combine(dmac_.dmatcr[u], rdata, rmask); break;
      case Reg::chcr:
        combine(dmac_.chcr[u], rdata, rmask);
        dmac_check(u);
        break;
      case Reg::dmaor: dmaor_w(rdata, rmask); break;
    }
  }
  return any;
}

uint8_t Sh7709sOnChip::read_byte(uint32_t a) {
  uint8_t handled = 0;
  if (handler_read(a, handled)) return handled;
  for (size_t i = 0; i < std::size(kPlainRegs); ++i) {
    const PlainReg &r = kPlainRegs[i];
    if (a >= r.address && a < r.address + r.size)
      return static_cast<uint8_t>(values_[i] >> (8 * (r.address + r.size - 1 - a)));
  }
  if (a == kWtcnt) return static_cast<uint8_t>(wtcnt_);
  if (a == kWtcsr) return static_cast<uint8_t>(wtcsr_);
  if (const char port = port_at(a)) return ports_.read_port(port);  // pXdr_r: m_io->read_qword(SH3_PORT_X)
  if (a >= kSdmrFirst && a <= kSdmrLast) return 0;  // sdmr_r
  missed_ = true;
  return 0;
}

void Sh7709sOnChip::write_byte(uint32_t a, uint8_t data) {
  for (size_t i = 0; i < std::size(kPlainRegs); ++i) {
    const PlainReg &r = kPlainRegs[i];
    if (a >= r.address && a < r.address + r.size) {
      const int shift = 8 * static_cast<int>(r.address + r.size - 1 - a);
      values_[i] = (values_[i] & ~(uint32_t{0xff} << shift)) | (uint32_t{data} << shift);
      return;
    }
  }
  if (const char port = port_at(a)) {
    ports_.write_port(port, data);
    return;
  }
  if (a >= kSdmrFirst && a <= kSdmrLast) return;  // sdmr_w only logs
  missed_ = true;
}

uint32_t Sh7709sOnChip::read(uint32_t address, int size) {
  missed_ = false;
  uint32_t v = 0;
  for (int i = 0; i < size; ++i) v = (v << 8) | read_byte(address + static_cast<uint32_t>(i));
  if (missed_) report("a read", address);
  return v;
}

void Sh7709sOnChip::write(uint32_t address, int size, uint32_t data) {
  missed_ = false;
  const uint32_t old_ccr = values_[kCcr];
  for (int i = 0; i < size; ++i) {
    const uint32_t a = address + static_cast<uint32_t>(i);
    const uint8_t byte = static_cast<uint8_t>(data >> (8 * (size - 1 - i)));
    if (find_handler(a)) continue;  // handler_write below
    // wtcnt_w and wtcsr_w are word handlers that only take a write whose high byte is the key (0x5A, 0xA5).
    if (a == kWtcnt || a == kWtcnt + 1 || a == kWtcsr || a == kWtcsr + 1) {
      const uint32_t base = a & ~1u;
      if (a != base && i > 0) continue;  // the low byte was handled with its high byte
      uint16_t word = 0, mask = 0;
      for (int j = 0; j < 2; ++j) {
        const int k = static_cast<int>(base + static_cast<uint32_t>(j) - address);
        if (k < 0 || k >= size) continue;
        const int shift = 8 * (1 - j);
        word = static_cast<uint16_t>(word | (static_cast<uint8_t>(data >> (8 * (size - 1 - k))) << shift));
        mask = static_cast<uint16_t>(mask | (0xff << shift));
      }
      uint16_t &reg = base == kWtcnt ? wtcnt_ : wtcsr_;
      const uint16_t key = base == kWtcnt ? 0x5a00 : 0xa500;
      if ((word & 0xff00) == key) reg = static_cast<uint16_t>((reg & ~mask) | (word & mask));
      continue;
    }
    write_byte(a, byte);
  }
  handler_write(address, size, data);
  if (missed_) report("a write", address);
  if (address <= kBscLast && address + static_cast<uint32_t>(size) > kBscFirst) {
    // The bus state controller's wait and SDRAM settings, which the CPU's cache timing reads.
    Sh7709sCache::Bsc bsc;
    bsc.bcr2 = static_cast<uint16_t>(values_[kBcr2]);
    bsc.wcr1 = static_cast<uint16_t>(values_[kWcr1]);
    bsc.wcr2 = static_cast<uint16_t>(values_[kWcr2]);
    bsc.mcr = static_cast<uint16_t>(values_[kMcr]);
    cpu_->set_bsc(bsc);
  }
  // sh7709s_device::ccr_w (cache timing only): the CF bit (3) invalidates the cache and is masked out of the write.
  // MAME does this with its interpreter too; the interpreter here keeps the bit, as it did before the cache timing.
  if (cpu_->cache_timing() && address <= kCcrLow && address + static_cast<uint32_t>(size) > kCcrLow) {
    const auto low = static_cast<uint8_t>(data >> (8 * (size - 1 - static_cast<int>(kCcrLow - address))));
    if (low & 0x08) cpu_->cache_invalidate();
    values_[kCcr] = (values_[kCcr] & ~uint32_t{0x08}) | (old_ccr & 0x08);
  }
}

}  // namespace ibara
