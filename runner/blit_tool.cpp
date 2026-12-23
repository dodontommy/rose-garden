// ibara-blit: the blitter's developer tool (docs/notes/findings.md, "A faster blitter").
//
// ibara-blit prove [--quick]
//   Proves the blitter's fast path (Cv1kBlitter::draw_sprite) against the plain one, MAME's loop through the colour
//   tables, which it keeps as the reference. No ROM set: the pens are made up. Two parts:
//   - The arithmetic, exhaustively. For every kind of draw (flip, tint, transparency, blending and its 64 pairs of
//     modes), every source alpha and destination alpha the kind reads (all 32 of each; one value of an alpha it does
//     not read), and every tint value (0-63; the three channels' tints differ), a row of pixels holds, in each
//     channel, every pair of source and destination values (0-31 each), and for the destination mode that adds the
//     source's red to all three channels (2), every triple of source red, destination red and the channel's
//     destination value; the opaque bit takes both values. Every pen the video RAM can hold has channels of 0-31 and
//     nothing but the opaque bit above them (uploads and draws write no other): those are all the inputs a channel's
//     result depends on in the plain code, so this is every input either path can meet.
//   - The loop around it, on random draws: random video RAM (pens of that form), random clip windows, positions that
//     cross the video RAM's edges and the clip's, sizes of 1 pixel to a few hundred, rows that overlap their own
//     source, flips both ways; both paths draw into their own copy of the video RAM, which must end alike.
//   --quick: the arithmetic for every kind, but only every 5th alpha and tint value; fewer random draws.
//   Exit 0 when the two are alike everywhere, 1 at the first difference (named).
//
// ibara-blit kinds --rom-dir DIR --inputs FILE --frames N [--game SET] [--cpu-timing interpreter|cache]
//                  [--engine interpreter|recomp] [--hot] [--plain | --ab]
//   Plays a scenario as ibara-headless does, watching the blitter (Cv1kBlitter::Watcher), and prints where its time
//   goes: the whole frame, the blitter's parts (the list's delay walk, uploads, draws, the screen copy), and the draws
//   by kind and by width, with the pixels each drew. --hot: after each draw, its destination is put back as it was
//   and the draw run again, now with its memory in the cache; that second time is the work without the waits on
//   memory, and the first minus it the waits (the second run is not counted in the frame). --plain: the plain path.
//   --ab: odd frames take the plain path, even ones the fast path, so both see the PC as it is at the time; each
//   kind's time a pixel on each, and their ratio, are printed (the machine computes the same either way).
//   The times are the processor's time stamp counter (x86-64) or the steady clock in ns (elsewhere).
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_M_X64) || defined(__x86_64__)
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
#endif

#include "cv1k_blitter.h"
#include "game.h"
#include "machine.h"
#include "machine_engine.h"
#include "power_on_clock.h"
#include "roms.h"

namespace {

using ibara::Cv1kBlitter;
using Clr = Cv1kBlitter::Clr;
using DrawKind = Cv1kBlitter::DrawKind;
using DrawParams = Cv1kBlitter::DrawParams;
using Rect = Cv1kBlitter::Rect;

constexpr int kW = Cv1kBlitter::kVramWidth;
constexpr int kH = Cv1kBlitter::kVramHeight;
constexpr int64_t kPixels = int64_t{kW} * kH;
constexpr uint32_t kOpaque = 0x20000000;

int fail(int code, const std::string &message) {
  std::fprintf(stderr, "ibara-blit: %s\n", message.c_str());
  return code;
}

uint64_t ticks() {
#if defined(_M_X64) || defined(__x86_64__)
  return __rdtsc();
#else
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
#endif
}

uint32_t pen(int r, int g, int b, bool opaque) {
  return (opaque ? kOpaque : 0) | (static_cast<uint32_t>(r) << 19) | (static_cast<uint32_t>(g) << 11) |
         (static_cast<uint32_t>(b) << 3);
}

std::string kind_name(const DrawKind &k) {
  std::string s = k.flipx ? "flipx " : "      ";
  s += k.transparent ? "transparent " : "opaque      ";
  s += k.tinted ? "tinted " : "       ";
  if (k.blended)
    s += "blend s" + std::to_string(k.s_mode) + " d" + std::to_string(k.d_mode);
  else
    s += k.tinted ? "unblended" : "copy";
  return s;
}

// The flat video RAM span of each row a draw writes, as draw_plain cuts it (-1 rows when it draws nothing).
struct Span {
  int64_t dst, end, src;  // the first source pixel read for dst
};
void spans(const DrawParams &p, const Rect &clip, bool flipx, std::vector<Span> &out) {
  out.clear();
  int src_x = p.src_x, src_y = p.src_y, dimx = p.dimx, dimy = p.dimy;
  int yf = 1;
  if (flipx) src_x += dimx - 1;
  if (p.flipy) {
    yf = -1;
    src_y += dimy - 1;
  }
  int starty = 0;
  if (p.dst_y_start < clip.min_y) starty = clip.min_y - p.dst_y_start;
  if (p.dst_y_start + dimy > clip.max_y) dimy -= (p.dst_y_start + dimy - 1) - clip.max_y;
  if (flipx ? (src_x & 0x1fff) < ((src_x - (dimx - 1)) & 0x1fff) : (src_x & 0x1fff) > ((src_x + (dimx - 1)) & 0x1fff))
    return;
  int startx = 0;
  if (p.dst_x_start < clip.min_x) startx = clip.min_x - p.dst_x_start;
  if (p.dst_x_start + dimx > clip.max_x) dimx -= (p.dst_x_start + dimx - 1) - clip.max_x;
  for (int y = starty; y < dimy; y++) {
    int64_t dst = int64_t{p.dst_y_start + y} * kW + p.dst_x_start + startx;
    int64_t end = dst + (dimx - startx);
    int64_t src = int64_t{(src_y + yf * y) & 0x0fff} * kW + (flipx ? src_x - startx : src_x + startx);
    if (dst < 0) {
      const int64_t skip = std::min<int64_t>(-dst, std::max<int64_t>(end - dst, 0));
      dst += skip;
      src += flipx ? -skip : skip;
    }
    end = std::min(end, kPixels);
    if (dst < end) out.push_back({dst, end, src});
  }
}

// ---- prove ----------------------------------------------------------------------------------------------------------

// Every kind of draw MAME has: 520 (flip x, transparency, tint, and blended with its 64 pairs of modes or not).
std::vector<DrawKind> all_kinds() {
  std::vector<DrawKind> out;
  for (int f = 0; f < 2; ++f)
    for (int tr = 0; tr < 2; ++tr)
      for (int ti = 0; ti < 2; ++ti) {
        DrawKind k;
        k.flipx = f;
        k.transparent = tr;
        k.tinted = ti;
        out.push_back(k);  // unblended
        for (int m = 0; m < 64; ++m) {
          k.blended = true;
          k.s_mode = static_cast<uint8_t>(m & 7);
          k.d_mode = static_cast<uint8_t>(m >> 3);
          out.push_back(k);
        }
      }
  return out;
}

std::string params_text(const DrawParams &p, const Rect &clip) {
  char b[300];
  std::snprintf(b, sizeof b,
                "src %d,%d dst %d,%d size %dx%d flipy %d s_alpha %d d_alpha %d tint %d,%d,%d clip x %d-%d y %d-%d",
                p.src_x, p.src_y, p.dst_x_start, p.dst_y_start, p.dimx, p.dimy, p.flipy ? 1 : 0, p.s_alpha, p.d_alpha,
                p.tint.r, p.tint.g, p.tint.b, clip.min_x, clip.max_x, clip.min_y, clip.max_y);
  return b;
}

std::string pen_text(uint32_t v) {
  char b[80];
  std::snprintf(b, sizeof b, "%08x (t%d r%u g%u b%u)", v, (v >> 29) & 1, (v >> 19) & 31, (v >> 11) & 31, (v >> 3) & 31);
  return b;
}

// One channel's test case: its source and destination values.
struct Case {
  uint8_t s[3], d[3];  // r, g, b
};

// The arithmetic part for one kind: returns an empty string, or the first difference.
std::string prove_arithmetic(const DrawKind &k, int step, uint64_t &pixels) {
  // The cases: each channel every (source, destination) pair; for destination mode 2, which adds the source's red
  // to every channel, every (source red, destination red, destination value) triple in green and blue.
  std::vector<Case> cases;
  const bool triples = k.blended && k.d_mode == 2;
  if (triples) {
    for (int i = 0; i < 32768; ++i) {
      const auto x = static_cast<uint8_t>(i & 31), y = static_cast<uint8_t>((i >> 5) & 31),
                 z = static_cast<uint8_t>(i >> 10);
      cases.push_back({{x, y, z}, {y, z, z}});
    }
  } else {
    for (int i = 0; i < 1024; ++i) {
      const auto a = static_cast<uint8_t>(i & 31), b = static_cast<uint8_t>(i >> 5);
      cases.push_back({{a, b, a}, {b, a, static_cast<uint8_t>((a + b) & 31)}});
    }
  }
  // Laid out as a sprite W wide (31: rows end in a pair and a single pen as well as fours) above its destination.
  const int w = triples ? 255 : 31;
  const int h = static_cast<int>((cases.size() + w - 1) / w);
  const size_t rows = static_cast<size_t>(2 * h);
  std::vector<uint32_t> start(rows * kW, 0), fast, plain;
  std::mt19937 rng(12345u + k.s_mode * 8u + k.d_mode);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const Case &c = cases[static_cast<size_t>(y * w + x) % cases.size()];
      const int sx = k.flipx ? w - 1 - x : x;
      // Every source pen opaque for a transparent kind (all must be computed); otherwise either.
      const bool sop = k.transparent || ((x + y) & 1);
      start[static_cast<size_t>(y) * kW + sx] = pen(c.s[0], c.s[1], c.s[2], sop);
      start[static_cast<size_t>(h + y) * kW + x] = pen(c.d[0], c.d[1], c.d[2], rng() & 1);
    }
  DrawParams p{};
  p.src_x = 0;
  p.src_y = 0;
  p.dst_x_start = 0;
  p.dst_y_start = h;
  p.dimx = w;
  p.dimy = h;
  p.flipy = false;
  const Rect clip{0, kW - 1, 0, static_cast<int>(rows) - 1};
  const bool reads_s = k.blended && (k.s_mode == 0 || k.s_mode == 4);
  const bool reads_d = k.blended && (k.d_mode == 0 || k.d_mode == 4);
  for (int sa = reads_s ? 0 : 19; sa <= (reads_s ? 31 : 19); sa += reads_s ? step : 1)
    for (int da = reads_d ? 0 : 11; da <= (reads_d ? 31 : 11); da += reads_d ? step : 1)
      for (int t = k.tinted ? 0 : 32; t <= (k.tinted ? 63 : 32); t += k.tinted ? step : 1) {
        p.s_alpha = static_cast<uint8_t>(sa);
        p.d_alpha = static_cast<uint8_t>(da);
        if (k.tinted)
          p.tint = {static_cast<uint8_t>(t), static_cast<uint8_t>((t + 21) & 63), static_cast<uint8_t>((t + 42) & 63)};
        else
          p.tint = {0x20, 0x20, 0x20};
        fast = start;
        plain = start;
        Cv1kBlitter::draw_sprite(fast.data(), clip, p, k, false);
        Cv1kBlitter::draw_sprite(plain.data(), clip, p, k, true);
        pixels += static_cast<uint64_t>(w) * static_cast<uint64_t>(h);
        if (fast != plain) {
          size_t i = 0;
          while (fast[i] == plain[i]) ++i;
          return kind_name(k) + ", " + params_text(p, clip) + ": pixel " + std::to_string(i % kW) + "," +
                 std::to_string(i / kW) + " fast " + pen_text(fast[i]) + ", plain " + pen_text(plain[i]) +
                 ", destination was " + pen_text(start[i]);
        }
      }
  return {};
}

// A random pen of the form the video RAM holds.
uint32_t random_pen(std::mt19937 &rng, int opaque_percent) {
  const uint32_t v = rng();
  return pen(v & 31, (v >> 5) & 31, (v >> 10) & 31, static_cast<int>((v >> 16) % 100) < opaque_percent);
}

// The loop part: random draws into two copies of the video RAM. Returns an empty string, or the first difference.
std::string prove_loops(int draws, uint64_t &pixels, uint64_t &overlapping) {
  std::vector<uint32_t> fast(static_cast<size_t>(kPixels)), plain;
  std::mt19937 rng(20261223u);
  // Random pictures in the top and bottom 512 rows, with runs of transparent pens; zeros between.
  for (int y = 0; y < kH; ++y) {
    if (y >= 512 && y < kH - 512) continue;
    int opaque = 70;
    for (int x = 0; x < kW; ++x) {
      if ((rng() & 63) == 0) opaque = static_cast<int>(rng() % 101);
      fast[static_cast<size_t>(y) * kW + x] = random_pen(rng, opaque);
    }
  }
  plain = fast;
  const std::vector<DrawKind> kinds = all_kinds();
  std::vector<Span> rows;
  auto row_in = [&rng]() {  // a row in the random parts
    const int y = static_cast<int>(rng() % 1024);
    return y < 512 ? y : kH - 1024 + y;
  };
  for (int n = 0; n < draws; ++n) {
    const DrawKind &k = kinds[rng() % kinds.size()];
    DrawParams p{};
    const uint32_t shape = rng() % 100;
    p.dimx = shape < 60 ? 1 + static_cast<int>(rng() % 40) : shape < 90 ? 1 + static_cast<int>(rng() % 300)
                                                                         : 1 + static_cast<int>(rng() % 1200);
    p.dimy = shape < 60 ? 1 + static_cast<int>(rng() % 40) : 1 + static_cast<int>(rng() % 64);
    p.src_x = static_cast<int>(rng() % kW);
    p.src_y = row_in();
    p.flipy = rng() & 1;
    p.s_alpha = static_cast<uint8_t>(rng() % 32);
    p.d_alpha = static_cast<uint8_t>(rng() % 32);
    p.tint = {static_cast<uint8_t>(rng() % 64), static_cast<uint8_t>(rng() % 64), static_cast<uint8_t>(rng() % 64)};
    Rect clip{0, kW - 1, 0, kH - 1};
    const uint32_t where = rng() % 100;
    if (where < 25) {  // over its own source: the same rows, a few pens either way
      p.dst_x_start = p.src_x + static_cast<int>(rng() % 17) - 8;
      p.dst_y_start = p.src_y + static_cast<int>(rng() % 3) - 1;
    } else if (where < 30) {  // a clip window reaching far past the video RAM's sides: rows run into others
      clip.min_x = -static_cast<int>(rng() % 30000);
      clip.max_x = static_cast<int>(rng() % 30000);
      clip.min_y = row_in() - 40;
      clip.max_y = clip.min_y + static_cast<int>(rng() % 100);
      p.dimx = 1 + static_cast<int>(rng() % 0x2000);
      p.dimy = 1 + static_cast<int>(rng() % 8);
      p.dst_x_start = static_cast<int>(rng() % 65536) - 32768;
      p.dst_y_start = p.src_y + static_cast<int>(rng() % 9) - 4;
    } else if (where < 40) {  // across an edge of the video RAM (the whole of it the clip)
      p.dst_x_start = (rng() & 1) ? -static_cast<int>(rng() % 400) : kW - static_cast<int>(rng() % 400);
      p.dst_y_start = (rng() & 1) ? -static_cast<int>(rng() % 80) : kH - static_cast<int>(rng() % 80);
    } else {  // somewhere, in a screen-like clip window that may cross the video RAM's edges
      clip.min_x = static_cast<int>(rng() % (kW + 200)) - 100;
      clip.max_x = clip.min_x + static_cast<int>(rng() % 400);
      clip.min_y = row_in() - 40;
      clip.max_y = clip.min_y + static_cast<int>(rng() % 320);
      p.dst_x_start = clip.min_x + static_cast<int>(rng() % 500) - 120;
      p.dst_y_start = clip.min_y + static_cast<int>(rng() % 400) - 60;
    }
    p.dst_x_start = static_cast<int16_t>(p.dst_x_start);  // as the register gives it
    p.dst_y_start = static_cast<int16_t>(p.dst_y_start);
    spans(p, clip, k.flipx, rows);
    for (const Span &s : rows) {
      pixels += static_cast<uint64_t>(s.end - s.dst);
      const int64_t m = s.end - s.dst;
      const int64_t lo = k.flipx ? s.src - m + 1 : s.src, hi = k.flipx ? s.src : s.src + m - 1;
      if (lo <= s.end - 1 && hi >= s.dst) overlapping++;
    }
    Cv1kBlitter::draw_sprite(fast.data(), clip, p, k, false);
    Cv1kBlitter::draw_sprite(plain.data(), clip, p, k, true);
    // The rows it may have written, and one either side.
    const int64_t first = std::max<int64_t>(0, int64_t{p.dst_y_start - 1} * kW);
    const int64_t last = std::min<int64_t>(kPixels, int64_t{p.dst_y_start + p.dimy + 1} * kW);
    if (first < last &&
        std::memcmp(fast.data() + first, plain.data() + first, static_cast<size_t>(last - first) * 4) != 0) {
      int64_t i = first;
      while (fast[static_cast<size_t>(i)] == plain[static_cast<size_t>(i)]) ++i;
      return "draw " + std::to_string(n) + ", " + kind_name(k) + ", " + params_text(p, clip) + ": pixel " +
             std::to_string(i % kW) + "," + std::to_string(i / kW) + " fast " + pen_text(fast[static_cast<size_t>(i)]) +
             ", plain " + pen_text(plain[static_cast<size_t>(i)]);
    }
  }
  if (fast != plain) return "the video RAM differs after the last draw, outside the rows compared";
  return {};
}

int prove(bool quick) {
  const auto started = std::chrono::steady_clock::now();
  std::printf("fast path: %s\n", Cv1kBlitter::fast_path_name());
  if (std::strcmp(Cv1kBlitter::fast_path_name(), "none") == 0)
    std::printf("this build has no fast path (cv1k_blit_simd.h): both sides are the plain loop, nothing is proven\n");
  const std::vector<DrawKind> kinds = all_kinds();
  const int step = quick ? 5 : 1;
  std::vector<std::string> errors(kinds.size());
  std::vector<uint64_t> pixels(kinds.size(), 0);
  std::atomic<size_t> next{0};
  const unsigned threads = std::max(1u, std::min(8u, std::thread::hardware_concurrency() / 2));
  std::vector<std::thread> pool;
  for (unsigned t = 0; t < threads; ++t)
    pool.emplace_back([&] {
      for (size_t i; (i = next++) < kinds.size();) errors[i] = prove_arithmetic(kinds[i], step, pixels[i]);
    });
  for (std::thread &t : pool) t.join();
  uint64_t total = 0;
  for (uint64_t n : pixels) total += n;
  int bad = 0;
  for (size_t i = 0; i < kinds.size(); ++i)
    if (!errors[i].empty()) {
      if (++bad <= 10) std::printf("DIFFERENCE (arithmetic) %s\n", errors[i].c_str());
    }
  std::printf("arithmetic: %zu kinds, %s alpha and tint value, %llu pixels each drawn both ways: %s\n", kinds.size(),
              quick ? "every 5th" : "every", static_cast<unsigned long long>(total),
              bad ? (std::to_string(bad) + " kinds differ").c_str() : "alike");
  uint64_t loop_pixels = 0, overlapping = 0;
  const int draws = quick ? 20000 : 200000;
  const std::string loops = prove_loops(draws, loop_pixels, overlapping);
  if (!loops.empty()) std::printf("DIFFERENCE (loops) %s\n", loops.c_str());
  std::printf("loops: %d random draws, %llu pixels, %llu rows over their own source: %s\n", draws,
              static_cast<unsigned long long>(loop_pixels), static_cast<unsigned long long>(overlapping),
              loops.empty() ? "alike" : "differ");
  std::printf("seconds: %.1f\n",
              std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
  const bool ok = bad == 0 && loops.empty();
  std::printf("result: %s\n", ok ? "the fast path is the plain one" : "DIFFERENCE");
  return ok ? 0 : 1;
}

// ---- kinds ----------------------------------------------------------------------------------------------------------

struct Tally {
  uint64_t count = 0, pixels = 0, cold = 0, hot = 0, rows = 0, overlap_rows = 0;
};

// Side 0 the fast path's draws, side 1 the plain path's (with --ab the frames alternate; else one side throughout).
class KindWatcher : public Cv1kBlitter::Watcher {
 public:
  KindWatcher(bool hot, bool plain, bool ab) : hot_(hot), ab_(ab), side_(plain ? 1 : 0) {}
  void set_frame(uint64_t frame) {
    if (ab_) side_ = static_cast<int>(frame & 1);
  }
  int side() const { return side_; }
  void begin(Cv1kBlitter::Part part, const Cv1kBlitter::DrawOp *op) override {
    const uint64_t entry = ticks();
    const auto i = static_cast<size_t>(part);
    if (part == Cv1kBlitter::Part::exec) own_at_exec_ = own_;
    if (op) {
      op_ = *op;
      spans(op->params, op->clip, op->kind.flipx, rows_);
      if (hot_) {
        saved_.clear();
        for (const Span &s : rows_) saved_.insert(saved_.end(), op->vram + s.dst, op->vram + s.end);
      }
    }
    start_[i] = ticks();
    own_ += start_[i] - entry;
  }
  void end(Cv1kBlitter::Part part) override {
    const uint64_t now = ticks();
    const auto i = static_cast<size_t>(part);
    const uint64_t t = now - start_[i];
    Side &x = sides_[side_];
    x.parts[i].count++;
    x.parts[i].cold += t;
    if (part == Cv1kBlitter::Part::exec) x.parts[i].cold -= own_ - own_at_exec_;  // the watcher's own work inside
    if (part != Cv1kBlitter::Part::draw) {
      own_ += ticks() - now;
      return;
    }
    uint64_t pixels = 0, overlap = 0;
    for (const Span &s : rows_) {
      pixels += static_cast<uint64_t>(s.end - s.dst);
      const int64_t n = s.end - s.dst;
      const int64_t lo = op_.kind.flipx ? s.src - n + 1 : s.src, hi = op_.kind.flipx ? s.src : s.src + n - 1;
      if (lo <= s.end - 1 && hi >= s.dst) overlap++;
    }
    uint64_t hot = 0;
    if (hot_) {
      // The destination as it was, and the same draw again: the same result, from memory now in the cache.
      size_t at = 0;
      for (const Span &s : rows_) {
        std::copy(saved_.begin() + static_cast<ptrdiff_t>(at),
                  saved_.begin() + static_cast<ptrdiff_t>(at + static_cast<size_t>(s.end - s.dst)), op_.vram + s.dst);
        at += static_cast<size_t>(s.end - s.dst);
      }
      const uint64_t a = ticks();
      Cv1kBlitter::draw_sprite(op_.vram, op_.clip, op_.params, op_.kind, side_ == 1);
      hot = ticks() - a;
    }
    auto add = [&](Tally &y) {
      y.count++;
      y.pixels += pixels;
      y.cold += t;
      y.hot += hot;
      y.rows += rows_.size();
      y.overlap_rows += overlap;
    };
    add(x.kinds[kind_name(op_.kind)]);
    const int width = rows_.empty() ? 0 : static_cast<int>(rows_.front().end - rows_.front().dst);
    int bucket = 0;
    while (bucket < 9 && width >= (2 << bucket)) bucket++;  // 1, 2-3, 4-7, ... 512+
    add(x.widths[bucket]);
    add(x.features[feature(op_.kind)]);
    own_ += ticks() - now;
  }
  // The watcher's own time (its bookkeeping and the hot runs), to take out of the frame's.
  uint64_t excluded() const { return own_; }
  bool plain() const override { return side_ == 1; }

  static std::string feature(const DrawKind &k) {
    if (!k.blended) return k.tinted ? "tinted, unblended" : "plain copy";
    return std::string(k.tinted ? "tinted, " : "") + "blended";
  }

  // `frame_ticks` and `frames`: each side's.
  std::string report(const std::array<uint64_t, 2> &frame_ticks, const std::array<uint64_t, 2> &frames) const {
    std::ostringstream o;
    char line[400];
    const int main = ab_ ? 0 : side_;
    const Side &m = sides_[main];
    auto pct = [&](uint64_t t, int side) {
      return 100.0 * static_cast<double>(t) / static_cast<double>(frame_ticks[side] ? frame_ticks[side] : 1);
    };
    const char *names[] = {"exec (delay + run)", "delay walk", "uploads", "draws", "screen copy"};
    for (int side = 0; side < 2; ++side) {
      if (!frames[side]) continue;
      const Side &x = sides_[side];
      std::snprintf(line, sizeof line, "%s: frames %llu, %.3f G ticks in run_frame (the watcher's own taken out)\n",
                    side ? "plain path" : "fast path", static_cast<unsigned long long>(frames[side]),
                    static_cast<double>(frame_ticks[side]) / 1e9);
      o << line;
      std::snprintf(line, sizeof line, "  blitter (exec + screen copy) %.2f%% of the frame\n",
                    pct(x.parts[0].cold + x.parts[4].cold, side));
      o << line;
      for (size_t i = 0; i < 5; ++i) {
        std::snprintf(line, sizeof line, "  part %-20s %10llu calls %8.3f G ticks %6.2f%%\n", names[i],
                      static_cast<unsigned long long>(x.parts[i].count), static_cast<double>(x.parts[i].cold) / 1e9,
                      pct(x.parts[i].cold, side));
        o << line;
      }
    }
    auto table = [&](const char *title, const std::vector<std::pair<std::string, Tally>> &rows,
                     const std::map<std::string, Tally> &other) {
      o << title << (ab_ ? " (the fast path's frames; plain t/px from the others)" : "") << "\n";
      std::snprintf(line, sizeof line, "  %-44s %10s %12s %7s %7s %7s %7s %8s%s\n", "", "draws", "pixels", "%frame",
                    "%draws", "t/px", "hot/px", "overlap", ab_ ? "  plain t/px  plain/fast" : "");
      o << line;
      for (const auto &[name, x] : rows) {
        const double px = x.pixels ? static_cast<double>(x.pixels) : 1.0;
        std::snprintf(line, sizeof line, "  %-44s %10llu %12llu %6.2f%% %6.2f%% %7.2f %7.2f %8llu", name.c_str(),
                      static_cast<unsigned long long>(x.count), static_cast<unsigned long long>(x.pixels),
                      pct(x.cold, main),
                      100.0 * static_cast<double>(x.cold) /
                          static_cast<double>(m.parts[3].cold ? m.parts[3].cold : 1),
                      static_cast<double>(x.cold) / px, static_cast<double>(x.hot) / px,
                      static_cast<unsigned long long>(x.overlap_rows));
        o << line;
        if (ab_) {
          const auto it = other.find(name);
          if (it != other.end() && it->second.pixels) {
            const double plain = static_cast<double>(it->second.cold) / static_cast<double>(it->second.pixels);
            std::snprintf(line, sizeof line, "  %11.2f  %10.2f", plain, plain / (static_cast<double>(x.cold) / px));
            o << line;
          }
        }
        o << "\n";
      }
    };
    std::vector<std::pair<std::string, Tally>> rows(m.kinds.begin(), m.kinds.end());
    std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.second.cold > b.second.cold; });
    table("draws by kind", rows, sides_[1].kinds);
    rows.assign(m.features.begin(), m.features.end());
    std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.second.cold > b.second.cold; });
    table("draws by what they do", rows, sides_[1].features);
    rows.clear();
    std::map<std::string, Tally> other;
    for (int b = 0; b < 10; ++b) {
      const int lo = b == 0 ? 1 : (1 << b), hi = (2 << b) - 1;
      const std::string name = b == 0   ? "width 0-1"
                               : b == 9 ? "width 512+"
                                        : "width " + std::to_string(lo) + "-" + std::to_string(hi);
      rows.emplace_back(name, m.widths[b]);
      other[name] = sides_[1].widths[b];
    }
    table("draws by width (pixels a row)", rows, other);
    if (ab_) {
      const Tally &f = sides_[0].parts[3], &p = sides_[1].parts[3];
      std::snprintf(line, sizeof line,
                    "draws a frame: fast %.3f M ticks, plain %.3f M ticks (plain/fast %.2f); blitter a frame: fast "
                    "%.3f M, plain %.3f M (plain/fast %.2f)\n",
                    static_cast<double>(f.cold) / 1e6 / static_cast<double>(frames[0]),
                    static_cast<double>(p.cold) / 1e6 / static_cast<double>(frames[1]),
                    (static_cast<double>(p.cold) / static_cast<double>(frames[1])) /
                        (static_cast<double>(f.cold) / static_cast<double>(frames[0])),
                    static_cast<double>(sides_[0].parts[0].cold + sides_[0].parts[4].cold) / 1e6 /
                        static_cast<double>(frames[0]),
                    static_cast<double>(sides_[1].parts[0].cold + sides_[1].parts[4].cold) / 1e6 /
                        static_cast<double>(frames[1]),
                    (static_cast<double>(sides_[1].parts[0].cold + sides_[1].parts[4].cold) /
                     static_cast<double>(frames[1])) /
                        (static_cast<double>(sides_[0].parts[0].cold + sides_[0].parts[4].cold) /
                         static_cast<double>(frames[0])));
      o << line;
    }
    return o.str();
  }

 private:
  struct Side {
    std::array<Tally, 5> parts{};
    std::map<std::string, Tally> kinds, features;
    std::array<Tally, 10> widths{};
  };
  bool hot_, ab_;
  int side_;
  std::array<uint64_t, 5> start_{};
  std::array<Side, 2> sides_{};
  Cv1kBlitter::DrawOp op_{};
  std::vector<Span> rows_;
  std::vector<uint32_t> saved_;
  uint64_t own_ = 0, own_at_exec_ = 0;
};

struct InputEvent {
  uint64_t frame;
  ibara::Button button;
  bool down;
};

int kinds(const std::map<std::string, std::string> &opt, bool hot, bool plain, bool ab) {
  for (const char *k : {"--rom-dir", "--inputs", "--frames"})
    if (!opt.count(k)) return fail(2, std::string("kinds needs ") + k);
  const ibara::Game *game = ibara::find_game("ibara");
  if (opt.count("--game") && !(game = ibara::find_game(opt.at("--game")))) return fail(2, "unknown --game");
  const uint64_t frames = std::stoull(opt.at("--frames"));
  std::vector<InputEvent> events;
  {
    std::ifstream in(opt.at("--inputs"));
    if (!in) return fail(2, "cannot open the inputs file");
    std::string frame, button, value;
    while (in >> frame >> button >> value) {
      const auto b = ibara::button_from_name(button);
      if (!b) return fail(2, "bad button " + button);
      events.push_back({std::stoull(frame), *b, value == "1"});
    }
  }
  ibara::RtcTime clock;
  if (std::string e = ibara::power_on_time(clock); !e.empty()) return fail(2, e);
  ibara::Machine machine(ibara::Roms::load(std::filesystem::path(opt.at("--rom-dir")), *game), clock);
  machine.set_frame_end_ram_read(true);
  if (opt.count("--cpu-timing"))
    machine.set_cpu_timing(opt.at("--cpu-timing") == "cache" ? ibara::Machine::CpuTiming::cache
                                                             : ibara::Machine::CpuTiming::interpreter);
  if (opt.count("--engine") && opt.at("--engine") == "recomp" && !ibara::recomp::use_recompiler(machine))
    return fail(2, "no executable memory for the recompiler");
  KindWatcher watcher(hot, plain, ab);
  machine.set_blit_watcher(&watcher);
  std::array<uint64_t, 2> total{}, own{}, counted{};
  size_t next = 0;
  for (uint64_t frame = 1; frame <= frames; ++frame) {
    for (; next < events.size() && events[next].frame == frame; ++next)
      machine.set_button(events[next].button, events[next].down);
    watcher.set_frame(frame);
    const uint64_t own_before = watcher.excluded();
    const uint64_t a = ticks();
    machine.run_frame();
    const auto side = static_cast<size_t>(watcher.side());
    total[side] += ticks() - a;
    own[side] += watcher.excluded() - own_before;
    counted[side]++;
  }
  machine.set_blit_watcher(nullptr);
  std::printf("fast path: %s%s%s%s\n", Cv1kBlitter::fast_path_name(), plain ? " (not used: --plain)" : "",
              ab ? ", the frames taking the fast and the plain path in turn" : "", hot ? ", hot runs" : "");
  std::printf("picture crc at the end: %08x, ram crc %08x\n", machine.picture_crc(), machine.ram_crc());
  std::fputs(watcher.report({total[0] - own[0], total[1] - own[1]}, counted).c_str(), stdout);
  return 0;
}

// ---- bench ----------------------------------------------------------------------------------------------------------

// Notes every draw (not uploads) while it is on.
class CaptureWatcher : public Cv1kBlitter::Watcher {
 public:
  void begin(Cv1kBlitter::Part, const Cv1kBlitter::DrawOp *op) override {
    if (op && on) ops.push_back(*op);
  }
  void end(Cv1kBlitter::Part) override {}
  bool on = false;
  std::vector<Cv1kBlitter::DrawOp> ops;
};

int bench(const std::map<std::string, std::string> &opt) {
  for (const char *k : {"--rom-dir", "--inputs", "--from"})
    if (!opt.count(k)) return fail(2, std::string("bench needs ") + k);
  const ibara::Game *game = ibara::find_game("ibara");
  if (opt.count("--game") && !(game = ibara::find_game(opt.at("--game")))) return fail(2, "unknown --game");
  const uint64_t from = std::stoull(opt.at("--from"));
  const uint64_t span = opt.count("--capture") ? std::stoull(opt.at("--capture")) : 300;
  const int rounds = opt.count("--rounds") ? std::stoi(opt.at("--rounds")) : 5;
  std::vector<InputEvent> events;
  {
    std::ifstream in(opt.at("--inputs"));
    if (!in) return fail(2, "cannot open the inputs file");
    std::string frame, button, value;
    while (in >> frame >> button >> value) {
      const auto b = ibara::button_from_name(button);
      if (!b) return fail(2, "bad button " + button);
      events.push_back({std::stoull(frame), *b, value == "1"});
    }
  }
  ibara::RtcTime clock;
  if (std::string e = ibara::power_on_time(clock); !e.empty()) return fail(2, e);
  ibara::Machine machine(ibara::Roms::load(std::filesystem::path(opt.at("--rom-dir")), *game), clock);
  if (opt.count("--cpu-timing") && opt.at("--cpu-timing") == "cache")
    machine.set_cpu_timing(ibara::Machine::CpuTiming::cache);
  ibara::recomp::use_recompiler(machine);
  CaptureWatcher capture;
  machine.set_blit_watcher(&capture);
  std::vector<uint32_t> snapshot;
  size_t next = 0;
  for (uint64_t frame = 1; frame <= from + span; ++frame) {
    for (; next < events.size() && events[next].frame == frame; ++next)
      machine.set_button(events[next].button, events[next].down);
    if (frame == from + 1) {
      snapshot = machine.video_ram();
      capture.on = true;
    }
    machine.run_frame();
  }
  machine.set_blit_watcher(nullptr);
  std::printf("captured %zu draws of frames %llu-%llu; %d rounds, each path in turn\n", capture.ops.size(),
              static_cast<unsigned long long>(from + 1), static_cast<unsigned long long>(from + span), rounds);
  std::vector<uint32_t> work(snapshot.size());
  std::vector<uint64_t> pixels(capture.ops.size(), 0);
  std::vector<Span> rows;
  for (size_t i = 0; i < capture.ops.size(); ++i) {
    const auto &op = capture.ops[i];
    spans(op.params, op.clip, op.kind.flipx, rows);
    for (const Span &s : rows) pixels[i] += static_cast<uint64_t>(s.end - s.dst);
  }
  // For each path, the best round's time of each draw.
  std::array<std::vector<uint64_t>, 2> best;
  std::array<uint64_t, 2> best_total{UINT64_MAX, UINT64_MAX};
  std::vector<uint64_t> t(capture.ops.size());
  for (int r = 0; r < rounds; ++r)
    for (int k = 0; k < 2; ++k) {
      const int side = (r & 1) ? 1 - k : k;
      work = snapshot;
      uint64_t total = 0;
      for (size_t i = 0; i < capture.ops.size(); ++i) {
        const auto &op = capture.ops[i];
        const uint64_t a = ticks();
        Cv1kBlitter::draw_sprite(work.data(), op.clip, op.params, op.kind, side == 1);
        t[i] = ticks() - a;
        total += t[i];
      }
      if (total < best_total[side]) {
        best_total[side] = total;
        best[side] = t;
      }
    }
  std::map<std::string, std::array<uint64_t, 5>> by_kind, by_width, by_both;  // pixels, fast, plain, draws, rows
  for (size_t i = 0; i < capture.ops.size(); ++i) {
    const auto &op = capture.ops[i];
    spans(op.params, op.clip, op.kind.flipx, rows);
    const int width = rows.empty() ? 0 : static_cast<int>(rows.front().end - rows.front().dst);
    int bucket = 0;
    while (bucket < 9 && width >= (2 << bucket)) bucket++;
    char wname[32];
    std::snprintf(wname, sizeof wname, "width %4d+", bucket == 0 ? 0 : 1 << bucket);
    for (auto *m : {&by_kind, &by_width, &by_both}) {
      auto &x = (*m)[m == &by_kind    ? kind_name(op.kind)
                     : m == &by_width ? std::string(wname)
                                      : kind_name(op.kind) + " " + wname];
      x[0] += pixels[i];
      x[1] += best[0][i];
      x[2] += best[1][i];
      x[3] += 1;
      x[4] += rows.size();
    }
  }
  auto table = [](const char *title, const std::map<std::string, std::array<uint64_t, 5>> &m, uint64_t all) {
    std::printf("%s\n  %-44s %12s %9s %9s %8s %8s %8s %8s\n", title, "", "pixels", "px/draw", "rows/draw", "%fast",
                "fast/px", "plain/px", "ratio");
    std::vector<std::pair<std::string, std::array<uint64_t, 5>>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.second[1] > b.second[1]; });
    for (const auto &[name, x] : v) {
      const double px = x[0] ? static_cast<double>(x[0]) : 1.0;
      const double draws = x[3] ? static_cast<double>(x[3]) : 1.0;
      std::printf("  %-44s %12llu %9.1f %9.1f %7.2f%% %8.2f %8.2f %8.2f\n", name.c_str(),
                  static_cast<unsigned long long>(x[0]), static_cast<double>(x[0]) / draws,
                  static_cast<double>(x[4]) / draws, 100.0 * static_cast<double>(x[1]) / static_cast<double>(all), static_cast<double>(x[1]) / px,
                  static_cast<double>(x[2]) / px, x[1] ? static_cast<double>(x[2]) / static_cast<double>(x[1]) : 0.0);
    }
  };
  table("by kind", by_kind, best_total[0]);
  table("by width", by_width, best_total[0]);
  table("by kind and width", by_both, best_total[0]);
  // How far a narrow draw's source is from its destination within a 4 KB page (the processor compares the low 12
  // bits of a load's address with the stores still waiting to be written).
  {
    std::map<int, uint64_t> rows_at;
    for (const auto &op : capture.ops) {
      spans(op.params, op.clip, op.kind.flipx, rows);
      if (rows.empty() || rows.front().end - rows.front().dst > 15) continue;
      const int64_t first_src = op.kind.flipx ? rows.front().src - (rows.front().end - rows.front().dst - 1)
                                              : rows.front().src;
      const int bytes = static_cast<int>(((first_src - rows.front().dst) * 4) & 4095);
      const int signed_bytes = bytes >= 2048 ? bytes - 4096 : bytes;
      const int bucket = std::abs(signed_bytes) < 64 ? signed_bytes : (signed_bytes < 0 ? -9999 : 9999);
      rows_at[bucket] += rows.size();
    }
    std::printf("narrow draws (under 16 wide): rows by source minus destination, in bytes, modulo 4096\n");
    for (const auto &[b, n] : rows_at)
      std::printf("  %s %llu\n", b == 9999 ? "64 or more" : b == -9999 ? "-64 or less" : std::to_string(b).c_str(),
                  static_cast<unsigned long long>(n));
  }
  std::printf("draws: fast %.1f M ticks, plain %.1f M ticks: plain/fast %.3f\n",
              static_cast<double>(best_total[0]) / 1e6, static_cast<double>(best_total[1]) / 1e6,
              static_cast<double>(best_total[1]) / static_cast<double>(best_total[0]));
  return 0;
}

}  // namespace

int main(int argc, char **argv) {
  if (argc < 2) return fail(2, "ibara-blit prove [--quick] | kinds --rom-dir DIR --inputs FILE --frames N ...");
  const std::string mode = argv[1];
  std::map<std::string, std::string> opt;
  bool hot = false, plain = false, quick = false, ab = false;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--hot") {
      hot = true;
    } else if (a == "--plain") {
      plain = true;
    } else if (a == "--ab") {
      ab = true;
    } else if (a == "--quick") {
      quick = true;
    } else if (a.rfind("--", 0) == 0 && i + 1 < argc) {
      opt[a] = argv[++i];
    } else {
      return fail(2, "unknown argument " + a);
    }
  }
  try {
    if (mode == "kinds") return kinds(opt, hot, plain, ab);
    if (mode == "prove") return prove(quick);
    if (mode == "bench") return bench(opt);
  } catch (const std::exception &e) {
    return fail(2, e.what());
  }
  return fail(2, "unknown mode " + mode);
}
