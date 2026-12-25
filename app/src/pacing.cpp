#include "pacing.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <intrin.h>
#else
#include <time.h>
#endif

namespace rg {
namespace {

constexpr uint64_t kStall = 250'000'000;  // a gap longer than this is a stall: play carries on rather than catch up
constexpr int kMostFrames = 4;            // board frames one loop runs at most (after a slow one)

}  // namespace

// --- A thread's time on a processor ---

#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
// The thread's cycles (QueryThreadCycleTime counts the processor's time-stamp counter while the thread runs), in
// nanoseconds by the counter's rate, measured once against the performance counter.
namespace {
double ns_per_cycle() {
  static const double ns = [] {
    LARGE_INTEGER f, q0, q1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&q0);
    const uint64_t t0 = __rdtsc();
    SDL_Delay(30);
    QueryPerformanceCounter(&q1);
    const uint64_t t1 = __rdtsc();
    const double seconds = static_cast<double>(q1.QuadPart - q0.QuadPart) / static_cast<double>(f.QuadPart);
    return t1 > t0 && seconds > 0 ? seconds * 1e9 / static_cast<double>(t1 - t0) : 0.0;
  }();
  return ns;
}
}  // namespace
uint64_t thread_cpu_ns() {
  ULONG64 cycles = 0;
  if (ns_per_cycle() <= 0 || !QueryThreadCycleTime(GetCurrentThread(), &cycles)) return SDL_GetTicksNS();
  return static_cast<uint64_t>(static_cast<double>(cycles) * ns_per_cycle());
}
bool thread_cpu_known() {
  // The rate is measured once, sleeping 30 ms: on a thread of its own, started at the first ask, so the loop never
  // waits for it (false until it is done).
  static std::atomic<int> state{0};  // 0: not started, 1: measuring, 2: measured
  int s = state.load(std::memory_order_acquire);
  if (s == 0 && state.compare_exchange_strong(s, 1)) {
    std::thread([] {
      ns_per_cycle();
      state.store(2, std::memory_order_release);
    }).detach();
    return false;
  }
  if (s != 2) return false;
  ULONG64 cycles = 0;
  return ns_per_cycle() > 0 && QueryThreadCycleTime(GetCurrentThread(), &cycles);
}
#elif defined(_WIN32)
uint64_t thread_cpu_ns() { return SDL_GetTicksNS(); }  // no time-stamp counter to read: the wall clock
bool thread_cpu_known() { return false; }
#else
uint64_t thread_cpu_ns() {
  timespec ts{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return SDL_GetTicksNS();
  return static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000ull + static_cast<uint64_t>(ts.tv_nsec);
}
bool thread_cpu_known() {
  static const bool known = [] {
    timespec ts{};
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0;
  }();
  return known;
}
#endif

// --- The system's clock ---

void SystemClock::wait_until(uint64_t t) {
  // Asleep all the way, never spinning (findings.md, "The program around the board"). SDL_DelayPrecise, used before,
  // slept a millisecond at a time and spun through the last part of one, each frame. Here, two steps:
  //   1. one long sleep, to short of the moment by a guard: as late as long sleeps have woken lately at the most (raised
  //      at once by a later one, let down a little each time), so it ends before the moment even when the system is slow
  //      to give the thread back;
  //   2. the rest in short sleeps (at most kStep each), each aimed short by how late short sleeps wake on average, so the
  //      last wake falls about the moment, as many a little early as a little late: the controls are read, on average,
  //      when they were before, and a late wake is late by what one short sleep can be.
  // Both are counted (wakes()); the light-frame step holds them against SDL_DelayPrecise's, side by side.
  constexpr uint64_t kStep = 250'000;
  uint64_t n = now();
  if (t <= n) return;  // no time to wait: the work before ran long, not a sleep
  bool slept = false;
  if (t - n > guard_ + kStep) {
    const uint64_t asked = t - n - guard_;
    SDL_DelayNS(asked);
    const uint64_t woke = now();
    const uint64_t late = woke > n + asked ? woke - (n + asked) : 0;
    guard_ = std::clamp<uint64_t>(std::max(late + late / 4, guard_ - guard_ / 32), 300'000, 4'000'000);
    n = woke;
    slept = true;
  }
  // Slept again while more is left than half a short sleep's lateness: from there a sleep (the shortest, when less is
  // left than its lateness) ends nearer the moment, on average, than stopping does. (Stopping at the lateness itself
  // left the last wake early by up to all of it: 123 us on average on the owner's Windows PC.)
  while (t > n && t - n > short_late_ / 2) {
    const uint64_t left = t - n;
    const uint64_t asked = left > short_late_ ? std::min(left - short_late_, kStep) : 1'000;
    SDL_DelayNS(asked);
    const uint64_t woke = now();
    const uint64_t late = woke > n + asked ? woke - (n + asked) : 0;
    // The mean of the late wakes, an eighth of the way to each new one.
    const int64_t o = static_cast<int64_t>(short_late_);
    short_late_ = std::clamp<uint64_t>(static_cast<uint64_t>(o + (static_cast<int64_t>(late) - o) / 8), 5'000, 1'000'000);
    n = woke;
    slept = true;
  }
  if (!slept) return;
  ++wakes_.waits;
  if (n > t) {
    ++wakes_.late;
    wakes_.late_ns += n - t;
    wakes_.late_most = std::max(wakes_.late_most, n - t);
  } else {
    wakes_.early_ns += t - n;
  }
}

void SystemClock::set_refresh_rate(float hz) {
  period_ = hz >= 20.0f && hz <= 1000.0f ? static_cast<uint64_t>(std::llround(1e9 / static_cast<double>(hz))) : 0;
}

bool SystemClock::refresh_after(uint64_t t, uint64_t &at) {
  compositor_ = false;
#ifdef _WIN32
  // The desktop compositor's clock: its last refresh and its period, in the performance counter's ticks, which SDL's
  // own clock counts too (SDL_GetPerformanceCounter is QueryPerformanceCounter).
  DWM_TIMING_INFO info{};
  info.cbSize = sizeof info;
  if (FAILED(DwmGetCompositionTimingInfo(nullptr, &info)) || info.qpcRefreshPeriod == 0 || info.qpcVBlank == 0)
    return false;
  const uint64_t freq = SDL_GetPerformanceFrequency(), counter = SDL_GetPerformanceCounter(), now_ns = now();
  if (freq == 0) return false;
  const auto to_ns = [freq](uint64_t ticks) {
    return static_cast<uint64_t>(static_cast<double>(ticks) * 1e9 / static_cast<double>(freq));
  };
  const uint64_t period = to_ns(info.qpcRefreshPeriod);
  // Its period must be the screen's the window is on (with screens of two rates the compositor keeps one clock).
  if (period < 2'000'000 || period > 60'000'000) return false;
  if (period_ && (period > period_ + period_ / 33 || period + period_ / 33 < period_)) return false;
  const uint64_t since = counter > info.qpcVBlank ? to_ns(counter - info.qpcVBlank) : 0;
  if (since > now_ns) return false;
  const uint64_t vblank = now_ns - since;
  at = t < vblank ? vblank : vblank + ((t - vblank) / period + 1) * period;
  compositor_ = true;
  return true;
#else
  (void)t;
  (void)at;
  return false;
#endif
}

// --- The self-test's clock ---

void SimClock::presenting() {
  ++presents_;
  const uint64_t t = now();
  if (!vsync_) {
    shown_ = t;
    return;
  }
  // One picture deep: the one before still waiting is shown first (at the start, when it starts full, one there).
  if (full_ && pending_ == 0) pending_ = (t / period_ + 1) * period_;
  if (pending_ > t) {
    ++waits_;
    if (!spin_) offset_ += pending_ - t;
    while (spin_ && now() < pending_) {
    }
  }
  pending_ = (now() / period_ + 1) * period_ + (presents_ == hold_ ? period_ : 0);
  shown_ = pending_;
}

// --- The pacer ---

void Pacer::reset() {
  credit_ = 0;
  last_target_ = 0;
  next_due_ = 0;
  presented_ = 0;
  spun_ = 0;
}

bool Pacer::refresh_from(PaceClock &clock, uint64_t t, uint64_t &at) const {
  if (clock.refresh_after(t, at)) return true;
  if (!learnt_ || !period_ || t < learnt_) return false;
  at = learnt_ + ((t - learnt_) / period_ + 1) * period_;
  return true;
}

uint64_t Pacer::lead(int frames) const {
  // Before anything is learnt: a few milliseconds, as a board frame and a picture take on a slow computer.
  // The present's own usual time on top: a picture is handed early enough for its present to be done by the refresh
  // (a present still going at the refresh looks like one that waited behind the picture before).
  // The board's part at nearly its longest, the drawing's at its usual time, as when the present did the drawing (the
  // canvas drawn inside render() since light-frame: counted at its longest, every press waited for the slowest
  // picture of two seconds; findings.md, "A press as soon as before").
  const uint64_t work = board_.n ? board_.high() + draw_.median() : 4'000'000;
  const uint64_t frame = frame_.n ? frame_.high() : 2'000'000;
  const uint64_t present = present_.n >= 10 ? present_.median() : 0;
  return work + static_cast<uint64_t>(std::max(0, frames - 1)) * frame + present + kMargin;
}

Pacer::Plan Pacer::plan(PaceClock &clock, double rate, bool vsync) {
  const uint64_t now = clock.now();
  const double frame_ns = 1e9 / rate;
  Plan p;
  if (!vsync && old_style) {
    // The frames due by now; with none, a millisecond's rest first.
    p.start = now;
    p.frames = 0;
    double c = credit_ + (last_target_ ? static_cast<double>(now - last_target_) / frame_ns : 1.0);
    if (last_target_ && now > last_target_ + kStall) c = credit_ + 1.0;
    p.frames = std::min(kMostFrames, static_cast<int>(c));
    credit_ = std::min(c - p.frames, 1.0);
    last_target_ = now;
    if (p.frames == 0) p.start = now + 1'000'000;
    return p;
  }
  if (!vsync) {
    // No refresh to make: each frame when the board's clock says, the controls read just before. Behind it (after a
    // slow loop), the frames due since, at most four; after a stall, from now.
    const double t = static_cast<double>(now);
    if (next_due_ == 0 || t > next_due_ + kStall) next_due_ = t;
    p.start = static_cast<uint64_t>(next_due_);
    p.frames = 1;
    if (t > next_due_) p.frames = std::min(kMostFrames, 1 + static_cast<int>((t - next_due_) / frame_ns));
    next_due_ += p.frames * frame_ns;
    return p;
  }
  const uint64_t period = clock.period();
  period_ = period;
  uint64_t next = 0;
  bool known = !old_style && clock.refresh_after(now, next);
  if (!known && !old_style && learnt_ && period && now >= learnt_) {
    next = learnt_ + ((now - learnt_) / period + 1) * period;
    known = true;
  }
  // The board's frames due by the refresh (or by now, when no refresh is known): its clock's credit since the last.
  auto due = [&](uint64_t at) {
    double c = credit_;
    if (last_target_ == 0 || at > last_target_ + kStall)
      c += 1;
    else if (at > last_target_)
      c += static_cast<double>(at - last_target_) / frame_ns;
    const int n = std::min(kMostFrames, static_cast<int>(c));
    credit_ = std::min(c - n, 1.0);
    last_target_ = at;
    return n;
  };
  if (!known || period == 0) {
    // As the loop ran before: the frames due by now at once, the present waiting for the refresh. With none due yet
    // nothing is drawn: the loop waits for the next one rather than spin (at most a millisecond more, as it rested
    // before).
    p.start = now;
    p.frames = due(now);
    if (p.frames == 0) {
      // None due yet: the next one, when the board's clock says (one sleep: SystemClock::wait_until takes the last of a
      // wait shorter than what its sleeps oversleep as come, so a look each millisecond would turn the loop round and
      // round through that last part instead of sleeping).
      p.start = now + static_cast<uint64_t>(std::ceil(std::max(0.0, 1.0 - credit_) * frame_ns));
      credit_ = 0;
      last_target_ = p.start;
      p.frames = 1;
    }
    return p;
  }
  // The first refresh the loop can still make at all, and never the one the last picture is shown at (a picture late
  // for its refresh waits in the swap chain for the next: planned for that one, the next picture would wait behind
  // it, and so on, a refresh late for good). The last picture is shown at the first refresh after its present
  // returned (a present that waited returned at the refresh the picture before it is shown at).
  uint64_t early = next;
  while (early < now + kMargin) early += period;
  uint64_t last = 0;
  if (presented_ && refresh_from(clock, presented_, last))
    while (early <= last) early += period;
  // Then the first with room for the work the loops just past took, but less than a board frame past that one: a
  // refresh further on would go without a new picture (at 60 Hz, every one gets one: a slow loop is not given a
  // refresh more, it tries, and is late only if it is slow, as it would have shown the same picture twice anyway).
  uint64_t target = early;
  // (Half a refresh to spare: a display a little over 60 Hz has no refresh to give either.)
  while (target < now + lead(1) &&
         static_cast<double>(target + period + period / 2) <= static_cast<double>(early) + frame_ns)
    target += period;
  p.target = target;
  p.frames = due(target);
  p.start = p.frames ? std::max(now, target > lead(p.frames) ? target - lead(p.frames) : 0) : target;
  return p;
}

void Pacer::done(const Loop &l, uint64_t board_ns) {
  const int n = l.plan.frames;
  if (n <= 0 || l.presented < l.read) return;
  const uint64_t present = l.presented - l.handed;
  // A present that waited returned at a refresh: the display's clock, where the system gives none. Told by the time
  // it spent off the processor.
  const uint64_t off =
      l.present_cpu_known ? (present > l.present_cpu ? present - l.present_cpu : 0) : present;
  const bool wait = waited(off);
  // The refresh: no later than its return less its own work (the work may come before the wait, as a swap chain's
  // present does it, or after it, as the made-up clock's: early by it at worst, never late).
  if (wait && !old_style) learn(l.presented - (l.present_cpu_known ? std::min(l.present_cpu, present) : 0));
  // Where the picture is taken to be shown: after the return of a present that waited, by the same rule; else after
  // the hand-over, however slow the present was by its own work (light-frame's rule, any present slower than usual
  // taken as a wait by its whole time, put every slow present's next picture a refresh further on: findings.md, "The
  // delay it first won").
  presented_ = wait ? l.presented : l.handed;
  if (!wait && present > (present_.n >= 10 ? present_.median() : 0) + kWaitedMore) ++slow_work;
  present_.add(present);
  // A wait spent on the processor (a driver that spins in its wait) shows no time asleep. Once a picture is late so,
  // every one after it waits behind the one before, a refresh late for good. Such a present was handed over before the
  // refresh its loop planned for and returned after it: at it (its own work done before the wait) or its usual time
  // after it (the work after), within kSpunAfter. A present that does not wait is done by that refresh (the lead counts
  // its usual time), however long it takes, or a little after it when its work runs long. Two such in a row are taken
  // as waits. One alone is not: a present slow by its own work about the margin returns there often (findings.md,
  // "The delay it first won").
  // (The usual time is that of the presents done by their refresh: in a run of spinning ones the spin is in all of
  // them. With none yet, as when the run starts with the loop, any return after the refresh counts.)
  const uint64_t t = l.plan.target, usual = on_time_.median();
  const uint64_t after = l.presented >= t ? l.presented - t : 0;
  const bool late = !wait && !old_style && t && l.handed < t && t <= l.presented;
  const bool spanned = late && (on_time_.n == 0 || after <= kSpunAfter ||
                                (after + kSpunAfter >= usual && after <= usual + kSpunAfter));
  if (!wait && !late) on_time_.add(present);
  spun_ = spanned ? spun_ + 1 : 0;
  if (spun_ >= 2) {
    presented_ = l.presented;
    ++taken_spun;
  }
  off_.add(off);
  const uint64_t per = board_ns / static_cast<uint64_t>(n);
  frame_.add(per);
  // A loop's work for one frame: its board's part (less the frames beyond one), then the drawing up to the hand-over.
  const uint64_t done_at = std::clamp(l.frames_done, l.read, l.handed);
  uint64_t board = done_at - l.read;
  const uint64_t more = static_cast<uint64_t>(n - 1) * per;
  board = board > more ? board - more : 0;
  board_.add(board);
  draw_.add(l.handed - done_at);
  if (keep) {
    kept.push_back(l);
    if (kept.size() > 20000) kept.pop_front();
  }
}

void Pacer::learn(uint64_t at) {
  // Whether two moments are a whole number of refreshes apart (within kAgree).
  const auto agree = [this](uint64_t a, uint64_t b) {
    if (period_ == 0) return true;
    const uint64_t d = (a > b ? a - b : b - a) % period_;
    return std::min(d, period_ - d) <= kAgree;
  };
  if ((learnt_ && agree(at, learnt_)) || (doubt_ && agree(at, doubt_))) {
    learnt_ = at;  // the latest: the period known only as the display's mode gives it, a refresh long past drifts
    doubt_ = 0;
  } else {
    doubt_ = at;
  }
}

}  // namespace rg
