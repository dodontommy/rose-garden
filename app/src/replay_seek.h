// Going to any point of a replay at once (the engine; its screen comes later). A replay is the board's inputs from
// power-on (replay.h), so seeing its end would mean playing all of it. While a replay is open, a worker thread plays it
// on a board of its own, as fast as it goes at low priority, and keeps states of that board along the way; `seek` loads
// the nearest one before the frame asked for into the caller's board and plays on from there to that frame, which then
// goes on exactly as the straight playback does (work RAM, picture and sound).
//
// The states (Machine::save_state) are large and mostly alike: they are cut into pieces where their contents say
// (content-defined, so a run of bytes that moved still cuts the same), each piece kept once however many states hold
// it, compressed. Memory is bounded (ReplaySeek::Options::budget): past it the states between are thinned, every
// other one at a time (the grid's spacing doubles), except in the frames just before a moment worth going to, where
// eight times as many stay; the states at those moments themselves, and the last one before each, go only once
// nothing else is left to go.
// A seek costs a state put together (only the pieces the last seek's state did not have are inflated), loaded, and
// the frames from it played, about 0.05–0.3 s and 3–7 ms a frame (the recompiler forgets its blocks on a load, so they
// go on the engine the worker found cheaper after a state: findings.md, "Seeking in a replay"), so it is well under a
// second while nothing is thinned (a state each 60 frames), and at a moment or just before it however thin the rest
// is; the default budget keeps a credit of 25 to 50 minutes unthinned (Options::budget). Nothing of a state is ever
// written to disk.
//
// The moments: the credit's start, each stage, each boss's (and mid-boss's) coming and end, each life lost, bomb,
// extend, game over and continue, the credit's end and the replay's end, read as the achievements (ach_tracker.h) and
// the boss gadget (boss_watch.h) read them, from the addresses the gadgets know (gadget_memory). Once the worker has
// seen them all they are written beside the replay, small (moments_file), so a replay opened again has them at once.
//
// It costs play nothing: there is no thread unless a ReplaySeek is open, and close() (or its end) stops the thread at
// once and lets every state go.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "ach_tracker.h"
#include "boss_watch.h"
#include "machine.h"
#include "replay.h"

namespace rg {

struct GadgetMemory;

enum class MomentKind : uint8_t {
  kCredit,      // a credit begins, in its first stage (the stage counter reaches the first stage's)
  kStage,       // the next stage begins; value: the stage, from 1
  kBoss,        // a boss or mid-boss comes into the fight; value: what its core is worth (a boss's 100,000)
  kBossBeaten,  // its core's health ran out; value: as kBoss
  kBossGone,    // it left with health to spare; value: as kBoss
  kLifeLost,    // player 1's ship is hit; value: the lives left in stock
  kBomb,        // player 1 bombs (Pink Sweets: lets a full shield go); value: whole bombs left
  kExtend,      // player 1's stock goes up in play; value: the lives now
  kGameOver,    // player 1 leaves play with no life left
  kContinue,    // and comes back on a continue
  kCreditEnd,   // the credit is over: the board leaves its stages
  kEnd,         // the replay's last frame
  kCount
};
// Its name in the moments file: "credit", "stage", "boss", "boss-beaten", ...
const char *moment_name(MomentKind k);

struct Moment {
  uint64_t frame = 0;  // Machine::frame() after the frame it happened in: seek(frame) shows it
  MomentKind kind = MomentKind::kEnd;
  int value = 0;
  bool operator==(const Moment &) const = default;
};

// Finds the moments in a board's frames, one after another from power-on.
class MomentWatch {
 public:
  void reset(std::string_view game_id);
  // After each board frame: appends the moments of that frame.
  void after_frame(const ibara::Machine &m, std::vector<Moment> &out);
  bool known() const { return tracker_.known(); }

 private:
  AchTracker tracker_;
  BossWatch boss_;
  const GadgetMemory *mem_ = nullptr;
  AchTracker::Reading was_;
  bool have_ = false;
  std::vector<AchHappening> scratch_;
};

// `{replay}.moments`, beside the replay's file.
std::filesystem::path moments_file(const std::filesystem::path &replay_file);
// The file's text, and reading it back: false when it is not for a replay of `frames` frames, or made by other rules
// than this program's.
std::string moments_text(const std::vector<Moment> &moments, uint64_t frames);
bool parse_moments(const std::string &text, uint64_t frames, std::vector<Moment> &out);

class ReplaySeek {
 public:
  struct Options {
    bool recompiler = true;  // the worker's board on the recompiler where the system gives it executable memory
    // A seek plays the frames from the state it loaded on the interpreter, and gives a board on the recompiler its
    // recompiler back after them, when that is cheaper here: the worker measures it now and then (Stats::interp_*,
    // cold_*), as it goes on from a state, 30 frames on the interpreter and 30 on a recompiler made afresh.
    bool interpret_after_load = true;
    // The worker's thread at low priority. The self-test turns it off: among many groups at once a low thread waits
    // for all of them. What it computes is the same either way.
    bool background = true;
    // The most the kept states may take: their pieces (compressed) and their lists of them; 0: a quarter of the PC's
    // memory, at least 512 MB and at most 4 GB (default_budget). At full density a credit's states take about 80 MB a
    // minute (a state each 60 frames, each adding some 1.3 MB of its own whatever the spacing: findings.md), so 4 GB
    // holds some 50 minutes, 2 GB (a PC with 8 GB) 25, before the first thinning. Seeks are well under a second while
    // nothing is thinned; past it the grid away from the moments doubles, and a seek far from one plays up to that
    // many frames (3–7 ms each), while one to a moment, or just before it, stays as cheap (priority).
    size_t budget = 0;
    // A state each this many frames before any thinning (the moments' own beside them). The frames a seek plays after
    // a load cost three to six times those of play (the recompiler starts again from nothing: findings.md), so 60.
    uint64_t every = 60;
    // States closer than `every` are kept in the frames before a moment (dense there), this many frames back.
    uint64_t lead = 600;
    // Frames are not all alike to play: some of a game's start-up cost several times what play does (Pink Sweets'
    // first 30 frames took as long as 100 of play, on either engine: findings.md). The worker also keeps a state
    // when the frames since the last one have cost more of its thread's CPU than this many seconds, or than half again
    // what `every` frames cost the last time, whichever is more (so a slow PC does not make states dense everywhere).
    double dear = 0.25;
    // The replay's file: its moments file is read at once and written once the worker has seen all of it. Empty:
    // nothing is read or written.
    std::filesystem::path replay_file;
  };

  // Starts the worker on a copy of `roms` (the set the replay was recorded on: Machine::roms() of the board that plays
  // it). The replay must be a whole one (parse_replay).
  ReplaySeek(const Replay &r, const ibara::Roms &roms, Options o);
  ReplaySeek(const Replay &r, const ibara::Roms &roms);
  ReplaySeek(const ReplaySeek &) = delete;
  ReplaySeek &operator=(const ReplaySeek &) = delete;
  ~ReplaySeek();

  // Stops the worker (within the frame it is in) and lets every state go. The moments found stay readable.
  void close();
  bool running() const { return thread_.joinable(); }
  // Frames the worker has played (its board's Machine::frame()); the replay's length once done.
  uint64_t reached() const { return reached_.load(); }
  uint64_t frames() const { return replay_.frames; }
  bool done() const { return done_.load(); }
  // What stopped the worker, or empty.
  std::string problem() const;

  // The moments known: all of them once the worker is done, or from the moments file at once; else those seen so far.
  std::vector<Moment> moments() const;
  bool moments_complete() const;
  // Whether they came from the moments file.
  bool moments_from_file() const { return from_file_; }

  struct Seek {
    bool ok = false;          // `m` is at the frame asked for
    uint64_t reached = 0;     // how far the worker had got (when not ok because it has not got there yet)
    uint64_t from = 0;        // the frame of the state it went on from
    double seconds = 0;       // the time it took, by the clock
    double unpack = 0, load = 0, play = 0;  // of it: the state put together, loaded, and the frames played on
    bool interpreted = false;  // those frames on the interpreter (Options::interpret_after_load)
    std::string problem;      // the frame is past the replay, or the state would not load
  };
  // Puts `m` (a board of the same ROM set, any frame) at `frame` (0 to frames()) and `player` (made from the same
  // replay) where the replay's inputs are there, so that playing on from it is the straight playback. The sound `m`
  // had kept is dropped. Not ok, and `m` left as it was, while the worker has not passed the frame: `reached` says how
  // far it has got.
  Seek seek(uint64_t frame, ibara::Machine &m, ReplayPlayer &player);

  // Measurements: the states kept and what they take.
  struct Stats {
    size_t states = 0;          // kept now
    size_t pieces = 0;          // their pieces, each kept once
    size_t bytes = 0;           // those pieces, compressed, and the states' lists of them (what the budget bounds)
    size_t raw = 0;             // the states kept, as save_state gives them, added up
    size_t state_size = 0;      // the last state's own size
    uint64_t saved = 0;         // states made so far (some thinned since)
    uint64_t dear = 0;          // of them, made before `every` frames were up because those frames cost more
    uint64_t spacing = 0;       // the frames between two states away from the moments, now (at most)
    uint64_t widest = 0;        // the widest gap between two kept states
    size_t fresh_raw = 0;       // the pieces new to the store as states were made, added up: before compression,
    size_t fresh_bytes = 0;     // and after
    double save_seconds = 0;    // the worker's time in making and keeping states,
    double state_seconds = 0;   // of it in save_state itself
    double play_seconds = 0;    // and in all, from its start to now (or its end)
    // The worker's trials (Options::interpret_after_load): its thread's CPU in the frames it played on the
    // interpreter, and in those on a recompiler made afresh.
    double interp_seconds = 0, cold_seconds = 0;
    uint64_t interp_frames = 0, cold_frames = 0;
  };
  Stats stats() const;
  // The frames of the states kept now, in order.
  std::vector<uint64_t> kept() const;
  // The budget in use (Options::budget, or default_budget when that is 0).
  size_t budget() const { return opt_.budget; }
  // A quarter of the PC's memory (SDL_GetSystemRAM), at least 512 MB and at most 4 GB.
  static size_t default_budget();

 private:
  struct Kept {
    uint64_t frame = 0;
    bool moment = false;  // at a moment: thinned only when nothing else would do
    bool dear = false;    // off the grid, after frames dearer than play (Options::dear)
    size_t raw = 0;
    std::vector<uint32_t> pieces;  // Store's numbers
  };
  class Store;
  struct Packed;

  void run(ibara::Roms roms);
  void keep(const ibara::Machine &m, bool moment, bool dear = false);
  void thin(uint64_t now);  // after the state of frame `now` is kept
  // How much a kept state matters when the budget is short: the lowest goes first (under lock_).
  // The grid's levels stop at kTopLevel; the last state before a moment worth one, and the moment's own, are above
  // them all. `next`: the frame of the state kept after `k`.
  static constexpr int kNearPriority = 3, kTopLevel = 30, kLastBeforePriority = kTopLevel + kNearPriority + 1,
                       kMomentPriority = kLastBeforePriority + 1;
  int priority(const Kept &k, uint64_t next) const;

  Replay replay_;
  Options opt_;
  std::unique_ptr<Store> store_;
  // seek()'s, kept from one to the next (it is called from one thread): the pieces copied out and the state put
  // together last (its pieces are copied from there into the next).
  std::unique_ptr<Packed> packed_;
  std::thread thread_;
  std::atomic<bool> stop_{false}, done_{false};
  std::atomic<uint64_t> reached_{0}, played_ns_{0};
  const std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();
  mutable std::mutex lock_;
  // Under lock_:
  std::vector<Kept> kept_;  // by frame
  std::vector<Moment> moments_, file_moments_;
  bool from_file_ = false;
  std::string problem_;
  uint64_t spacing_ = 0;
  Stats stats_;
};

}  // namespace rg
