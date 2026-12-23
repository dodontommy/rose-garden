// ibara-recomp-check's board: runner/machine.cpp's Machine, with the CPU on a ProbeBus and run by the recompiler's
// Engine instead of Sh3::run_until, so the proof can stop at every block. Machine itself keeps its CPU loop private;
// this repeats its frame loop (Machine::run_frame) and nothing else, and the check plays a real Machine beside it and
// compares the two at the end of every frame.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "cv1k_bus.h"
#include "engine.h"
#include "machine.h"
#include "probe_bus.h"
#include "roms.h"
#include "sh3.h"

namespace ibara::recomp {

class PlayMachine {
 public:
  // `probe` false: the CPU on the board's bus itself, with its plain memory reached directly as the Machine's is, and
  // the picture drawn at each frame's end as the Machine draws it (the speed runs); true: on the ProbeBus (the proof).
  PlayMachine(Roms roms, const RtcTime &clock, bool cache_timing, bool probe = true);
  void set_button(Button b, bool down) { buttons_[static_cast<size_t>(b)] = down; }
  // Machine::run_frame.
  void run_frame();
  uint64_t frame() const { return frame_; }
  uint32_t ram_crc() const;

  Sh3 &cpu() { return *cpu_; }
  Engine &engine() { return *engine_; }
  ProbeBus &probe() { return *probe_; }

 private:
  Roms roms_;
  std::vector<uint8_t> work_ram_;
  std::unique_ptr<Cv1kBus> bus_;
  std::unique_ptr<ProbeBus> probe_;
  std::unique_ptr<Sh3> cpu_;
  std::unique_ptr<Cv1kCodeMemory> code_;
  std::unique_ptr<Engine> engine_;
  std::array<bool, static_cast<size_t>(Button::count)> buttons_{};
  uint64_t frame_ = 0;
  uint64_t rtc_ticks_ = 0;
  bool probed_ = true;
  std::vector<uint32_t> picture_;
};

}  // namespace ibara::recomp
