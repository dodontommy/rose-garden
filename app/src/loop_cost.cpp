#include "loop_cost.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <new>

#include "pacing.h"

namespace rg {

namespace {
std::atomic<uint64_t> g_allocs{0};
std::atomic<uint64_t> g_renderer_allocs{0};
thread_local bool t_count = false;
}  // namespace

uint64_t allocations() { return g_allocs.load(std::memory_order_relaxed); }
uint64_t renderer_allocations() { return g_renderer_allocs.load(std::memory_order_relaxed); }
void count_allocations_here() { t_count = true; }

}  // namespace rg

// The heap, counted: the program's own operator new (the standard lets a program replace it), malloc beneath it as
// before. Only the plain forms: the aligned ones stay the library's, with their own delete.
namespace {
void *counted_new(std::size_t n) {
  if (rg::t_count) {
    rg::g_allocs.fetch_add(1, std::memory_order_relaxed);
    if (rg::render_count::inside > 0) rg::g_renderer_allocs.fetch_add(1, std::memory_order_relaxed);
  }
  if (n == 0) n = 1;
  for (;;) {
    if (void *p = std::malloc(n)) return p;
    std::new_handler h = std::get_new_handler();
    if (!h) throw std::bad_alloc();
    h();
  }
}
}  // namespace

void *operator new(std::size_t n) { return counted_new(n); }
void *operator new[](std::size_t n) { return counted_new(n); }
void *operator new(std::size_t n, const std::nothrow_t &) noexcept {
  try {
    return counted_new(n);
  } catch (...) {
    return nullptr;
  }
}
void *operator new[](std::size_t n, const std::nothrow_t &) noexcept {
  try {
    return counted_new(n);
  } catch (...) {
    return nullptr;
  }
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { std::free(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { std::free(p); }

namespace rg {

const char *LoopCost::name(Part p) {
  switch (p) {
    case kEvents: return "events";
    case kInput: return "input";
    case kBoard: return "board";
    case kAhead: return "run-ahead";
    case kRankStory: return "rank story";
    case kGadgetRead: return "gadgets read";
    case kAchievements: return "achievements";
    case kRecord: return "replay recorded";
    case kSound: return "sound";
    case kUpload: return "picture upload";
    case kScreen: return "screen, side art, filters";
    case kGadgets: return "gadgets drawn";
    case kMarks: return "play marks";
    case kMenus: return "menus";
    case kPresent: return "present";
    case kGadgetScreen: return "gadget screen";
    case kWait: return "waiting";
    case kSelftest: return "self-test";
    case kCount: break;
  }
  return "?";
}

LoopCost::Counts &LoopCost::Counts::operator+=(const Counts &o) {
  calls += o.calls;
  made += o.made;
  uploads += o.uploads;
  targets += o.targets;
  allocs += o.allocs;
  renderer_allocs += o.renderer_allocs;
  return *this;
}

LoopCost::Counts LoopCost::counts_now() {
  Counts c;
  c.calls = render_count::calls.load(std::memory_order_relaxed);
  c.made = render_count::made.load(std::memory_order_relaxed);
  c.uploads = render_count::uploads.load(std::memory_order_relaxed);
  c.targets = render_count::targets.load(std::memory_order_relaxed);
  c.allocs = allocations();
  c.renderer_allocs = renderer_allocations();
  return c;
}

namespace {
LoopCost::Counts since(const LoopCost::Counts &a, const LoopCost::Counts &b) {
  return {b.calls - a.calls, b.made - a.made, b.uploads - a.uploads, b.targets - a.targets, b.allocs - a.allocs,
          b.renderer_allocs - a.renderer_allocs};
}
}  // namespace

void LoopCost::start() {
  sum_ = Sum{};
  in_loop_ = false;
  on_ = true;
}

void LoopCost::loop_begin() {
  if (!on_) return;
  in_loop_ = true;
  loop_n0_ = counts_now();
  loop_t0_ = thread_cpu_ns();
}

void LoopCost::loop_end(bool drew, int frames) {
  if (!on_ || !in_loop_) return;
  in_loop_ = false;
  const uint64_t t = thread_cpu_ns();
  const Counts n = since(loop_n0_, counts_now());
  ++sum_.loops;
  sum_.draws += drew ? 1 : 0;
  sum_.frames += static_cast<uint64_t>(std::max(0, frames));
  sum_.loop_ns += t - loop_t0_;
  sum_.all += n;
  sum_.most_calls = std::max(sum_.most_calls, n.calls);
  sum_.most_made = std::max(sum_.most_made, n.made);
  sum_.most_uploads = std::max(sum_.most_uploads, n.uploads);
  sum_.most_allocs = std::max(sum_.most_allocs, n.allocs);
}

LoopCost::Scope::Scope(LoopCost *c, Part p) : c_(c), p_(p) {
  if (!c_) return;
  n0_ = counts_now();
  t0_ = thread_cpu_ns();
}

LoopCost::Scope::~Scope() {
  if (!c_ || !c_->in_loop_) return;
  const uint64_t t = thread_cpu_ns();
  c_->sum_.ns[p_] += t - t0_;
  c_->sum_.part_counts[p_] += since(n0_, counts_now());
}

}  // namespace rg
