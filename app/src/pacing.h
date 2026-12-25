// From a press to the picture (docs/notes/findings.md, "From a press to the picture"): when the loop reads the
// controls, runs the board's frames and hands their picture to the renderer during play, so that a press is seen as
// soon as it can be.
//
// The board runs at its own rate (60.024 frames a second, nudged by the sound's queue: App::board_rate), and its
// frames are shown at the display's refreshes. For each refresh the pacer works out the board frames due by then, and
// the loop sleeps until just before it: by the time the frames, the run-ahead and the drawing took in the loops just
// past (the slowest of them, so a slow frame still makes it), and a little more. Then it reads the controls, runs the
// frames and presents, once, with nothing else queued at the renderer: the picture is taken at that refresh. With
// vertical sync off there is no refresh to make: each frame runs when the board's clock says, the controls read just
// before.
//
// The refreshes come from the display's clock where the system gives one (the desktop compositor's, on Windows), else
// from the presents that waited for one (each returns at a refresh: told from a slow present by the time it slept, and
// held against the refreshes learnt before); with neither, the loop runs as it did before, the present waiting for the
// refresh.
#pragma once
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <utility>

namespace rg {

// The time the loop goes by (nanoseconds) and the display's refreshes. The program's is the system's (SystemClock);
// the self-test's is made up (SimClock), so it measures the loop at 60 and at 144 Hz with its window hidden.
class PaceClock {
 public:
  virtual ~PaceClock() = default;
  virtual uint64_t now() = 0;
  virtual void wait_until(uint64_t t) = 0;
  // The display's next refresh after `t`, when its clock is known.
  virtual bool refresh_after(uint64_t t, uint64_t &at) = 0;
  // The display's refresh period (0: not known).
  virtual uint64_t period() = 0;
  // Around the renderer's present (the made-up clock plays the swap chain's part there).
  virtual void presenting() {}
  virtual void presented() {}
};

// The system's: SDL's clock, the compositor's refreshes on Windows (DwmGetCompositionTimingInfo), the period of the
// screen the window is on.
class SystemClock : public PaceClock {
 public:
  uint64_t now() override { return SDL_GetTicksNS(); }
  void wait_until(uint64_t t) override;
  bool refresh_after(uint64_t t, uint64_t &at) override;
  uint64_t period() override { return period_; }
  // The refresh rate of the screen the window is on (Hz; 0: not known), read when it may have changed.
  void set_refresh_rate(float hz);
  bool compositor() const { return compositor_; }  // the last refresh_after came from the compositor's clock

  // Where wait_until's waits ended against the moment asked for, since the last reset (the light-frame step's
  // measure): early when its last short sleep woke sooner than the mean it allows for, late when it woke later.
  struct Wakes {
    uint64_t waits = 0, late = 0;                       // waits that slept; of them, those that woke past the moment
    uint64_t early_ns = 0, late_ns = 0, late_most = 0;  // summed, and the latest
  };
  const Wakes &wakes() const { return wakes_; }
  void reset_wakes() { wakes_ = {}; }

 private:
  uint64_t period_ = 0;
  bool compositor_ = false;
  // wait_until's: how late its long sleeps have woken lately at the most, and its short ones on average.
  uint64_t guard_ = 1'000'000, short_late_ = 60'000;
  Wakes wakes_;
};

// The time the calling thread has run on a processor (nanoseconds): a thread the system sets aside for others (the
// self-test's groups run side by side) does not see it move meanwhile.
uint64_t thread_cpu_ns();
// Whether thread_cpu_ns is the thread's own time (else it is the wall clock: the system gives no thread time).
bool thread_cpu_known();

// The self-test's: time made up from the time the loop's thread works (thread_cpu_ns: the program's own work, not the
// other programs the computer runs meanwhile) and the waits it asks for, which take no time; a display refreshing
// every `period` from 0, with a swap chain one picture deep: a picture presented while the one before still waits
// for its refresh waits for it, and is shown at the next. With vertical sync off a picture is shown when presented.
// `full`: the swap chain starts with a picture waiting for the refresh after the first present, as after a loop that
// presented at every refresh (else the first waits come by chance, from how long the loops around the start took:
// findings.md, "The delay it first won"). `spin`: a present waits on the processor, as a driver that spins does
// (the thread kept at work until the refresh), not asleep. Used from the thread that made it.
class SimClock : public PaceClock {
 public:
  SimClock(uint64_t period, bool known, bool vsync, bool full = false, bool spin = false)
      : period_(period), known_(known), vsync_(vsync), full_(full), spin_(spin) {
    base_ = thread_cpu_ns();
  }
  uint64_t now() override { return thread_cpu_ns() - base_ + offset_; }
  void wait_until(uint64_t t) override {
    const uint64_t n = now();
    if (t > n) offset_ += t - n;
  }
  bool refresh_after(uint64_t t, uint64_t &at) override {
    if (!known_) return false;
    at = (t / period_ + 1) * period_;
    return true;
  }
  uint64_t period() override { return period_; }
  void presenting() override;
  void presented() override {}
  // Where the last picture presented is shown: the refresh it is scanned out from (with vertical sync off, when it
  // was presented).
  uint64_t last_shown() const { return shown_; }
  uint64_t presents() const { return presents_; }
  uint64_t waits() const { return waits_; }  // the presents that waited for a picture before
  bool vsync() const { return vsync_; }
  // The `n`th present's picture shown a refresh later than it would be, as when the graphics card is late with it once.
  void hold(uint64_t n) { hold_ = n; }

 private:
  uint64_t base_ = 0, offset_ = 0, period_;
  bool known_, vsync_, full_, spin_;
  uint64_t pending_ = 0;  // the refresh the picture waiting in the swap chain is shown at (0: none)
  uint64_t shown_ = 0, presents_ = 0, waits_ = 0, hold_ = 0;
};

class Pacer {
 public:
  // One loop's plan: when to read the controls and run the frames, the refresh its picture is for, and the board's
  // frames due by then.
  struct Plan {
    uint64_t start = 0;
    uint64_t target = 0;  // 0: none (vertical sync off, or no refreshes known)
    int frames = 0;
  };
  // What one loop did, for the self-test and the log: when it read the controls, ran its frames (and the run-ahead),
  // handed the picture over and the present returned.
  struct Loop {
    Plan plan;
    uint64_t read = 0, frames_done = 0, handed = 0, presented = 0;
    uint64_t first_frame = 0;  // the board frame number of its first frame
    uint64_t shown = 0;        // where the picture is shown, when the clock knows (the self-test's)
    // The loop thread's own time on a processor from the hand-over to the present's return (thread_cpu_ns), when
    // the system gives it (thread_cpu_known): the rest of that while the present was off the processor, asleep.
    uint64_t present_cpu = 0;
    bool present_cpu_known = false;
  };

  // Starts afresh: play begins or comes back (from a pause, fast-forward, a stall).
  void reset();
  // The next loop's plan. `rate`: board frames a second; `vsync`: whether the present waits for a refresh.
  Plan plan(PaceClock &clock, double rate, bool vsync);
  // The loop's work done: `l` its times, `board_ns` the time its board frames took (the run-ahead not counted). Learns
  // how long a loop takes, and the refreshes from a present that waited.
  void done(const Loop &l, uint64_t board_ns);
  // How long before its refresh a loop of `frames` frames starts (what is learnt, and the margin).
  uint64_t lead(int frames) const;
  bool learnt_refresh() const { return learnt_ != 0; }
  uint64_t learnt() const { return learnt_; }  // the refresh learnt last (0: none)
  // The loop as it ran before this pacing, for the self-test's measure of the difference: the frames due by the time
  // the loop comes round at once, the present waiting for the refresh (a millisecond's rest when none was due).
  bool old_style = false;
  // Kept for the self-test while on: every loop with frames.
  bool keep = false;
  std::deque<Loop> kept;
  // Counted for the self-test: presents slower than usual by their whole time that did not wait (light-frame's rule
  // took each for a wait), and presents taken for waits on the processor (done(): late for their refresh, in a row).
  uint64_t slow_work = 0, taken_spun = 0;
  // For the wake-up's lateness, and a loop's work beyond what the lead allows for. (A quarter of a millisecond on the
  // made-up clock, whose waits are exact, left 2 to 4 pictures in a hundred a refresh late against 0 to 1 with this:
  // findings.md, "A press as soon as before".)
  static constexpr uint64_t kMargin = 1'000'000;

 private:
  static constexpr size_t kPast = 120;  // loops remembered: two seconds
  struct Ring {
    std::array<uint64_t, kPast> v{};
    size_t n = 0, at = 0;
    void add(uint64_t x) {
      v[at] = x;
      at = (at + 1) % kPast;
      n = n < kPast ? n + 1 : n;
    }
    // Nearly the most: the third longest of the two seconds (so one stall, a hitch of the system's, does not hold
    // every loop back for two seconds; a slow frame that comes back does).
    uint64_t high() const {
      uint64_t top[3] = {0, 0, 0};
      for (size_t i = 0; i < n; ++i) {
        uint64_t x = v[i];
        for (uint64_t &t : top)
          if (x > t) std::swap(x, t);
      }
      return n >= 30 ? top[2] : top[0];
    }
    // The middle one: what it usually takes.
    uint64_t median() const {
      std::array<uint64_t, kPast> s = v;
      std::nth_element(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n / 2),
                       s.begin() + static_cast<std::ptrdiff_t>(n));
      return n ? s[n / 2] : 0;
    }
  };
  // A present that spent longer than usual off the processor by this much waited for a refresh: a present that
  // waits sleeps; one that is slow because it works (a software renderer drawing what was queued, a panel drawn
  // again) is on the processor all the while, and is no wait (findings.md, "A press as soon as before"). Where the
  // system gives no thread time, the present's whole time, as before.
  bool waited(uint64_t off) const { return off > (off_.n >= 10 ? off_.median() : 0) + kWaitedMore; }
  static constexpr uint64_t kWaitedMore = 500'000;
  // A refresh learnt from a present that waited: kept when it falls at the refreshes learnt already (within kAgree,
  // a whole number of periods on), else only when the next that waits falls with it (one present slowed by the system
  // otherwise moves every refresh after it). The first too: two that fall together (the first presents of a start do
  // work of their own, some of it asleep).
  void learn(uint64_t at);
  static constexpr uint64_t kAgree = 500'000;
  // A loop's work for one frame, in its two parts: the board's (from reading the controls to its frames run, the
  // run-ahead too), whose long ones come back with the scene, and the drawing's (from there to the picture handed
  // over), what the present drew before light-frame (findings.md, "A press as soon as before").
  Ring board_;
  Ring draw_;
  Ring frame_;    // one board frame
  Ring present_;  // a present's own time (waiting or not: its middle one is what it takes without waiting)
  Ring off_;      // a present's time off the processor (its whole time where the system gives no thread time)
  Ring on_time_;  // the time of a present that did not wait and was done by the refresh its loop planned for
  double credit_ = 0;
  uint64_t last_target_ = 0;  // the refresh planned for last (vertical sync on)
  double next_due_ = 0;       // the board's next frame (vertical sync off)
  uint64_t learnt_ = 0;       // a refresh, from a present that waited for it
  uint64_t doubt_ = 0;        // a present that waited off the refreshes learnt: learnt when the next falls with it
  uint64_t period_ = 0;       // the display's refresh period, as the last plan had it
  // The last picture is shown at the first refresh after this: its present's return when it waited (off the processor,
  // waited(): at the refresh the picture before is shown at), else when it was handed over.
  uint64_t presented_ = 0;
  // Presents in a row that did not wait so but returned after the refresh their loop planned for, at it or their usual
  // time after it (within kSpunAfter): from two on taken as waits on the processor (done()). GUESS: a driver that
  // spins returns within a millisecond of the refresh, its present's own work aside; not measured on such a driver.
  int spun_ = 0;
  static constexpr uint64_t kSpunAfter = 1'000'000;
  // The display's first refresh after `t`: from its clock, else from the refreshes learnt.
  bool refresh_from(PaceClock &clock, uint64_t t, uint64_t &at) const;
};

}  // namespace rg
