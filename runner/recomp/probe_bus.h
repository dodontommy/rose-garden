// ibara-recomp-check's bus: between the CPU and the board's (Cv1kBus), it passes accesses through, records them with
// what the devices did to the CPU while they ran, or replays a recording to a second run of the same instructions and
// names the first access that differs.
//
// Plain memory (work RAM, and ROM for reads) is not part of the recording: the translated blocks reach work RAM
// themselves, without the bus, so what they do there is compared in RAM afterwards (BlockChecker). The recording keeps
// the writes a device made into RAM while the CPU accessed it (a DMA), which a replay makes again after that access.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "event_time.h"
#include "sh3.h"
#include "sh7709s_cache.h"

namespace ibara::recomp {

// The CPU state a device may change while the CPU accesses it (abort_timeslice, spin_until, interrupt requests and
// priorities, the exception registers, the cache's address array and the bus state controller).
struct DeviceSide {
  int icount = 0, slice_stolen = 0, pending_irq = 0;
  bool aborted = false, test_irq = false;
  std::optional<When> spin_end;
  uint32_t tra = 0, expevt = 0, intevt = 0, intevt2 = 0;
  uint32_t priority[Sh3::kIntcCount] = {};
  bool requesting[Sh3::kIntcCount] = {};
  bool line_state[5] = {}, line_held[5] = {};

  void take(Sh3 &cpu);
  void give(Sh3 &cpu) const;
  // The first field that differs, or empty.
  std::string differs(const DeviceSide &o) const;
};

// Whether two cache models hold the same (compared by their saved state, not their padding).
bool same_cache(const Sh7709sCache &a, const Sh7709sCache &b);

class ProbeBus final : public Sh3Bus {
 public:
  // `ram` and `rom` as the board maps them (the board's own vectors), `idle_ram` the 8 bytes whose read spins the CPU,
  // `ram_written` the board's flag per page of RAM (Sh3Bus::Direct).
  ProbeBus(Sh3Bus &board, const std::vector<uint8_t> &rom, std::vector<uint8_t> &ram, uint32_t idle_ram)
      : board_(board), rom_(rom), ram_(ram), idle_ram_(idle_ram) {}
  void attach(Sh3 &cpu) { cpu_ = &cpu; }
  // Set while the CPU's read is an instruction fetch or the code model's (Stepper::set_fetch_flag).
  bool *fetch_flag() { return &fetching_; }

  enum class Mode { pass, record, replay };
  void pass();
  void record();
  // Replays from the start of the recording.
  void replay();
  // Device accesses replayed so far, and recorded.
  size_t position() const { return position_; }
  size_t recorded() const { return log_.size(); }
  // The first difference a replay met, or empty.
  const std::string &difference() const { return difference_; }
  // A register a device changed while the recording poisoned it (see access), or RAM a device other than the DMAC
  // wrote; empty when neither happened.
  const std::string &poisoned() const { return poisoned_; }

  // The writes into work RAM a device made while the CPU accessed it (a DMA), in order.
  struct RamWrite {
    uint32_t offset;  // from the RAM's start
    uint8_t size;
    uint8_t after[4];
  };
  std::vector<uint8_t> &ram() { return ram_; }
  uint8_t *ram_written() { return board_.direct.ram_written; }

  uint8_t read8(uint32_t address) override { return static_cast<uint8_t>(access(false, 1, address, 0)); }
  uint16_t read16(uint32_t address) override { return static_cast<uint16_t>(access(false, 2, address, 0)); }
  uint32_t read32(uint32_t address) override { return access(false, 4, address, 0); }
  void write8(uint32_t address, uint8_t data) override { access(true, 1, address, data); }
  void write16(uint32_t address, uint16_t data) override { access(true, 2, address, data); }
  void write32(uint32_t address, uint32_t data) override { access(true, 4, address, data); }
  bool writable(uint32_t address) const override { return board_.writable(address); }

 private:
  struct Access {
    bool write;
    uint8_t size;
    uint32_t address, data;
    uint64_t now;
    uint32_t pc;
    int32_t side = -1;   // index into sides_ of the state before (and after, the next)
    int32_t cache = -1;  // index into caches_ likewise, for a write to the cache's address array or on-chip registers
    uint32_t posts_begin = 0, posts_end = 0;  // the RAM writes the device made meanwhile (ram_writes_)
  };
  uint32_t access(bool write, int size, uint32_t address, uint32_t data);
  uint32_t forward(bool write, int size, uint32_t address, uint32_t data);
  // Plain memory: RAM (but the hooked bytes, for a read) and, for reads, ROM. Anything else reaches a device.
  bool plain(uint32_t address, bool write) const;
  bool in_ram(uint32_t address, int size) const;
  void note_ram_write(int size, uint32_t address, uint32_t data);
  void fail(const std::string &what);

  Sh3Bus &board_;
  const std::vector<uint8_t> &rom_;
  std::vector<uint8_t> &ram_;
  uint32_t idle_ram_;
  Sh3 *cpu_ = nullptr;
  Mode mode_ = Mode::pass;
  bool fetching_ = false;
  int depth_ = 0;  // accesses a device makes while it handles the CPU's (the DMA's) are not the CPU's
  std::vector<Access> log_;
  std::vector<DeviceSide> sides_;
  std::vector<Sh7709sCache> caches_;
  std::vector<RamWrite> ram_writes_;
  size_t position_ = 0;
  std::string difference_, poisoned_;
};

}  // namespace ibara::recomp
