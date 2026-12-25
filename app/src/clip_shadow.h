// The states a clip catches up from (app_clips.cpp), made off the loop. A Machine::save_state of the player's board
// takes 50 to 90 ms, a stall of several frames, so the loop never takes one: a second board on a worker thread of its
// own, at a low priority, plays the same credit (or replay) a little behind the player's, given each frame the buttons
// the player's board held for it (and a practice credit's writes to work RAM), and keeps a state of itself every
// `every` frames, the last `keep` of them. The two boards compute the same (the machine is deterministic, as replays
// rely on); once a minute the player's board's picture CRC is handed over with its frame and held against this board's,
// and a board that has fallen out of step keeps the states it had before and makes no more (a clip then catches up from
// an older state, or from power-on).
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "machine.h"
#include "replay.h"

namespace rg {

class ClipShadow {
 public:
  struct Start {
    std::shared_ptr<const ibara::Roms> roms;  // the set the credit's board was powered on with (copied on the worker)
    ibara::RtcTime clock;                     // the credit's power-on: its clock, EEPROM and CPU timing
    Eeprom eeprom{};
    ibara::Machine::CpuTiming timing = ibara::Machine::CpuTiming::interpreter;
    bool recompiler = true;                             // the CPU engine (either computes the same)
    std::shared_ptr<const std::vector<uint8_t>> state;  // a state of the credit to start from, or null: power-on
    uint64_t frame = 0;                                 // the state's frame (0 for power-on)
    uint64_t every = 3600;                              // a state each this many frames
    size_t keep = 2;                                    // the newest kept
    bool lower = true;                                  // below every normal thread (the self-test says no)
  };

  ClipShadow() = default;
  ClipShadow(const ClipShadow &) = delete;
  ClipShadow &operator=(const ClipShadow &) = delete;
  ~ClipShadow() { stop(); }

  // A new board (the one before stopped). `s.state`, when given, is kept at once as the first state.
  void start(Start s);
  // The frame the player's board has just run: the buttons it held (bit i: ibara::Button i), the writes to work RAM made
  // before it, and its picture CRC when `check` (the frames a state is kept at). Frames come one after another from
  // the start's frame + 1; a gap loses step. Costs the loop a copy of these into a queue.
  void ran(uint64_t frame, uint32_t buttons, std::vector<ReplayPoke> pokes, bool check, uint32_t picture_crc);
  // Stops its thread (at the end of the frame it is running) and forgets its states.
  void stop();

  bool running() const { return thread_.joinable(); }
  // The newest state kept from before `frame` (the board catches up from there), or null.
  std::shared_ptr<const std::vector<uint8_t>> before(uint64_t frame) const;
  uint64_t frame() const { return at_.load(); }    // the frame its board has run to
  bool lost() const { return lost_.load(); }       // it fell out of step (or could not start)
  double save_ms() const { return save_us_.load() / 1000.0; }  // the longest a state took, on its own thread
  size_t made() const { return made_.load(); }     // states it kept since it started

 private:
  struct Frame {
    uint64_t frame = 0;
    uint32_t buttons = 0;
    std::vector<ReplayPoke> pokes;
    bool check = false;
    uint32_t picture = 0;
  };
  struct Kept {
    uint64_t frame = 0;
    std::shared_ptr<const std::vector<uint8_t>> state;
  };
  void work(Start s);
  void lose(const std::string &why);

  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Frame> frames_;  // handed over, not yet run
  std::deque<Kept> kept_;
  bool stop_ = false;
  std::thread thread_;
  uint64_t next_ = 0;  // the loop's: the frame it hands over next
  std::atomic<uint64_t> at_{0}, save_us_{0};
  std::atomic<size_t> made_{0};
  std::atomic<bool> lost_{false};
};

}  // namespace rg
