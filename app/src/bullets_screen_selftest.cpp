// The self-test's group `bullets-screen` (bullet_view.h; findings.md, "Enemy bullets"): Settings > Display's Enemy
// bullets, in the program.
//
// First the machine alone, as the program runs it (the recompiler, cache timing), two boards of each game side by side
// (Ibara's set is the self-test's, Black Label's and Pink Sweets' zips are looked for in ROSEGARDEN_SELFTEST_ROMS): the
// achievements' credit from power-on (ach_play_held, the coin at 1500, on again after a game over as the `bullets`
// group plays it) to a dense pattern, the same presses on both boards, run-ahead of two frames and of one over a
// stretch of both. One board with the marks off; the other with them on as the program has them (BulletView: the
// draws logged, the bullets found, the marks drawn each frame on a copy of the picture shown, run-ahead's pictures
// too), the look changed on the way, turned off and on again, and the bullets of two frames on looked for as under
// the pause menu (BulletView::look_ahead):
// - `bullets-screen-same-ibara`, `-blk`, `-pink`: the two boards the same at every frame (work RAM's CRC, the
//   picture's, each frame's sound), and their states the same at the end, byte for byte (or but for a few bytes of
//   structs' padding, which the machine run on from each state shows to be no part of it: run_on); marks were drawn
//   (kEnough frames at least), only round the bullets (no pixel changed beyond kNear of a mark's box), and never into
//   the board's own picture or video RAM. Their cost a frame is noted (findings.md).
// - `bullets-screen-looks`: at the densest picture near the end, the game's picture as it is, outlined and coloured,
//   a row a game, each look changed round its bullets and only there (the picture: that sheet, twice the size).
// - `bullets-screen-colours`: over the play, the ground round every bullet marked and the bullets' own pixels: how
//   far each look's colour stands from them (CIE 1976 Lab distances; under 20 counts as near), in plain sight and as
//   protanopia, deuteranopia and tritanopia see them (Machado, Oliveira and Fernandes 2009, full strength, in linear
//   light), and the two looks from each other; held to the kColour* bars.
// Then a start of the program (Ibara), the marks set to Outline, played from Play, fast-forwarded, until the game shows
// bullets:
// - `bullets-screen-play`: the picture shown in play has the marks, changed only round the bullets the finder shows;
//   the board's own picture (upright_, the native screenshot's) has none; the credit stays plain (not casual).
// - `bullets-screen-row-en`, `bullets-screen-row-ja`: first, from the title menu before the game has drawn a bullet,
//   the row's picture the sample, captioned so; then under the pause menu, Settings > Display, the Enemy bullets row
//   with its picture taken from the game's own bullets (not the sample), the look Outline, then Colour (written to
//   settings.toml, the paused picture marked again in it), then Off (the paused picture plain); each in English and in
//   Japanese. Last, played on with the marks off and paused again, Outline chosen: the paused picture marked from the
//   bullets two frames on, the board's own picture kept.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "bullet_view.h"
#include "bullets_tally.h"
#include "crc32.h"
#include "machine_engine.h"
#include "png.h"
#include "run_ahead.h"
#include "selftest_groups.h"
#include "selftest_parts.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "ui_parts.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr int kW = ibara::Machine::kScreenWidth, kH = ibara::Machine::kScreenHeight;
constexpr uint64_t kCoinAt = 1500;
constexpr uint64_t kFrom = 1600;   // the marks on from here
constexpr uint64_t kEnough = 300;  // frames with marks drawn, at least
constexpr int kNear = 3;           // pixels round a mark's box the marks may change
constexpr int kBulletsScreenPhase = 87;  // the museum's 80..83, the rank screen's 84..86

struct Credit {
  const char *mame_set;
  const char *step;
  uint64_t to;  // the last frame: near the stretch's densest pattern (the `bullets` group's)
};
constexpr Credit kCredits[] = {
    {"ibara", "bullets-screen-same-ibara", 8460},
    {"ibarablk", "bullets-screen-same-blk", 9240},
    {"pinkswts", "bullets-screen-same-pink", 10620},
};

// The colours' check: a histogram of 4 bits a channel.
constexpr int kBins = 16 * 16 * 16;
using Histogram = std::vector<uint64_t>;
int bin_of(uint32_t p) { return static_cast<int>(((p >> 20) & 0xf) << 8 | ((p >> 12) & 0xf) << 4 | ((p >> 4) & 0xf)); }
uint32_t colour_of_bin(int b) {
  const uint32_t r = static_cast<uint32_t>(b >> 8 & 0xf) * 17, g = static_cast<uint32_t>(b >> 4 & 0xf) * 17,
                 bl = static_cast<uint32_t>(b & 0xf) * 17;
  return r << 16 | g << 8 | bl;
}

// One board's run.
struct Board {
  bool marks = false;
  std::vector<uint32_t> hashes;  // a frame each from kFrom
  std::vector<uint8_t> state;
  uint32_t ram_crc = 0, vram_crc = 0, picture_crc = 0;  // at the end, whole
  std::string problem;
  // The marks' board: frames marked, pixels changed beyond kNear of a mark, the board's own picture and video RAM
  // touched; the cost; the densest picture near the end, plain and with each look, and its marks.
  uint64_t marked = 0, away = 0, own_touched = 0, ahead_marked = 0;
  size_t looked_ahead = 0;
  BulletView::Cost cost;
  size_t dense_n = 0;
  uint64_t dense_frame = 0;
  std::vector<uint32_t> dense[3];
  std::string dense_problem;
  Histogram ground = Histogram(kBins, 0), bullet = Histogram(kBins, 0);
  double seconds = 0;
  std::unique_ptr<ibara::Machine> machine;  // kept for run_on, then let go
};

struct GameRun {
  const GameDesc *game = nullptr;
  const Credit *credit = nullptr;
  std::filesystem::path set;
  Board off, on;
};

bool held(ibara::Button button, uint64_t f) {
  bool down = f >= kCoinAt && ach_play_held(button, f - kCoinAt);
  if (f >= kCoinAt + 3000) {
    if (button == ibara::Button::coin1) down = down || (f % 180 >= 51 && f % 180 < 55);
    if (button == ibara::Button::start1) down = down || (f % 180 >= 57 && f % 180 < 59);
  }
  return down;
}

// Counts the pixels of `marked` that differ from `plain` beyond kNear of every mark's box.
uint64_t changed_away(const std::vector<uint32_t> &plain, const std::vector<uint32_t> &marked,
                      const std::vector<BulletMark> &marks, std::vector<uint8_t> &near) {
  near.assign(static_cast<size_t>(kW) * kH, 0);
  for (const BulletMark &mk : marks)
    for (int y = std::max(0, mk.y - kNear); y < std::min(kH, mk.y + mk.h + kNear); ++y)
      for (int x = std::max(0, mk.x - kNear); x < std::min(kW, mk.x + mk.w + kNear); ++x)
        near[static_cast<size_t>(y) * kW + x] = 1;
  uint64_t away = 0;
  for (size_t i = 0; i < plain.size() && i < marked.size(); ++i)
    away += ((plain[i] ^ marked[i]) & 0xffffff) && !near[i];
  return away;
}

// The ground round each bullet marked (a ring 2 to 4 pixels out from its box, in no bullet's box) and the bullets'
// own pixels, into the histograms.
void add_colours(const std::vector<uint32_t> &pic, const std::vector<uint32_t> &vram,
                 const std::vector<BulletMark> &marks, Board &b, std::vector<uint8_t> &boxes) {
  boxes.assign(static_cast<size_t>(kW) * kH, 0);
  for (const BulletMark &mk : marks)
    for (int y = std::max(0, mk.y - 1); y < std::min(kH, mk.y + mk.h + 1); ++y)
      for (int x = std::max(0, mk.x - 1); x < std::min(kW, mk.x + mk.w + 1); ++x)
        boxes[static_cast<size_t>(y) * kW + x] = 1;
  for (const BulletMark &mk : marks) {
    if (!mk.drawn) continue;
    for (int y = mk.y - 4; y < mk.y + mk.h + 4; ++y)
      for (int x = mk.x - 4; x < mk.x + mk.w + 4; ++x) {
        if (x < 0 || y < 0 || x >= kW || y >= kH) continue;
        const bool ring = x < mk.x - 1 || y < mk.y - 1 || x > mk.x + mk.w || y > mk.y + mk.h;
        const size_t i = static_cast<size_t>(y) * kW + x;
        if (ring) {
          if (!boxes[i]) ++b.ground[bin_of(pic[i])];
          continue;
        }
        const int i0 = x - mk.x, j0 = y - mk.y;
        if (i0 < 0 || j0 < 0 || i0 >= mk.w || j0 >= mk.h) continue;
        const int sy = (mk.src_y + (mk.flip_y ? mk.h - 1 - j0 : j0)) & (ibara::Cv1kBlitter::kVramHeight - 1);
        const int sx = (mk.src_x + (mk.flip_x ? mk.w - 1 - i0 : i0)) & (ibara::Cv1kBlitter::kVramWidth - 1);
        if (vram[static_cast<size_t>(sy) * ibara::Cv1kBlitter::kVramWidth + sx] & 0x20000000u) ++b.bullet[bin_of(pic[i])];
      }
  }
}

void run_board(GameRun &g, Board &b) {
  const auto started = std::chrono::steady_clock::now();
  RomSetResult r = read_rom_set(g.set, g.game);
  if (!r.problems.empty()) {
    b.problem = "its set could not be read: " + describe(r.problems);
    return;
  }
  const ibara::Game *machine_game = ibara::find_game(g.game->mame_set);
  if (!machine_game) {
    b.problem = "the machine does not know it";
    return;
  }
  std::unique_ptr<ibara::Machine> m;
  try {
    ibara::Roms roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]),
                                               std::move(r.files.data[2]), r.files.data[3], *machine_game);
    m = std::make_unique<ibara::Machine>(std::move(roms), ibara::RtcTime{2026, 12, 18, 6, 12, 0, 0});
  } catch (const ibara::RomError &e) {
    b.problem = e.what();
    return;
  }
  m->set_cpu_timing(ibara::Machine::CpuTiming::cache);
  ibara::recomp::use_recompiler(*m);
  m->set_sound_recording(true);
  BulletView view;
  view.attach(g.game->id);
  if (b.marks && !view.offered()) {
    b.problem = "the game's bullets are not offered (bullet_layout)";
    return;
  }
  ibara::RunAhead ahead;
  std::vector<int16_t> sound;
  std::vector<uint32_t> out, pic;
  std::vector<uint8_t> scratch, scratch2;
  const uint64_t to = g.credit->to;
  // Run-ahead of two frames, then of one, on both boards; on the marks' board the marks off a while, then the bullets
  // of two frames on looked for (as under the pause menu); the looks changed every 400 frames.
  const uint64_t ahead2_from = to - 900, ahead1_from = to - 600, ahead_to = to - 400;
  const uint64_t off_from = to - 350, off_to = to - 300, look_at = to - 200, dense_from = to - 150;
  while (m->frame() < to) {
    const uint64_t f = m->frame() + 1;
    for (size_t k = 0; k < static_cast<size_t>(ibara::Button::count); ++k)
      m->set_button(static_cast<ibara::Button>(k), held(static_cast<ibara::Button>(k), f));
    const bool on = b.marks && f >= kFrom && !(f >= off_from && f < off_to);
    const EnemyBullets look = (f / 400) % 2 ? EnemyBullets::kColour : EnemyBullets::kOutline;
    view.before_frame(*m, on);
    m->run_frame();
    view.after_frame(*m);
    sound.clear();
    m->take_sound(sound);
    if (f < kFrom) continue;
    uint32_t h = m->ram_crc() ^ m->picture_crc() * 31u;
    h = ibara::crc32(h, sound.data(), sound.size() * sizeof(int16_t));
    const int frames_ahead = f >= ahead2_from && f < ahead1_from ? 2 : f >= ahead1_from && f < ahead_to ? 1 : 0;
    if (frames_ahead) {
      view.before_ahead(*m, frames_ahead);
      if (!ahead.run(*m, frames_ahead)) b.problem = "run-ahead could not run";
      view.after_ahead(*m);
      h = ibara::crc32(h, ahead.screen().data(), ahead.screen().size() * sizeof(uint32_t));
    }
    if (f == look_at) {
      // The bullets of two frames on, as under the pause menu: run ahead and put back (ibara::RunAhead). The board
      // without the marks runs the same frames ahead, so the two differ by the marks alone.
      std::vector<BulletMark> marks;
      if (b.marks) {
        if (view.look_ahead(*m, pic, marks)) b.looked_ahead = marks.size();
      } else {
        ibara::RunAhead same;
        same.run(*m, 2);
      }
    }
    b.hashes.push_back(h);
    if (!on) continue;
    // The picture shown, marked as the program marks it (App::update_picture), the board's own untouched.
    const std::vector<uint32_t> &shown = frames_ahead ? ahead.screen() : m->screen();
    const uint32_t own_before = ibara::crc32(0, shown.data(), shown.size() * sizeof(uint32_t));
    if (view.draw(shown, m->video_ram(), look, frames_ahead, out)) {
      ++b.marked;
      b.ahead_marked += frames_ahead != 0;
      b.away += changed_away(shown, out, view.marks(frames_ahead), scratch);
      if (f % 2 == 0 && !frames_ahead) add_colours(shown, m->video_ram(), view.marks(0), b, scratch2);
    }
    if (ibara::crc32(0, shown.data(), shown.size() * sizeof(uint32_t)) != own_before) ++b.own_touched;
    // The densest picture near the end, with each look.
    if (f >= dense_from && !frames_ahead && view.marks(0).size() > b.dense_n) {
      b.dense_n = view.marks(0).size();
      b.dense_frame = f;
      b.dense[0] = shown;
      for (int l = 1; l < 3; ++l) view.draw(shown, m->video_ram(), static_cast<EnemyBullets>(l), 0, b.dense[l]);
      std::string wrong;
      for (int l = 1; l < 3; ++l) {
        size_t changed = 0;
        for (size_t i = 0; i < shown.size(); ++i) changed += ((shown[i] ^ b.dense[l][i]) & 0xffffff) != 0;
        const uint64_t far = changed_away(shown, b.dense[l], view.marks(0), scratch);
        if (!changed) wrong += std::string(wrong.empty() ? "" : "; ") + (l == 1 ? "Outline" : "Colour") + " changed nothing";
        if (far)
          wrong += std::string(wrong.empty() ? "" : "; ") + (l == 1 ? "Outline" : "Colour") + " changed " +
                   std::to_string(far) + " pixels away from the bullets";
      }
      b.dense_problem = wrong;
    }
  }
  b.cost = view.cost();
  b.state = m->save_state();
  b.ram_crc = ibara::crc32(0, m->work_ram().data(), m->work_ram().size());
  b.vram_crc = ibara::crc32(0, m->video_ram().data(), m->video_ram().size() * sizeof(uint32_t));
  b.picture_crc = ibara::crc32(0, m->screen().data(), m->screen().size() * sizeof(uint32_t));
  b.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
  view.before_frame(*m, false);  // the draws no longer logged into `view`, which goes now
  b.machine = std::move(m);
}

// From `state`, kRunOn frames on (the presses as the credit's), a hash a frame as run_board's.
constexpr uint64_t kRunOn = 300;
constexpr size_t kMostLooseBytes = 16;  // bytes of the states at the end that may differ (the structs' padding)
std::vector<uint32_t> run_on(ibara::Machine &m, const std::vector<uint8_t> &state) {
  m.load_state(state);
  std::vector<uint32_t> hashes;
  std::vector<int16_t> sound;
  m.take_sound(sound);
  for (uint64_t k = 0; k < kRunOn; ++k) {
    const uint64_t f = m.frame() + 1;
    for (size_t i = 0; i < static_cast<size_t>(ibara::Button::count); ++i)
      m.set_button(static_cast<ibara::Button>(i), held(static_cast<ibara::Button>(i), f));
    m.run_frame();
    sound.clear();
    m.take_sound(sound);
    uint32_t h = m.ram_crc() ^ m.picture_crc() * 31u;
    hashes.push_back(ibara::crc32(h, sound.data(), sound.size() * sizeof(int16_t)));
  }
  hashes.push_back(ibara::crc32(0, m.video_ram().data(), m.video_ram().size() * sizeof(uint32_t)));
  return hashes;
}

// ---- Colours: sRGB to linear light, the simulations of colour blindness, CIE Lab.

struct Lab {
  double l, a, b;
};
double to_linear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
enum Vision { kPlain, kProtan, kDeutan, kTritan, kVisions };
const char *const kVisionNames[kVisions] = {"plain sight", "protanopia", "deuteranopia", "tritanopia"};
// Machado, Oliveira and Fernandes (2009), severity 1.0, on linear RGB.
constexpr double kMachado[kVisions][9] = {
    {1, 0, 0, 0, 1, 0, 0, 0, 1},
    {0.152286, 1.052583, -0.204868, 0.114503, 0.786281, 0.099216, -0.003882, -0.048116, 1.051998},
    {0.367322, 0.860646, -0.227968, 0.280085, 0.672501, 0.047413, -0.011820, 0.042940, 0.968881},
    {1.255528, -0.076749, -0.178779, -0.078411, 0.930809, 0.147602, 0.004733, 0.691367, 0.303900},
};
Lab lab_of(uint32_t rgb, int vision) {
  const double r0 = to_linear((rgb >> 16 & 0xff) / 255.0), g0 = to_linear((rgb >> 8 & 0xff) / 255.0),
               b0 = to_linear((rgb & 0xff) / 255.0);
  const double *M = kMachado[vision];
  const double r = std::clamp(M[0] * r0 + M[1] * g0 + M[2] * b0, 0.0, 1.0);
  const double g = std::clamp(M[3] * r0 + M[4] * g0 + M[5] * b0, 0.0, 1.0);
  const double b = std::clamp(M[6] * r0 + M[7] * g0 + M[8] * b0, 0.0, 1.0);
  const double x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047, y = 0.2126 * r + 0.7152 * g + 0.0722 * b,
               z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883;
  auto f = [](double t) { return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16.0 / 116.0; };
  return {116 * f(y) - 16, 500 * (f(x) - f(y)), 200 * (f(y) - f(z))};
}
double delta_e(const Lab &p, const Lab &q) { return std::hypot(p.l - q.l, p.a - q.a, p.b - q.b); }
constexpr double kNearE = 20;  // CIE 1976 distance under which two colours are near

uint32_t tinted(uint32_t p, uint32_t c, int t) {
  uint32_t o = 0;
  for (int sh = 0; sh <= 16; sh += 8) {
    const uint32_t a = p >> sh & 0xff, b = c >> sh & 0xff;
    o |= (a * static_cast<uint32_t>(255 - t) / 255 + b * static_cast<uint32_t>(t) / 255) << sh;
  }
  return o;
}

// The share of `hist`'s pixels near `colour` (of each pixel tinted, `tint` > 0), in `vision`.
double share_near(const Histogram &hist, uint32_t colour, int vision) {
  const Lab c = lab_of(colour, vision);
  uint64_t n = 0, near = 0;
  for (int i = 0; i < kBins; ++i)
    if (hist[static_cast<size_t>(i)]) {
      n += hist[static_cast<size_t>(i)];
      if (delta_e(lab_of(colour_of_bin(i), vision), c) < kNearE) near += hist[static_cast<size_t>(i)];
    }
  return n ? static_cast<double>(near) / static_cast<double>(n) : 0;
}
// Of the bullets' pixels tinted and the ground's, the share of pairs near each other, in `vision`.
double tinted_share_near(const Histogram &bullets, const Histogram &ground, int vision,
                         uint32_t colour = kColourColour) {
  std::vector<std::pair<Lab, uint64_t>> g, t;
  for (int i = 0; i < kBins; ++i) {
    if (ground[static_cast<size_t>(i)]) g.push_back({lab_of(colour_of_bin(i), vision), ground[static_cast<size_t>(i)]});
    if (bullets[static_cast<size_t>(i)])
      t.push_back({lab_of(tinted(colour_of_bin(i), colour, kColourStrength), vision), bullets[static_cast<size_t>(i)]});
  }
  double n = 0, near = 0;
  for (const auto &[tl, tn] : t)
    for (const auto &[gl, gn] : g) {
      const double w = static_cast<double>(tn) * static_cast<double>(gn);
      n += w;
      if (delta_e(tl, gl) < kNearE) near += w;
    }
  return n > 0 ? near / n : 0;
}
// Of the bullets' pixels, the share the tint leaves near what the game drew (barely changed), in `vision`.
double tint_barely(const Histogram &bullets, int vision, uint32_t colour = kColourColour) {
  double n = 0, near = 0;
  for (int i = 0; i < kBins; ++i)
    if (bullets[static_cast<size_t>(i)]) {
      const uint32_t c = colour_of_bin(i);
      const double w = static_cast<double>(bullets[static_cast<size_t>(i)]);
      if (delta_e(lab_of(c, vision), lab_of(tinted(c, colour, kColourStrength), vision)) < kNearE) near += w;
      n += w;
    }
  return n > 0 ? near / n : 0;
}
// The bullets' pixels as the game draws them against the same tinted: the mean distance, in `vision`.
double tint_moves(const Histogram &bullets, int vision, uint32_t colour = kColourColour) {
  double n = 0, sum = 0;
  for (int i = 0; i < kBins; ++i)
    if (bullets[static_cast<size_t>(i)]) {
      const uint32_t c = colour_of_bin(i);
      const double w = static_cast<double>(bullets[static_cast<size_t>(i)]);
      sum += w * delta_e(lab_of(c, vision), lab_of(tinted(c, colour, kColourStrength), vision));
      n += w;
    }
  return n > 0 ? sum / n : 0;
}

// The bars, as measured (findings.md), each game on its own and in every vision: of the ground round the bullets, no
// more than this share near the outline's colour or near a bullet coloured; of the bullets' own pixels, no more than
// this near the outline, and no more than this left near what the game drew by the colour; the colour moves the bullets
// this far at least on average; and the two looks' colours this far apart.
constexpr double kColourMostNearGround = 0.03, kColourMostNearBullets = 0.05, kColourMostBarely = 1.0 / 3,
                 kColourLeastMove = 30, kColourLeastApart = 40;

std::string pct(double v) {
  char s[32];
  std::snprintf(s, sizeof s, "%.1f%%", v * 100);
  return s;
}
std::string fixed1(double v) {
  char s[32];
  std::snprintf(s, sizeof s, "%.1f", v);
  return s;
}

// Pictures side by side, upright, `scale` times.
std::vector<uint32_t> row_of(const std::vector<const std::vector<uint32_t> *> &pics, int scale, int &w_out) {
  const int gap = 8, uw = kH * scale, uh = kW * scale;
  const int n = static_cast<int>(pics.size());
  w_out = n * uw + (n - 1) * gap;
  std::vector<uint32_t> sheet(static_cast<size_t>(w_out) * uh, 0x101018);
  for (int i = 0; i < n; ++i) {
    if (pics[static_cast<size_t>(i)]->size() != static_cast<size_t>(kW) * kH) continue;
    const std::vector<uint32_t> up = upright(*pics[static_cast<size_t>(i)], scale);
    for (int y = 0; y < uh; ++y)
      std::copy_n(up.begin() + static_cast<std::ptrdiff_t>(y) * uw, uw,
                  sheet.begin() + static_cast<std::ptrdiff_t>(y) * w_out + i * (uw + gap));
  }
  return sheet;
}

void machine_steps(SelftestLog &log, const Options &options) {
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::vector<std::unique_ptr<GameRun>> runs;
  std::error_code ec;
  for (const Credit &c : kCredits) {
    const GameDesc *game = nullptr;
    for (const GameDesc &g : games())
      if (std::string(g.mame_set) == c.mame_set) game = &g;
    const bool given = game == &default_game();
    const std::filesystem::path set = !game || !options.game ? std::filesystem::path()
                                      : given                ? *options.game
                                      : roms && *roms ? path_from_utf8(roms) / (std::string(c.mame_set) + ".zip")
                                                      : std::filesystem::path();
    if (set.empty() || (!given && !std::filesystem::is_regular_file(set, ec))) {
      log.steps.push_back({c.step, false, "", options.game ? "its set is not at hand (ROSEGARDEN_SELFTEST_ROMS)"
                                                           : "no ROM set given"});
      continue;
    }
    auto r = std::make_unique<GameRun>();
    r->game = game;
    r->credit = &c;
    r->set = set;
    r->on.marks = true;
    runs.push_back(std::move(r));
  }
  {
    std::vector<std::future<void>> all;
    for (auto &r : runs) {
      all.push_back(std::async(std::launch::async, run_board, std::ref(*r), std::ref(r->off)));
      all.push_back(std::async(std::launch::async, run_board, std::ref(*r), std::ref(r->on)));
    }
    for (auto &f : all) f.get();
    for (auto &r : runs) r->off.machine.reset();
  }

  Histogram ground(kBins, 0), bullets(kBins, 0);
  std::vector<uint32_t> sheet;
  int sheet_w = 0, sheet_h = 0;
  std::string looks_wrong, looks_note;
  for (const auto &rp : runs) {
    const GameRun &g = *rp;
    const std::string title = g.game->title_en;
    SelftestLog::Step step{g.credit->step, false, "", ""};
    if (!g.off.problem.empty() || !g.on.problem.empty()) {
      step.note = g.off.problem.empty() ? g.on.problem : g.off.problem;
      log.steps.push_back(step);
      continue;
    }
    std::string wrong;
    size_t first_diff = SIZE_MAX;
    for (size_t i = 0; i < std::min(g.off.hashes.size(), g.on.hashes.size()); ++i)
      if (g.off.hashes[i] != g.on.hashes[i]) {
        first_diff = i;
        break;
      }
    if (first_diff != SIZE_MAX)
      wrong += "the boards PARTED at frame " + std::to_string(kFrom + first_diff);
    if (g.off.hashes.size() != g.on.hashes.size()) wrong += std::string(wrong.empty() ? "" : "; ") + "unequal runs";
    const bool same_state = g.off.state == g.on.state && !g.off.state.empty();
    std::string state_note = "the states at the end the same, " + std::to_string(g.on.state.size()) + " bytes";
    if (!same_state) {
      // A state holds a few bytes that are no part of the machine: the padding inside structs written whole (the
      // on-chip timer unit's, Sh7709sOnChip::Tmu, after tocr and tstr; some in the CPU's part), left as the heap had
      // it when the board was made (findings.md, "Enemy bullets"). So bytes that differ pass only when they are few,
      // the whole work RAM, video RAM and picture are the same, and the machine run on from each state computes the
      // same frames.
      size_t first = 0, n = 0;
      for (size_t i = 0; i < std::min(g.off.state.size(), g.on.state.size()); ++i)
        if (g.off.state[i] != g.on.state[i]) first = n++ ? first : i;
      const bool same_whole = g.off.ram_crc == g.on.ram_crc && g.off.vram_crc == g.on.vram_crc &&
                              g.off.picture_crc == g.on.picture_crc && g.off.state.size() == g.on.state.size();
      bool same_on = false;
      if (same_whole && n <= kMostLooseBytes && rp->on.machine) {
        try {
          same_on = run_on(*rp->on.machine, g.off.state) == run_on(*rp->on.machine, g.on.state);
        } catch (const ibara::StateError &e) {
          wrong += std::string(wrong.empty() ? "" : "; ") + "a state did not load: " + e.what();
        }
      }
      state_note = "the states at the end differ in " + std::to_string(n) + " bytes (the first at " +
                   std::to_string(first) + " of " + std::to_string(g.on.state.size()) + "; work RAM, video RAM and " +
                   "picture " + (same_whole ? "the same" : "NOT the same") + "; " +
                   (same_on ? "from each state " + std::to_string(kRunOn) + " frames on the same, so not the machine's"
                            : "run on from each state NOT the same") +
                   ")";
      if (!same_on) wrong += std::string(wrong.empty() ? "" : "; ") + state_note;
    }
    rp->on.machine.reset();
    if (g.on.marked < kEnough)
      wrong += std::string(wrong.empty() ? "" : "; ") + "marks drawn in only " + std::to_string(g.on.marked) + " frames";
    if (g.on.ahead_marked == 0) wrong += std::string(wrong.empty() ? "" : "; ") + "no run-ahead picture marked";
    if (g.on.away)
      wrong += std::string(wrong.empty() ? "" : "; ") + std::to_string(g.on.away) + " pixels changed AWAY from the bullets";
    if (g.on.own_touched)
      wrong += std::string(wrong.empty() ? "" : "; ") + "the board's own picture CHANGED in " +
               std::to_string(g.on.own_touched) + " frames";
    if (!g.on.looked_ahead) wrong += std::string(wrong.empty() ? "" : "; ") + "no bullets found two frames on";
    const BulletView::Cost &c = g.on.cost;
    const double finder = c.frames ? c.finder_us / static_cast<double>(c.frames) : 0;
    const double marks = c.drawn ? c.marks_us / static_cast<double>(c.drawn) : 0;
    step.ok = wrong.empty();
    const std::string note =
        title + ", frames " + std::to_string(kFrom) + " to " + std::to_string(g.credit->to) + " (run-ahead of 2, then 1, " +
        "over 500 of them), a board with the marks off and one with them on: the work RAM, the picture and the sound " +
        (first_diff == SIZE_MAX ? "the same at each of " + std::to_string(g.on.hashes.size()) + " frames" : "NOT the same") +
        ", " + state_note + "; marks drawn in " + std::to_string(g.on.marked) + " frames (" + std::to_string(g.on.ahead_marked) +
        " of run-ahead's pictures), the look changed every 400, off 50 frames and on again, " +
        std::to_string(g.on.looked_ahead) + " bullets found two frames on; no pixel changed beyond " +
        std::to_string(kNear) + " of a bullet's box" + (g.on.away ? " (BUT " + std::to_string(g.on.away) + ")" : "") +
        "; the cost a frame: the finder " + fixed1(finder) + " us, the marks " + fixed1(marks) + " us (" +
        std::to_string(c.drawn) + " frames), the finder's most " + fixed1(c.most_us) + " us; " + fixed1(g.off.seconds) +
        " s and " + fixed1(g.on.seconds) + " s";
    step.note = wrong.empty() ? note : wrong + " — " + note;
    log.steps.push_back(step);
    for (int i = 0; i < kBins; ++i) {
      ground[static_cast<size_t>(i)] += g.on.ground[static_cast<size_t>(i)];
      bullets[static_cast<size_t>(i)] += g.on.bullet[static_cast<size_t>(i)];
    }
    // The densest picture, as it is and with each look.
    if (g.on.dense_n == 0) {
      looks_wrong += std::string(looks_wrong.empty() ? "" : "; ") + title + ": no picture with bullets near the end";
      continue;
    }
    if (!g.on.dense_problem.empty()) looks_wrong += std::string(looks_wrong.empty() ? "" : "; ") + title + ": " + g.on.dense_problem;
    looks_note += std::string(looks_note.empty() ? "" : "; ") + title + " at frame " + std::to_string(g.on.dense_frame) +
                  " with " + std::to_string(g.on.dense_n) + " bullets";
    int w = 0;
    const std::vector<uint32_t> row = row_of({&g.on.dense[0], &g.on.dense[1], &g.on.dense[2]}, 2, w);
    if (!sheet.empty()) {
      sheet.resize(sheet.size() + static_cast<size_t>(16) * sheet_w, 0x101018);
      sheet_h += 16;
    } else {
      sheet_w = w;
    }
    if (w == sheet_w) {
      sheet.insert(sheet.end(), row.begin(), row.end());
      sheet_h += 2 * kW;
    }
  }
  SelftestLog::Step looks{"bullets-screen-looks", false, "", ""};
  looks.ok = looks_wrong.empty() && !sheet.empty();
  looks.note = (looks_wrong.empty() ? std::string() : looks_wrong + " — ") + looks_note +
               "; each look changes the picture round the bullets only";
  if (!sheet.empty() && ibara::write_png(log.out / "bullets-screen-looks.png", sheet, sheet_w, sheet_h)) {
    looks.shot = "bullets-screen-looks.png";
    looks.note += "; the picture: a row a game, as it is, Outline, Colour, twice the size";
  } else if (sheet.empty() && looks_wrong.empty()) {
    looks.note = "no game played";
  }
  log.steps.push_back(looks);

  // The colours: each game's play on its own (its grounds and its own bullets), then the three together.
  SelftestLog::Step colours{"bullets-screen-colours", false, "", ""};
  std::string wrong, note = "near: a CIE 1976 distance under " + fixed1(kNearE);
  auto judge = [&](const std::string &who, const Histogram &gr, const Histogram &bu) {
    uint64_t n_ground = 0, n_bullets = 0;
    for (int i = 0; i < kBins; ++i) n_ground += gr[static_cast<size_t>(i)], n_bullets += bu[static_cast<size_t>(i)];
    note += "; " + who + ": " + std::to_string(n_ground) + " pixels of ground round the bullets and " +
            std::to_string(n_bullets) + " of the bullets themselves";
    if (n_ground < 10000 || n_bullets < 10000) {
      wrong += std::string(wrong.empty() ? "" : "; ") + who + ": too few pixels to judge";
      return;
    }
    for (int v = 0; v < kVisions; ++v) {
      const double og = share_near(gr, kOutlineColour, v), ob = share_near(bu, kOutlineColour, v);
      const double cg = tinted_share_near(bu, gr, v), mv = tint_moves(bu, v), barely = tint_barely(bu, v);
      const double apart = delta_e(lab_of(kOutlineColour, v), lab_of(kColourColour, v));
      note += "; " + std::string(kVisionNames[v]) + ": the outline near " + pct(og) + " of the ground and " + pct(ob) +
              " of the bullets, the coloured bullets near " + pct(cg) + " of the ground, moved " + fixed1(mv) +
              " from the game's own (" + pct(barely) + " of their pixels barely), the two colours " + fixed1(apart) +
              " apart";
      auto bad = [&](const std::string &what) {
        wrong += std::string(wrong.empty() ? "" : "; ") + who + ", " + kVisionNames[v] + ": " + what;
      };
      if (og > kColourMostNearGround) bad("the outline near " + pct(og) + " of the ground");
      if (ob > kColourMostNearBullets) bad("the outline near " + pct(ob) + " of the bullets");
      if (cg > kColourMostNearGround) bad("the coloured bullets near " + pct(cg) + " of the ground");
      if (mv < kColourLeastMove) bad("the colour moves the bullets only " + fixed1(mv));
      if (barely > kColourMostBarely) bad("the colour leaves " + pct(barely) + " of the bullets' pixels as they were");
      if (apart < kColourLeastApart) bad("the two colours only " + fixed1(apart) + " apart");
    }
  };
  for (const auto &rp : runs)
    if (rp->off.problem.empty() && rp->on.problem.empty()) judge(rp->game->title_en, rp->on.ground, rp->on.bullet);
  judge("the three together", ground, bullets);
  // For choosing (findings.md): each game's histograms (OUT/bullets-colours-<game>.bin: the ground's 4096 counts, then
  // the bullets', 64-bit little-endian), to try other colours on (local scratch).
  if (SDL_getenv("ROSEGARDEN_BULLETS_COLOURS"))
    for (const auto &rp : runs) {
      std::vector<uint8_t> bytes;
      for (const Histogram *hist : {&rp->on.ground, &rp->on.bullet})
        for (const uint64_t v : *hist)
          for (int k = 0; k < 8; ++k) bytes.push_back(static_cast<uint8_t>(v >> (8 * k)));
      std::ofstream(log.out / ("bullets-colours-" + std::string(rp->game->id) + ".bin"), std::ios::binary)
          .write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
  colours.ok = wrong.empty() && !runs.empty();
  colours.note = wrong.empty() ? note : wrong + " — " + note;
  log.steps.push_back(colours);
}

}  // namespace

// ---- The start: play with the marks, then the row.

namespace {
struct BulletsScreenSteps;
struct PlayWatch {
  uint64_t frames = 0, marked = 0, away = 0, own_marked = 0, casual = 0;
  size_t most = 0;
  bool shot = false, plain_before = false;
  std::string row_notes, row_wrong;
};
}  // namespace

template <>
void App::group_steps<BulletsScreenSteps>() {
  using namespace selftest_parts;
  auto &S_ = st_->script;
  auto w = std::make_shared<PlayWatch>();
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto fast = [this](bool on) {
    st_->fast_frames = on ? 6 : 0;
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), on);
  };
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  auto to_entry = [this](Page page, int want) {
    return [this, page, want] {
      if (ui_->page() != page) return false;
      const int at = ui_->selection(page);
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        const SDL_Scancode k = at < want ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UP;
        push_key(window_, k, true), push_key(window_, k, false);
      }
      return false;
    };
  };
  auto to_display_tab = [this] {
    if (ui_->page() != Page::kSettings) return false;
    if (ui_->tab() == 0) return true;
    if (st_->stage_frames % 3 == 0) push_key(window_, SDL_SCANCODE_Q, true), push_key(window_, SDL_SCANCODE_Q, false);
    return false;
  };
  auto to_last_row = [this] {  // the Display page's row above More, Enemy bullets
    const int last = ui_->rows_in_use() - 2;
    const int at = ui_->selection(Page::kSettings);
    if (at == last) return true;
    if (st_->stage_frames % 3 == 0) {
      const SDL_Scancode k = at < last ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UP;
      push_key(window_, k, true), push_key(window_, k, false);
    }
    return false;
  };
  // Before the game has drawn a bullet: Settings from the title menu, the row's picture the sample, so captioned.
  S_.push_back(to_entry(Page::kTitle, 4));
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(4));
  S_.push_back(to_display_tab);
  S_.push_back(to_last_row);
  S_.push_back(wait(kSettle));
  S_.push_back([this, w] {
    using namespace ui_parts;
    const SDL_FRect r = ui_->bullet_still_rect();
    std::string wrong;
    if (still_.ok) wrong = "a picture of the game's bullets before any was drawn";
    if (!sample_still_.ok || !still_tex_ || still_tex_of_ != &sample_still_)
      wrong += std::string(wrong.empty() ? "" : "; ") + "the sample NOT shown";
    if (r.w <= 0 || r.h <= 0) wrong += std::string(wrong.empty() ? "" : "; ") + "the row's picture NOT drawn";
    std::string note;
    const bool en = shoot("bullets-screen-row-en-sample.png", note);
    set_language("ja");
    const bool ja = shoot("bullets-screen-row-ja-sample.png", note);
    set_language(settings_.language);
    const std::string line = "from the title menu, before the game drew a bullet: the sample (" +
                             std::to_string(sample_still_.bullets) + " drawn discs), captioned " +
                             tr(S::kEnemyBulletsSample) + (en && ja ? "" : "; a picture NOT written") +
                             (wrong.empty() ? "" : " — " + wrong);
    w->row_notes += (w->row_notes.empty() ? "" : "; ") + line;
    if (!wrong.empty() || !en || !ja) w->row_wrong += (w->row_wrong.empty() ? "" : "; ") + line;
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(10));
  S_.push_back([this] {  // Play, the title menu's first entry
    if (ui_->selection(ui_->page()) == 0 || st_->stage_frames > 120) return true;
    if (st_->stage_frames % 3 == 0) push_key(window_, SDL_SCANCODE_UP, true), push_key(window_, SDL_SCANCODE_UP, false);
    return false;
  });
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this, fast] {
    if (mode_ != Mode::kGame) return false;
    fast(true);
    return true;
  });
  // Played on, fast-forwarded, the fire held, until the picture shows 6 bullets marked (or 6000 frames).
  S_.push_back([this, w, fast] {
    input_.press(ibara::Button::p1_b1, (machine_->frame() / 8) % 2 == 0);
    ++w->frames;
    w->casual += rec_.casual;
    const std::vector<BulletMark> &shown = bullets_.marks(ahead_shown_ ? ahead_.frames() : 0);
    if (picture_marked_) {
      ++w->marked;
      // The upright pictures: the shown one against the board's own, changed only round the marks (upright).
      for (int y = 0; y < kGameHeight; ++y)
        for (int x = 0; x < kGameWidth; ++x) {
          const size_t i = static_cast<size_t>(y) * kGameWidth + x;
          if (!((upright_[i] ^ upright_marked_[i]) & 0xffffff)) continue;
          const int bx = ibara::Machine::kScreenWidth - 1 - y, by = x;
          bool near = false;
          for (const BulletMark &mk : shown)
            near = near || (bx >= mk.x - kNear && bx < mk.x + mk.w + kNear && by >= mk.y - kNear && by < mk.y + mk.h + kNear);
          w->away += !near;
        }
      // The board's own picture, upright: the native screenshot's, with no marks.
      const std::vector<uint32_t> &src = ahead_shown_ ? ahead_.screen() : machine_->screen();
      bool same = true;
      for (int y = 0; y < kGameHeight && same; ++y)
        for (int x = 0; x < kGameWidth && same; ++x)
          same = upright_[static_cast<size_t>(y) * kGameWidth + x] ==
                 src[static_cast<size_t>(x) * ibara::Machine::kScreenWidth + (ibara::Machine::kScreenWidth - 1 - y)];
      w->own_marked += !same;
    }
    w->most = std::max(w->most, shown.size());
    if ((picture_marked_ && shown.size() >= 6) || w->frames > 1500) {
      input_.press(ibara::Button::p1_b1, false);
      fast(false);
      return true;
    }
    return false;
  });
  S_.push_back(wait(2));
  S_.push_back([this, w, step] {
    std::string note;
    w->shot = shoot("bullets-screen-play.png", note);
    std::string wrong;
    if (!w->marked) wrong = "no picture in play was marked";
    if (w->away) wrong += std::string(wrong.empty() ? "" : "; ") + std::to_string(w->away) + " pixels changed AWAY from the bullets";
    if (w->own_marked) wrong += std::string(wrong.empty() ? "" : "; ") + "the board's own picture HAD marks in " + std::to_string(w->own_marked) + " frames";
    if (w->casual) wrong += std::string(wrong.empty() ? "" : "; ") + "the credit was CASUAL";
    if (!earns(rec_)) wrong += std::string(wrong.empty() ? "" : "; ") + "the credit does NOT earn (not plain)";
    const std::string n = "Ibara with Outline, played from Play, fast-forwarded: " + std::to_string(w->marked) + " of " +
                          std::to_string(w->frames) + " loops' pictures marked (the most " + std::to_string(w->most) +
                          " bullets), changed only round them; the board's own picture (the native screenshot's) " +
                          (w->own_marked ? "MARKED" : "without marks") + "; the credit " +
                          (rec_.casual ? "casual" : "plain") + note;
    step("bullets-screen-play", wrong.empty() && w->shot, w->shot ? "bullets-screen-play.png" : "", wrong.empty() ? n : wrong + " — " + n);
    return true;
  });
  // The pause menu, Settings, the Display page, the last row.
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(10));
  S_.push_back(to_entry(Page::kPause, 4));  // Settings on the pause menu
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(4));
  S_.push_back(to_display_tab);
  S_.push_back(to_last_row);
  S_.push_back(wait(kSettle));
  // Each look: its picture in English and in Japanese, the setting written, the paused picture as set.
  for (int look = 1; look <= 3; ++look) {
    const EnemyBullets want = look == 3 ? EnemyBullets::kOff : static_cast<EnemyBullets>(look);
    if (look > 1) {
      S_.push_back(key(SDL_SCANCODE_RIGHT));
      S_.push_back(wait(kSettle));
    }
    S_.push_back([this, w, look, want] {
      using namespace ui_parts;
      const Settings disk = settings_on_disk(opt_.data);
      const SDL_FRect r = ui_->bullet_still_rect();
      const std::string value = ui_->row_value(S::kEnemyBullets);
      std::string wrong;
      if (settings_.enemy_bullets != want || disk.enemy_bullets != want) wrong = "the setting NOT written as chosen";
      if (value != tr(kBulletNames[static_cast<int>(want)])) wrong += std::string(wrong.empty() ? "" : "; ") + "the row shows " + value;
      if (r.w <= 0 || r.h <= 0) wrong += std::string(wrong.empty() ? "" : "; ") + "the row's picture NOT drawn";
      if (!still_.ok) wrong += std::string(wrong.empty() ? "" : "; ") + "the picture is the sample, not the game's bullets";
      if (still_tex_look_ != static_cast<int>(want)) wrong += std::string(wrong.empty() ? "" : "; ") + "the picture shows another look";
      if ((want != EnemyBullets::kOff) != picture_marked_)
        wrong += std::string(wrong.empty() ? "" : "; ") + "the paused picture " + (picture_marked_ ? "marked" : "NOT marked");
      std::string note;
      const std::string names[3] = {"off", "outline", "colour"};
      const std::string file = "bullets-screen-row-en-" + names[static_cast<int>(want)] + ".png";
      const bool en = shoot(file, note);
      set_language("ja");
      const std::string file_ja = "bullets-screen-row-ja-" + names[static_cast<int>(want)] + ".png";
      const bool ja = shoot(file_ja, note);
      const std::string value_ja = ui_->row_value(S::kEnemyBullets);
      if (value_ja.empty() || value_ja == value) wrong += std::string(wrong.empty() ? "" : "; ") + "the row NOT in Japanese";
      set_language(settings_.language);
      const std::string line = "under the pause menu, " + value + " / " + value_ja + ": the row's picture " +
                               std::to_string(static_cast<int>(r.w)) + " x " + std::to_string(static_cast<int>(r.h)) +
                               " from the game's bullets (" +
                               std::to_string(still_.bullets) + " in it, frame " + std::to_string(still_.frame) +
                               "), settings.toml holds it, the paused picture " + (picture_marked_ ? "marked" : "plain") +
                               (en && ja ? "" : "; a picture NOT written") + (wrong.empty() ? "" : " — " + wrong);
      (void)look;
      w->row_notes += (w->row_notes.empty() ? "" : "; ") + line;
      if (!wrong.empty() || !en || !ja) w->row_wrong += (w->row_wrong.empty() ? "" : "; ") + line;
      return true;
    });
  }
  // Off in play, then on under the pause menu: the finder knows no bullets, so the frozen picture is marked from those
  // two frames on (App::draw_paused_ahead).
  S_.push_back([this] {  // back to play
    if (mode_ == Mode::kGame) return true;
    if (st_->stage_frames % 12 == 0) push_key(window_, SDL_SCANCODE_ESCAPE, true), push_key(window_, SDL_SCANCODE_ESCAPE, false);
    return false;
  });
  S_.push_back(wait(30));
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(10));
  S_.push_back(to_entry(Page::kPause, 4));
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(4));
  S_.push_back(to_display_tab);
  S_.push_back(to_last_row);
  S_.push_back(wait(kSettle));
  S_.push_back([this, w] {
    w->plain_before = settings_.enemy_bullets == EnemyBullets::kOff && !picture_marked_ && bullets_.marks(0).empty();
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_RIGHT));
  S_.push_back(wait(kSettle));
  S_.push_back([this, w] {
    std::string wrong;
    if (!w->plain_before) wrong = "the marks were not off with no bullets known before";
    if (settings_.enemy_bullets != EnemyBullets::kOutline) wrong += std::string(wrong.empty() ? "" : "; ") + "Outline NOT chosen";
    if (paused_ahead_marks_.empty() || paused_ahead_frame_ != machine_->frame())
      wrong += std::string(wrong.empty() ? "" : "; ") + "no bullets found two frames on";
    if (!picture_marked_) wrong += std::string(wrong.empty() ? "" : "; ") + "the paused picture NOT marked";
    std::vector<uint8_t> scratch;
    const uint64_t far = picture_marked_ ? changed_away(paused_ahead_picture_, marked_board_, paused_ahead_marks_, scratch) : 0;
    if (far) wrong += std::string(wrong.empty() ? "" : "; ") + std::to_string(far) + " pixels changed AWAY from the bullets";
    // upright_ the board's own picture of the frame paused on (the native screenshot's), unmarked.
    const std::vector<uint32_t> &own = ahead_shown_ ? ahead_.screen() : machine_->screen();
    bool same = true;
    for (int y = 0; y < kGameHeight && same; ++y)
      for (int x = 0; x < kGameWidth && same; ++x)
        same = upright_[static_cast<size_t>(y) * kGameWidth + x] ==
               own[static_cast<size_t>(x) * ibara::Machine::kScreenWidth + (ibara::Machine::kScreenWidth - 1 - y)];
    if (!same) wrong += std::string(wrong.empty() ? "" : "; ") + "the board's own picture NOT kept";
    std::string note;
    const bool shot = shoot("bullets-screen-row-en-turned-on.png", note);
    const std::string line = "off in play, then Outline under the pause menu: the paused picture marked from the " +
                             std::to_string(paused_ahead_marks_.size()) +
                             " bullets two frames on, the board's own kept" + (shot ? "" : "; a picture NOT written") +
                             (wrong.empty() ? "" : " — " + wrong);
    w->row_notes += (w->row_notes.empty() ? "" : "; ") + line;
    if (!wrong.empty() || !shot) w->row_wrong += (w->row_wrong.empty() ? "" : "; ") + line;
    return true;
  });
  S_.push_back([this, w, step] {
    const bool ok = w->row_wrong.empty();
    step("bullets-screen-row-en", ok, "bullets-screen-row-en-outline.png",
         std::string(ok ? "" : "NOT ALL HELD — ") + "Settings > Display, the Enemy bullets row " + w->row_notes +
             "; the pictures: bullets-screen-row-en-*.png");
    step("bullets-screen-row-ja", ok, "bullets-screen-row-ja-outline.png",
         std::string(ok ? "" : "NOT ALL HELD — ") + "the same in Japanese (bullets-screen-row-ja-*.png)" +
             (ok ? "" : ": " + w->row_wrong));
    quit_ = true;
    return true;
  });
}

namespace {

[[maybe_unused]] const bool kGroupSteps =
    selftest_steps([](int p) { return p == kBulletsScreenPhase; }, &App::group_steps<BulletsScreenSteps>);

[[maybe_unused]] const bool kBulletsScreenGroup = selftest_group("bullets-screen", 368, [](SelftestRun &r) {
  // The boards on threads of their own while the start runs (their steps kept apart, then added).
  SelftestLog boards;
  boards.out = r.log.out;
  auto machines = std::async(std::launch::async, [&boards, &r] { machine_steps(boards, r.options); });
  if (!r.options.game) {
    for (const char *s : {"bullets-screen-play", "bullets-screen-row-en", "bullets-screen-row-ja"})
      r.log.steps.push_back({s, false, "", "no ROM set given"});
  } else {
    // The guide done, the art at hand, the marks set to Outline.
    const std::filesystem::path d = r.with_art_from(r.art, "selftest-bullets-screen");
    Settings s = r.guided;
    s.enemy_bullets = EnemyBullets::kOutline;
    save_settings(d, s);
    r.start(kBulletsScreenPhase, d, true);
  }
  machines.get();
  r.log.steps.insert(r.log.steps.end(), boards.steps.begin(), boards.steps.end());
});

}  // namespace

}  // namespace rg
