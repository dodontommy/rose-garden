// The CV1000 board as the runner models it: the SH-3, its bus, inputs, and one video frame per step.
// The devices sit behind this object (cv1k_bus.h); the machine runs the CPU between the events MAME's scheduler
// would stop it for.
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "cv1k_bus.h"
#include "roms.h"
#include "sh3.h"
#include "state.h"

namespace ibara {

// The buttons a scenario can press (docs/spec/trace-format.md).
enum class Button : uint8_t {
  coin1, coin2, start1, start2, service1, test,
  p1_up, p1_down, p1_left, p1_right, p1_b1, p1_b2, p1_b3, p1_b4,
  p2_up, p2_down, p2_left, p2_right, p2_b1, p2_b2, p2_b3, p2_b4,
  count
};

std::optional<Button> button_from_name(std::string_view name);

// What runs the CPU's instructions in Sh3::run_until's place: the same instructions at the same cycles, so the machine
// computes the same (the recompiler, runner/recomp/machine_engine.h). Without one the interpreter runs them.
class CpuEngine {
 public:
  virtual ~CpuEngine() = default;
  // Sh3::run_until.
  virtual void run_until(uint64_t target) = 0;
  // Work RAM was written outside the CPU (a poke).
  virtual void ram_changed() = 0;
  // The machine was loaded from a state: anything the engine made from what the CPU ran before is forgotten.
  virtual void state_loaded() = 0;
  // The instructions watched changed (Machine::set_watch): no block may hold one from now on.
  virtual void watch_changed() = 0;
  // Machine's quick state went back: work RAM written outside the CPU, and the code model cut back to `size` entries
  // (ShDrcCode::back; those before it as they were), its hash table as it was.
  virtual void code_cut(size_t size) = 0;
  // Its name, as the program shows it: "recompiler".
  virtual const char *name() const = 0;
  // A video frame begins (Machine::run_frame): the engine may spread its own work over frames.
  virtual void begin_frame() {}
  // What it has done so far, for measurements (ibara-headless --speed-out).
  struct Stats {
    uint64_t blocks = 0;        // blocks of code it made
    uint64_t make_ns = 0;       // the time it spent making them
    uint64_t flushes = 0;       // times it forgot all it had made (memory full, a state loaded, the timing changed)
    uint64_t remade = 0;        // blocks made again because the code they were made from was written over
    uint64_t deferred = 0;      // times a block was left to the interpreter for want of time in the frame
    uint64_t code_bytes = 0;    // the memory its code takes now
  };
  virtual Stats stats() const = 0;
};

// The parts of a machine an engine runs on.
struct CpuEngineParts {
  Sh3 &cpu;
  Cv1kBus &bus;
  const Roms &roms;
  const std::vector<uint8_t> &work_ram;
};

class Machine {
 public:
  static constexpr uint32_t kWorkRamBase = Cv1kBus::kRamBase;
  static constexpr size_t kWorkRamSize = Cv1kBus::kRamSize;
  static constexpr int kScreenWidth = 320;   // the board's own orientation, before the 270 degree rotation
  static constexpr int kScreenHeight = 240;

  // Power-on state. Takes the ROM set it runs (which names its game, Roms::game) and the time the clock chip holds
  // at power-on.
  Machine(Roms roms, const RtcTime &clock);
  ~Machine();
  Machine(const Machine &) = delete;
  Machine &operator=(const Machine &) = delete;

  // Held from now on until released; the game sees it in the next frame emulated.
  void set_button(Button b, bool down) { buttons_[static_cast<size_t>(b)] = down; }
  // Whether it is held now (what the next frame emulated will see).
  bool button(Button b) const { return buttons_[static_cast<size_t>(b)]; }
  // The input ports the game read in the last frame emulated: PORT_C (service, test, coins, starts), PORT_D
  // (player 1) and PORT_L (player 2), active low (run_frame). Reading them changes nothing.
  std::array<uint8_t, 3> input_ports() const { return bus_->inputs(); }

  // Emulates one video frame, up to where MAME's frame-done notification fires (the start of vertical blank).
  void run_frame();
  uint64_t frame() const { return frame_; }
  // The ROM set it runs (to start another machine from the same set).
  const Roms &roms() const { return roms_; }

  // Whether work RAM is read through the CPU's address space at the end of each frame, as the reference's trace.lua
  // does (on by default; see run_frame). `ibara cputrace`'s MAME run reads no memory there, so an instruction trace
  // to compare with it needs this off.
  void set_frame_end_ram_read(bool on) { frame_end_ram_read_ = on; }

  // How the CPU's time is counted: as MAME's interpreter counts it (the reference, and the default), or as its
  // recompiler does, with the SH7709S's cache and memory timing (Sh3::set_cache_timing), under which busy scenes slow
  // down as they do there (docs/spec/trace-format.md, "Pace"). A setting of the run, not state; set it before the
  // first frame, or after load_state to the timing the state's run had (the state holds the cache model's own state).
  enum class CpuTiming : uint8_t { interpreter, cache };
  void set_cpu_timing(CpuTiming timing) { cpu_->set_cache_timing(timing == CpuTiming::cache); }
  CpuTiming cpu_timing() const { return cpu_->cache_timing() ? CpuTiming::cache : CpuTiming::interpreter; }

  // While set, every instruction the CPU executes is written to `file` (Sh3::set_trace). Null stops it.
  void set_cpu_trace(std::FILE *file) { cpu_->set_trace(file); }
  bool cpu_trace_failed() const { return cpu_->trace_failed(); }

  // Instructions watched (Sh3::set_watch): before the CPU runs one of `pcs`, `watch` sees the CPU (its registers) and
  // the work RAM as they stand. It reads and changes nothing, so the machine computes the same with or without it, on
  // either engine; only the blocks of the recompiler that hold a watched instruction are left to the interpreter.
  // `pcs` empty stops it. Not state: a state loaded keeps the watch set now.
  using Watch = Sh3::Watch;
  void set_watch(std::vector<uint32_t> pcs, Watch watch) {
    cpu_->set_watch(std::move(pcs), std::move(watch));
    if (engine_) engine_->watch_changed();
  }
  // While muted the watch is not called (Sh3::mute_watch); the run-ahead's frames, undone after, are run so.
  void mute_watch(bool on) { cpu_->mute_watch(on); }

  // Work RAM in address order (big-endian memory as the SH-3 sees it).
  const std::vector<uint8_t> &work_ram() const { return work_ram_; }
  // Writes one byte of work RAM (`address` 0x0C000000 to 0x0C7FFFFF) between two frames, as nothing on the board does.
  // For research and the self-test only: a value the game would reach after an hour's play is set, and what its own
  // code then does is watched (docs/notes/findings.md, "Gadgets for Black Label and Pink Sweets"). Nothing calls it
  // while a player plays, nor in a run that is compared with MAME.
  void poke_work_ram(uint32_t address, uint8_t value) {
    work_ram_.at(address - kWorkRamBase) = value;
    bus_->ram_written()[(address - kWorkRamBase) >> Cv1kBus::kRamPageShift] = 1;
    if (engine_) engine_->ram_changed();
  }

  // The CPU engine: `make(CpuEngineParts)` gives the one to run the CPU from now on (it may give null: the
  // interpreter); set_interpreter() puts the interpreter back. The engine is not state and changes nothing the machine
  // computes: a state saved under one runs on under the other, as does a replay. Set it between two frames.
  template <class Make>
  void set_cpu_engine(Make &&make) {
    engine_.reset();
    engine_ = make(CpuEngineParts{*cpu_, *bus_, roms_, work_ram_});
  }
  void set_interpreter() { engine_.reset(); }
  // The engine in use, null for the interpreter.
  const CpuEngine *cpu_engine() const { return engine_.get(); }
  // Its name: "interpreter" or the engine's own.
  const char *cpu_engine_name() const { return engine_ ? engine_->name() : "interpreter"; }

  // The visible area of the screen bitmap MAME's screen:pixels() reads at the end of the frame, row by row, one
  // bitmap_rgb32 pixel each (0x--RRGGBB; the top byte holds the blitter's transparency bit). The screen keeps two
  // bitmaps and switches them after each update, so this is the drawing of the frame before (see run_frame); the
  // trace's `fb` hashes it.
  const std::vector<uint32_t> &picture() const { return picture_; }
  // The drawing of this frame: what MAME's renderer shows and its snapshots save, in the same form.
  const std::vector<uint32_t> &screen() const { return drawn_; }
  // The blitter's 8192 x 4096 video RAM as it stands (Cv1kBlitter::vram): the game's uploaded pictures, before they
  // are drawn onto the screen. Reading it changes nothing.
  const std::vector<uint32_t> &video_ram() const { return bus_->blitter().vram(); }
  // A developer's watcher of the blitter's work (Cv1kBlitter::Watcher, ibara-blit kinds); null for none. Changes
  // nothing the machine computes.
  void set_blit_watcher(Cv1kBlitter::Watcher *w) { bus_->blitter().set_watcher(w); }
  // Every draw the blitter's lists run from now on is appended to `log` (Cv1kBlitter::set_draw_log); null stops it.
  // Not state, and it changes nothing the machine computes.
  void set_draw_log(std::vector<Cv1kBlitter::DrawRecord> *log) { bus_->blitter().set_draw_log(log); }
  // The corner of the video RAM that screen() shows: the blitter's scroll registers at the end of the last frame.
  uint32_t scroll_x() const { return bus_->blitter().scroll_x(); }
  uint32_t scroll_y() const { return bus_->blitter().scroll_y(); }

  // Whether the sound the speaker gets is kept, from power-on (off by default; the chip runs either way). Set before
  // the first frame.
  void set_sound_recording(bool on) { bus_->sound().set_recording(on); }
  // What the mono speaker got from power-on to the end of the last frame emulated, one 16-bit sample at 16,000 Hz
  // each (Ymz770::speaker). Brings the sound chip's stream up to date first: through the sample the end of the frame
  // falls in, as MAME's stream update at that time would.
  const std::vector<int16_t> &sound();
  // The same samples for a player: brings the stream up to date as sound() does, appends what was made since the
  // last call to `out` and forgets it. The samples do not depend on when they are taken: they are made the same
  // whether the stream is brought up to date here or only at the chip's next write (ymz770.h).
  void take_sound(std::vector<int16_t> &out);

  // The clock chip's EEPROM (the game's settings, bookkeeping and high scores), as MAME saves it in its NVRAM file.
  // Set it before the first frame to start from a saved one instead of a factory-fresh chip.
  static constexpr size_t kEepromWords = Rtc9701::kEepromWords;
  std::array<uint16_t, kEepromWords> eeprom() const;
  void set_eeprom(const std::array<uint16_t, kEepromWords> &words);

  // The hashes a trace line carries (docs/spec/trace-format.md).
  uint32_t ram_crc() const;
  uint32_t picture_crc() const;

  // Save states (state.h): everything the machine goes on from, between two frames: the CPU, the devices, the
  // memories, both screen bitmaps, the buttons held, the frame count and the clock chip's seconds. Restored, the
  // machine runs on exactly as the one that was saved. A state is for this build of the machine and this ROM set
  // (its program ROM's CRC-32 is in it). Settings of the run (sound recording, the frame-end RAM read, a CPU trace)
  // and the CPU timing are not state.
  std::vector<uint8_t> save_state() const;
  // Throws StateError, leaving the machine as it was, for a state that is damaged, from another version of the
  // machine or from another ROM set.
  void load_state(const std::vector<uint8_t> &state);
  // The same for a state this program saved itself and kept in memory, whole (practice's Start again: at once). It keeps
  // no copy of the machine to put back: a state that is damaged after all still throws StateError, but leaves the
  // machine half loaded. What the machine computes from it is the same as after load_state.
  void load_own_state(const std::vector<uint8_t> &state);

  // The quick state, for going back a frame or two many times a second (the program's run-ahead, run_ahead.h): one
  // snapshot kept in the machine. quick_save() takes it between two frames; quick_load() puts the machine back to it,
  // as often as asked, until the next quick_save() (it throws StateError if none was taken). The same fields as
  // save_state, so the machine runs on from it exactly as from a state saved and loaded; but it keeps its own copy of
  // the large memories and copies only the parts written since, so each takes well under a millisecond (the first
  // copies all, about 150 MB). The sound kept since the save (take_sound) is forgotten by the load. It changes
  // nothing the machine computes.
  void quick_save();
  void quick_load();
  void drop_quick_state();  // frees its memory
  bool has_quick_state() const { return quick_ != nullptr; }
  struct QuickStats {
    uint64_t saves = 0, loads = 0;
    uint64_t saved_bytes = 0, loaded_bytes = 0;  // the large memories' bytes copied
    uint64_t code_loads = 0;                     // loads that put the code model back
  };
  QuickStats quick_stats() const;

 private:
  void load_state(const std::vector<uint8_t> &state, bool keep_before);
  uint32_t program_crc() const;  // the program ROM's CRC-32, worked out once
  mutable uint32_t program_crc_ = 0;
  mutable bool program_crc_known_ = false;
  // The quick state: the fields save_state writes, in its order, but the large memories, which are copied apart where
  // written since (each has a flag per chunk, set by every write there and cleared here).
  struct Quick {
    std::vector<uint8_t> fields;     // a quick StateWriter's
    uint64_t code_changes = 0;       // the code model's count of changes at the save (marked there: ShDrcCode::mark)
    uint64_t samples = 0;            // the sound chip's samples done
    std::vector<uint8_t> work_ram, cache_ram;
    std::vector<uint32_t> vram;
    // Pages of work RAM written since the last quick save or load whose written flag ram_crc has cleared.
    std::vector<uint8_t> ram_unseen;
    bool saved = false;
    QuickStats stats;
  };
  Quick &quick();
  // ram_crc clears page `page`'s written flag: the quick state is told, if it has not seen it.
  void note_unseen(size_t page) const;
  Roms roms_;
  std::vector<uint8_t> work_ram_;
  std::vector<uint32_t> picture_, drawn_;
  std::unique_ptr<Cv1kBus> bus_;
  std::unique_ptr<Sh3> cpu_;
  std::array<bool, static_cast<size_t>(Button::count)> buttons_{};
  uint64_t frame_ = 0;
  uint64_t rtc_ticks_ = 0;  // seconds the clock chip has counted since power-on
  bool frame_end_ram_read_ = true;
  mutable std::vector<uint32_t> page_crc_;  // ram_crc's part for each page of work RAM, as it was last hashed
  // Pages of work RAM written, or put back by quick_load, since ram_crc last hashed them, whose written flag the quick
  // state has cleared.
  mutable std::vector<uint8_t> crc_unseen_;
  std::unique_ptr<Quick> quick_;
  std::unique_ptr<CpuEngine> engine_;       // last: it runs on the parts above, and goes before them
};

}  // namespace ibara
