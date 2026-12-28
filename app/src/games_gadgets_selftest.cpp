// The self-test's starts for the gadgets of the three games (gadgets.cpp, kMemory), each from a factory-fresh EEPROM.
// What the gadgets say is held, board frame by board frame, against each game's own memory as this file reads it, against
// what the game then does, and against the game's own display on the board's picture.
//   32. rank-gauge-direction  Ibara: the rank gauge on the program's picture is measured in play before the shot is held,
//                             after it has been held, and after a life is lost: fuller, then emptier, each time as long as
//                             the rank the game holds makes it on the scale from the credit's easiest to the hardest.
//   33. blk-gadgets           Black Label, a credit continued to stage 1's boss and through it, then a second credit.
//                             In the first, a power item in the air is copied into a free slot and the ship sent to
//                             the two: two items taken in one frame, each counted.
//   34. pink-gadgets          Pink Sweets, the same; and real 1UPs taken with five ships in stock until it holds six, lives
//                             lost there and further down, the shield charged and let go, the ship flown at each speed.
//                             Three values an hour's play would reach are set in the game's memory
//                             (Machine::poke_work_ram), and its own code is watched from there: the ships in stock (five,
//                             and two after the losses at six), the hits counted toward a 1UP (enough), and stage 1's
//                             boss's health once it has been fought for a while (nearly none).
// 33 and 34 run where ROSEGARDEN_SELFTEST_ROMS holds the game's set.
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

#include "app.h"
#include "crc32.h"
#include "ink_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using namespace selftest;

constexpr uint64_t kCoinAfter = 10;       // the coin, frames after Play
constexpr uint64_t kBossGiveUp = 13000;   // frames after the coin: stage 1's boss is beaten well before
constexpr uint64_t kSecondFor = 1500;     // the second credit: frames after the coin
constexpr uint64_t kRankGiveUp = 4000;
constexpr uint64_t kPokeAt = 700, kCatchGiveUp = 4000;
constexpr uint32_t kShipsSet = 5;  // one 1UP short of six, which the game's display has no picture for

struct Mem {
  const std::vector<uint8_t> &ram;
  explicit Mem(const ibara::Machine &m) : ram(m.work_ram()) {}
  uint32_t u8(uint32_t a) const { return ram[a - ibara::Machine::kWorkRamBase]; }
  uint32_t u16(uint32_t a) const { return u8(a) << 8 | u8(a + 1); }
  uint32_t u32(uint32_t a) const { return u16(a) << 16 | u16(a + 2); }
};

// This file's own look at each game's enemies and frame counter (findings.md).
struct Eyes {
  uint32_t counter, slots, size, up, health, score;  // `across` is the long after `up`
  uint32_t boss_score;   // what stage 1's boss is worth in its slot
  uint32_t boss_points;  // and the least the score rises by at its end: the slot's number is not always paid whole
};
constexpr Eyes kBlk{0x0C2B039C, 0x0C286578, 0xB4, 0x24, 0x3C, 0x40, 100000, 1000};
constexpr Eyes kPink{0x0C4AE8B4, 0x0C416968, 0xCC, 0x2C, 0x44, 0x48, 100000, 10000};
constexpr uint32_t kSlotCount = 192;
// Pink Sweets: the ship's block, its item pool, and the hits toward the 1UP.
constexpr uint32_t kPinkShip = 0x0C49C5DC, kPinkItems = 0x0C5B68EC, kPinkItemSize = 0x6C, kPinkItemCount = 0x160;
constexpr uint32_t kPinkLives = kPinkShip + 0x27B, kPinkHits = 0x0C4A3AB6, kPinkHitsLess = 0x0C3AE102;
// Black Label's ship's block, its item pool, and the power items each shot level needs, a byte a level (findings.md).
constexpr uint32_t kBlkShip = 0x0C29D1D8, kBlkItems = 0x0C3BC7CC, kBlkItemSize = 0x60, kBlkItemCount = 0x140, kBlkPowerNeeds = 0x0C189BEC;
constexpr int kBlkTopPower = 6;
// The credit's scripted pair: from this many frames after the coin, the first power item in the air with the ship in
// play is copied into a free slot, the ship sent to the two, and both are taken in one frame.
constexpr uint64_t kPairFrom = 600, kPairGiveUp = 4000;

// A pixel of the board's picture as the player sees it upright, 240 x 320.
uint32_t upright(const std::vector<uint32_t> &s, int ux, int uy) {
  const int bx = ibara::Machine::kScreenWidth - 1 - uy, by = ux;
  return s[static_cast<size_t>(by) * ibara::Machine::kScreenWidth + static_cast<size_t>(bx)] & 0xFFFFFFu;
}

// Black Label's row of bomb pieces, as its display draws them: every 4 pixels, the foot of each in these two yellows;
// it starts 8 pixels further on for each whole bomb's icon before it, whose foot is these three. While the ship is
// near, the display is drawn faded and none of them match.
constexpr int kPieceY = 302, kPieceMost = 20;
int blk_pieces(const std::vector<uint32_t> &s, int from) {
  int n = 0;
  while (n < kPieceMost && upright(s, from + 1 + 4 * n, kPieceY) == 0xE8D850u && upright(s, from + 2 + 4 * n, kPieceY) == 0xC0B050u) ++n;
  return n;
}
bool blk_bomb(const std::vector<uint32_t> &s) {
  return upright(s, 1, 301) == 0xB88820u && upright(s, 2, 301) == 0xE0B030u && upright(s, 3, 301) == 0xF8E850u;
}

// Pink Sweets' ships in stock: icons 16 pixels apart at the top left. An icon's look is learned from the first of
// them: the pixels that stay the same while the scenery moves behind.
constexpr int kIconStep = 16, kIconY0 = 12, kIconRows = 12, kIconMost = 7;
// Nothing the game draws in play covers them (findings.md, "The self-test on a Mac"): fewer only while this test's own
// stock stands (Probe::shown_set) or the continue's countdown is still shown (the steady frames start again after it).
// And its shield's bar: 64 pixels from x 40, three rows of it that the fill shows in.
constexpr int kBarX = 40, kBarW = 64, kBarY = 311, kBarRows = 3;

struct Panel {
  bool read = false;
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  std::vector<InkBox> words;
  bool says(const std::string &region, const std::string &text) const {
    return std::any_of(words.begin(), words.end(),
                       [&](const InkBox &b) { return b.region == region && b.text == text; });
  }
  bool has(const std::string &text) const {
    return std::any_of(words.begin(), words.end(), [&](const InkBox &b) { return b.text == text; });
  }
};

// A count of checks that hold, with the first that did not.
struct Tally {
  int all = 0, wrong = 0;
  std::string first;
  void note(bool ok, uint64_t frame, const std::string &what) {
    ++all;
    if (ok) return;
    if (!wrong++) first = "frame " + std::to_string(frame) + ": " + what;
  }
  std::string said(const char *of) const {
    return std::to_string(all - wrong) + " of " + std::to_string(all) + " " + of + (wrong ? " (first WRONG, " + first + ")" : "");
  }
};

struct Probe {
  bool driving = false;
  int credit = 0;
  uint64_t play_from = 0, prev_frame = 0;
  bool have_prev = false;
  PlayReading prev, prev2;
  bool played = false;
  // rank-gauge-direction
  bool hold = false;
  int held = 0;  // frames the shot has been held in play
  bool lost = false;
  // The first credit.
  bool done = false;
  Tally counter, medals, lets, drops, upper, bombs, bomb_none, power, power_lost, rank_loss, charge, bar, icons, moves, ships, boss_health, boss_clock;
  std::string events, drop_note, ship_note, boss_note;
  int uses = 0, pickups = 0, faded = 0, most_pieces = 0, steady = 0;
  int power_up = 0, level_up = 0, power_twice = 0;
  // Black Label's scripted pair of power items: the slots, the frame they were made and the frame they went.
  int pair_from = -1, pair_to = -1;
  uint64_t pair_at = 0, pair_gone = 0;
  double rise_held = 0, rise_free = 0;
  int n_held = 0, n_free = 0;
  int still = 0, repeats = 0;
  bool have_crc = false, prev_advanced = true, prev_fresh = true;
  int want_kind = -1;  // the item a drop in this frame was shown as
  std::vector<int> places;      // Pink Sweets' items' places a frame ago,
  std::vector<uint8_t> slot_free;  // and which of their slots were free
  int drops_at_once = 0;
  uint32_t crc = 0, prev_counter = 0;
  // Pink Sweets' ship
  bool poked = false, caught = false;
  uint64_t poked_at = 0, caught_at = 0, set_at = 0;
  bool back_to_two = false;
  int extends = 0, losses = 0, losses_at_six = 0, six = 0, six_drawn_two = 0;
  std::string six_shot;
  std::vector<uint32_t> icon;
  std::vector<uint8_t> icon_same;
  int icon_seen = 0, shield_full = 0, shield_let_go = 0, shot_up = 0;
  // The ships in stock as the game's display had them when this test set another number, until the game's own code
  // changes the stock (-1: none set since).
  int shown_set = -1;
  Tally icons_set;
  std::map<int, int> icon_counts;
  std::vector<uint32_t> bar_full, bar_empty;
  int bar_faded = 0;
  uint32_t ship_state = 0, prev_x = 0;
  int prev_dir = 0;
  std::map<int, std::map<int, int>> speed_seen;  // by the speed shown: how far the ship went in a frame, 1/256 pixel
  // the boss
  uint64_t joined = 0, came = 0, ended = 0;
  int boss_falls = 0, boss_top = 0;
  bool boss_poked = false, beaten = false, end_right = false;
  uint32_t prev_elapsed = 0, prev_score = 0, end_score = 0;
  int prev_health = 0;
  // the pace
  struct Curve {
    std::map<uint32_t, uint32_t> at;
  };
  std::map<int, Curve> curve;  // the first credit's, by the stage counter
  bool curve_over = false;
  uint32_t curve_score = 0, stage_from = 0;
  int stage = 0;
  Tally pace;
  int pace_differs = 0;
  // pictures and the rest
  std::set<std::string> shots;
  bool pictures = true, words = true, page = true, wide = true;
  std::string words_note, page_note, wide_note;
};
Probe g;

bool ours(int phase) { return phase >= kRankGaugeSelftestPhase && phase <= kPinkGadgetsSelftestPhase; }

std::string num(double v, int digits = 2) {
  char b[48];
  std::snprintf(b, sizeof b, "%.*f", digits, v);
  return b;
}

// How far the rank's gauge is filled on the picture, in pixels and parts of one, along the line through its middle.
// `inner`: the room it has. The columns filled have the first one's colour; the last may be mixed with the ground.
double gauge_filled(const Panel &p, const SDL_FRect &in) {
  if (!p.read || in.w < 20) return -1;
  const int y = static_cast<int>(in.y + in.h * 0.5f), x0 = static_cast<int>(in.x), n = static_cast<int>(in.w);
  auto px = [&](int i) { return &p.rgb[(static_cast<size_t>(y) * p.w + x0 + i) * 3]; };
  auto apart = [](const uint8_t *a, const uint8_t *b) {
    return std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]);
  };
  int whole = 0;
  while (whole < n && apart(px(whole), px(0)) <= 6) ++whole;
  if (whole + 2 >= n || whole == 0) return whole;
  const double all = apart(px(0), px(whole + 2)), part = apart(px(whole), px(whole + 2));
  return whole + (all > 30 ? std::min(1.0, part / all) : 0.0);
}

struct Gauge {
  bool read = false;
  uint64_t frame = 0;
  uint32_t raw = 0, top = 0;
  double filled = 0, room = 0, wants = 0;
  bool right() const { return read && std::abs(filled - wants) <= 0.2; }
  std::string said() const {
    return num(filled) + " of " + num(room, 0) + " px at frame " + std::to_string(frame) + " (" + hex32(raw) + " of " + hex32(top) +
           (right() ? ")" : ", WRONG: that is " + num(wants) + " px)");
  }
};
Gauge gauges[3];

}  // namespace

void games_gadget_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int only) {
  std::error_code ec;
  struct Start {
    int phase;
    const char *step, *game, *data, *art;
  };
  const Start starts[] = {{kRankGaugeSelftestPhase, "rank-gauge-direction", "ibara", "selftest-rank-gauge", ""},
                          {kBlkGadgetsSelftestPhase, "blk-gadgets", "ibarablk", "selftest-blk-gadgets", "selftest-blk"},
                          {kPinkGadgetsSelftestPhase, "pink-gadgets", "pinkswts", "selftest-pink-gadgets", "selftest-pink"}};
  for (const Start &s : starts) {
    if (only && s.phase != only) continue;
    Options o = options;
    const bool ibara = s.phase == kRankGaugeSelftestPhase;
    if (!ibara) {
      const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
      const std::filesystem::path zip =
          roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(s.game)->mame_set) + ".zip") : std::filesystem::path();
      if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
        log.steps.push_back({s.step, true, "",
                             zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                                         : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms});
        continue;
      }
      o.game.reset();
      o.play = s.game;
      o.roms = {{s.game, zip}};
    }
    const std::filesystem::path d = options.data / s.data;
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(game_dir(d, s.game) / "cache", ec);
    const std::filesystem::path art = game_dir(ibara ? first : options.data / s.art, s.game) / "cache";
    if (std::filesystem::is_directory(art, ec))
      for (const auto &f : std::filesystem::directory_iterator(art, ec))
        std::filesystem::copy_file(f.path(), game_dir(d, s.game) / "cache" / f.path().filename(), ec);
    Settings set;
    set.first_run_done = true;
    save_settings(d, set);
    g = Probe{};
    for (Gauge &x : gauges) x = Gauge{};
    o.selftest_phase = s.phase;
    o.log = &log;
    o.data = d;
    const size_t before = log.steps.size();
    {
      App app(std::move(o));
      app.run();
    }
    bool seen = false;
    for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == s.step;
    if (!seen) log.steps.push_back({s.step, false, "", "its start ended before this step"});
  }
}

// Before each board frame: the presses.
void App::games_gadget_inputs() {
  if (!ours(opt_.selftest_phase) || !machine_ || !g.driving || mode_ != Mode::kGame || player_) return;
  // Not before the game takes a coin.
  if (g.play_from == 0) g.play_from = std::max<uint64_t>(machine_->frame(), game_->coin_ready_frame);
  const uint64_t f = machine_->frame() + 1, coin = g.play_from + kCoinAfter;
  using B = ibara::Button;
  constexpr B kUsed[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right};
  std::map<B, bool> down;
  const uint64_t t = f >= coin ? f - coin : 0;
  if (f < coin) {
    for (const B b : kUsed) input_.press(b, false);
    return;
  }
  const PlayReading &now = gadgets_.play();
  // On again after a game over: a coin and Start every 180 frames.
  const bool go_on = g.played && now.out && g.credit == 1;
  if (opt_.selftest_phase == kRankGaugeSelftestPhase) {
    for (const B b : {B::coin1, B::start1, B::p1_b1}) down[b] = t < 400 && long_play_held(b, t);
    down[B::p1_b1] = down[B::p1_b1] || g.hold;
  } else if (opt_.selftest_phase == kBlkGadgetsSelftestPhase || g.credit == 2) {
    for (const B b : kUsed) down[b] = g.credit == 2 ? long_play_held(b, t) : ach_play_held(b, t);
    if (opt_.selftest_phase == kBlkGadgetsSelftestPhase && g.credit == 1 && !g.pair_gone) {
      // Two power items taken in one frame: the first in the air is copied into a free slot (Machine::poke_work_ram),
      // where it is the same item in the same place, and the ship is sent to the two.
      const Mem ram(*machine_);
      const bool flying = ram.u8(kBlkShip) == 0xDC;
      auto live_power = [&](int i) {
        const uint32_t a = kBlkItems + static_cast<uint32_t>(i) * kBlkItemSize;
        return ram.u32(a) >> 28 == 0xD && ram.u32(a + 4) == 0;
      };
      if (g.pair_from < 0 && flying && t >= kPairFrom && t < kPairGiveUp) {
        int from = -1, to = -1;
        for (int i = 0; i < static_cast<int>(kBlkItemCount); ++i) {
          if (from < 0 && live_power(i)) from = i;
          if (to < 0 && ram.u32(kBlkItems + static_cast<uint32_t>(i) * kBlkItemSize) == 0) to = i;
        }
        if (from >= 0 && to >= 0) {
          const uint32_t a = kBlkItems + static_cast<uint32_t>(from) * kBlkItemSize, b = kBlkItems + static_cast<uint32_t>(to) * kBlkItemSize;
          for (uint32_t k = 0; k < kBlkItemSize; ++k) machine_->poke_work_ram(b + k, static_cast<uint8_t>(ram.u8(a + k)));
          g.pair_from = from;
          g.pair_to = to;
          g.pair_at = f;
        }
      }
      if (g.pair_from >= 0) {
        if (!live_power(g.pair_from) || !live_power(g.pair_to)) {
          g.pair_gone = f;
        } else if (flying) {
          const uint32_t a = kBlkItems + static_cast<uint32_t>(g.pair_from) * kBlkItemSize;
          const int up = static_cast<int16_t>(ram.u16(a + 0x28)) - static_cast<int16_t>(ram.u16(kBlkShip + 0x10));
          const int across = static_cast<int16_t>(ram.u16(a + 0x2C)) - static_cast<int16_t>(ram.u16(kBlkShip + 0x14));
          down[B::p1_up] = up > 3;
          down[B::p1_down] = up < -3;
          down[B::p1_right] = across > 3;
          down[B::p1_left] = across < -3;
        }
      }
    }
  } else {
    for (const B b : kUsed) down[b] = ach_play_held(b, t);
    if (t >= 400) {
      const Mem ram(*machine_);
      const uint64_t c = t % 720;
      if (g.poked && !g.caught) {
        // The 1UP in the air: the ship to it, its shot let go.
        for (uint32_t i = 0; i < kPinkItemCount; ++i) {
          const uint32_t a = kPinkItems + i * kPinkItemSize;
          if ((ram.u32(a) & 0xC0800000u) != 0xC0800000u || ram.u32(a + 4) != 3) continue;
          const int up = static_cast<int32_t>(ram.u32(a + 0x2C) - ram.u32(kPinkShip + 0x18)) >> 16;
          const int across = static_cast<int32_t>(ram.u32(a + 0x30) - ram.u32(kPinkShip + 0x1C)) >> 16;
          down[B::p1_up] = up > 3;
          down[B::p1_down] = up < -3;
          down[B::p1_right] = across > 3;
          down[B::p1_left] = across < -3;
          down[B::p1_b2] = false;
        }
      } else if (c >= 460 && c < 720) {
        // The shot let go long enough for a whole charge, the stick to one side and the other; then the shot.
        for (const B b : kUsed) down[b] = false;
        down[B::p1_left] = c >= 480 && c < 500;
        down[B::p1_right] = c >= 510 && c < 530;
        down[B::p1_b1] = c >= 700;
      } else if (c % 90 >= 60) {
        // The shot and button 2 pressed together: the next speed; then to one side and the other.
        const uint64_t k = c % 90;
        for (const B b : kUsed) down[b] = false;
        down[B::p1_b1] = down[B::p1_b2] = k >= 64 && k < 68;
        down[B::p1_left] = k >= 70 && k < 78;
        down[B::p1_right] = k >= 80 && k < 88;
      }
    }
  }
  if (go_on) {
    down[B::coin1] = down[B::coin1] || (f % 180 >= 51 && f % 180 < 55);
    down[B::start1] = down[B::start1] || (f % 180 >= 57 && f % 180 < 59);
  }
  for (const B b : kUsed) input_.press(b, down[b]);
}

// After each board frame, once the gadgets have read it.
void App::games_gadget_after_frame() {
  if (!ours(opt_.selftest_phase) || !machine_ || !g.driving || player_ || g.play_from == 0) return;
  using B = ibara::Button;
  const uint64_t frame = machine_->frame();
  const PlayReading now = gadgets_.play();
  const bool next = g.have_prev && frame == g.prev_frame + 1;
  const bool fire = !(gadgets_.ports()[1] & 0x10);
  const bool pink = opt_.selftest_phase == kPinkGadgetsSelftestPhase;
  const Mem ram(*machine_);
  g.played = g.played || now.in_play;
  auto remember = [&] {
    g.prev2 = std::move(g.prev);
    g.prev = now;
    g.have_prev = true;
    g.prev_frame = frame;
  };
  if (opt_.selftest_phase == kRankGaugeSelftestPhase) {
    if (next && g.prev.in_play && now.lives < g.prev.lives) g.lost = true;
    if (g.hold && fire && now.in_play && !g.lost) ++g.held;
    remember();
    return;
  }
  const Eyes &eyes = pink ? kPink : kBlk;
  const uint32_t counter = ram.u32(eyes.counter);

  // --- The score pace: the second credit against the first at the same frame of the stage, as noted here.
  if (now.stage_counter >= 2 && now.in_play) {
    if (now.stage_counter != g.stage) {
      g.stage = now.stage_counter;
      g.stage_from = counter;
    }
    const uint32_t at = counter - g.stage_from;
    if (g.credit == 1 && !g.curve_over) {
      g.curve[g.stage].at[at] = now.score;
      g.curve_score = now.score;
    } else if (g.credit == 2) {
      const auto &one = g.curve[g.stage].at;
      const auto after = one.upper_bound(at);
      const uint32_t best = after == one.begin() ? 0 : std::prev(after)->second;
      const int64_t want = static_cast<int64_t>(now.score) - best;
      const ScorePace &p = gadgets_.pace();
      g.pace_differs += want != 0;
      g.pace.note(p.compares() && p.difference() == want, frame,
                  (p.compares() ? std::to_string(p.difference()) : std::string("nothing")) + " shown, " + std::to_string(want) + " wanted");
    }
  }
  if (g.played && now.out) g.curve_over = true;
  if (g.credit != 1) {
    remember();
    return;
  }

  // --- The speed meter: the counter stands still in each frame the board draws the picture before again, or in the one
  // before it, and in no other. Loading between scenes stands still behind a picture that moves, so only play counts.
  {
    const std::vector<uint32_t> &s = machine_->screen();
    const uint32_t crc = ibara::crc32(0, s.data(), s.size() * 4);
    const bool advanced = counter != g.prev_counter, fresh = crc != g.crc;
    if (next && g.have_crc && now.in_play && g.prev.in_play && g.prev2.in_play && now.stage_counter >= 2) {
      g.still += !advanced;
      g.repeats += !fresh;
      g.counter.note(fresh ? g.prev_advanced || !g.prev_fresh : !advanced || !g.prev_advanced, frame,
                     fresh ? "the counter stood a frame before, no drawing repeated" : "a drawing repeated, the counter did not stand");
    }
    g.have_crc = true;
    g.crc = crc;
    g.prev_advanced = advanced;
    g.prev_fresh = fresh;
  }

  if (next && g.prev.in_play && now.in_play && now.stage_counter >= 2) {
    const PlayReading &p = g.prev;
    const bool lost = now.lives < p.lives;
    const std::string at = "frame " + std::to_string(frame) + ": ";
    // Which kinds left the air in this frame, and which came.
    std::multiset<int> left, came;
    int left_medal = -1;
    std::vector<int> places(now.items_out.size(), 0);
    for (size_t i = 0; pink && i < places.size(); ++i)
      places[i] = static_cast<int16_t>(ram.u16(kPinkItems + static_cast<uint32_t>(i) * kPinkItemSize + 0x2C)) * 1024 +
                  static_cast<int16_t>(ram.u16(kPinkItems + static_cast<uint32_t>(i) * kPinkItemSize + 0x30));
    for (size_t i = 0; i < now.items_out.size(); ++i) {
      // The same kind in the same slot is another item when it is somewhere else.
      const bool other = g.places.size() == places.size() && (std::abs(places[i] / 1024 - g.places[i] / 1024) > 12 ||
                                                              std::abs(places[i] % 1024 - g.places[i] % 1024) > 12);
      if (now.items_out[i] == p.items_out[i] && !(other && now.items_out[i] >= 0)) continue;
      if (p.items_out[i] >= 0) left.insert(p.items_out[i]);
      if (p.items_out[i] == 3) left_medal = p.items_sub[i];
      if (now.items_out[i] >= 0) came.insert(now.items_out[i]);
    }
    // --- Items: the order moved on, or a 1UP came for the hits: what came is what was shown next.
    const bool extend_came = pink && came.count(6);
    if ((now.drop_place != p.drop_place || extend_came) && !p.next_codes.empty()) {
      // A 1UP shown comes from a carrier in the upper half alone; one lower drops the one shown after it.
      const GadgetDrop want = gadget_drop(p.next_codes[p.extend_next && !extend_came ? 1 : 0], p.medal_step);
      if (p.extend_next)
        for (size_t i = 0; i < now.items_out.size(); ++i) {
          if (now.items_out[i] < 0 || p.items_out[i] >= 0) continue;
          const int up = static_cast<int16_t>(ram.u16(kPinkItems + static_cast<uint32_t>(i) * kPinkItemSize + 0x2C));
          g.upper.note(std::abs(up - 0xA0) <= 4 || (up > 0xA0) == (now.items_out[i] == 6), frame,
                       std::string(gadget_item_name(now.items_out[i])) + " from " + std::to_string(up) + " up");
        }
      g.want_kind = want.kind;
      if (g.drop_note.size() < 400) g.drop_note += std::string(g.drop_note.empty() ? "" : " ") + gadget_item_name(want.kind);
    }
    g.places = std::move(places);
    if (g.want_kind >= 0) {
      std::string others;
      for (const int k : came) others += std::string(" ") + gadget_item_name(k);
      // One the ship stands on is taken in the frame it comes: a free slot has a taken item's word (5) at once, and what
      // it was cannot be read.
      bool at_once = false;
      for (size_t i = 0; pink && i < g.slot_free.size(); ++i) {
        const uint32_t a = kPinkItems + static_cast<uint32_t>(i) * kPinkItemSize;
        at_once = at_once || (g.slot_free[i] && ram.u32(a) == 0xC0000000u && ram.u32(a + 4) == 5);
      }
      if (at_once && came.empty())
        ++g.drops_at_once;
      else
        g.drops.note(came.count(g.want_kind) > 0, frame, std::string("shown next ") + gadget_item_name(g.want_kind) + ", came" + (others.empty() ? " nothing" : others));
      g.want_kind = -1;
    }
    g.slot_free.assign(pink ? now.items_out.size() : 0, 0);
    for (size_t i = 0; i < g.slot_free.size(); ++i) g.slot_free[i] = ram.u32(kPinkItems + static_cast<uint32_t>(i) * kPinkItemSize) == 0;
    if (!pink) {
      // --- Medals.
      if (now.medal_step > p.medal_step)
        g.medals.note(left_medal == p.medal_step && now.medal_step == p.medal_step + 1 && now.medal_value > p.medal_value &&
                          now.score >= p.score + p.medal_value,
                      frame, "step " + std::to_string(p.medal_step) + " to " + std::to_string(now.medal_step) + " not as a medal taken");
      if (now.medal_step < p.medal_step)
        g.lets.note(now.medal_step == 0 && left.count(3) && now.medals_out == 0, frame,
                    "the chain went back with no medal let fall");
      // --- Shot power: an item of it taken adds one toward the next level, or makes it; a life lost takes a level.
      const int have = p.power * 100 + p.power_count, has = now.power * 100 + now.power_count;
      if (lost) {
        g.power_lost.note(now.power == std::max(0, p.power - 1) && now.power_count == 0, frame,
                          "a life lost at level " + std::to_string(p.power) + ", then level " + std::to_string(now.power));
      } else if (has != have) {
        // Each item taken in the frame counts, as the game takes them one after another: a power item adds one toward
        // the next level, or makes it when the level's count (the game's table) is full; a level item makes it. With
        // both kinds at once either order is the game's.
        const int items = static_cast<int>(left.count(0)), levels = static_cast<int>(left.count(4));
        auto take = [&](bool levels_first) {
          int level = p.power, count = p.power_count;
          auto power = [&] {
            if (level >= kBlkTopPower) return;
            if (count + 1 >= static_cast<int>(ram.u8(kBlkPowerNeeds + static_cast<uint32_t>(level))))
              ++level, count = 0;
            else
              ++count;
          };
          auto whole = [&] {
            if (level < kBlkTopPower) ++level, count = 0;
          };
          for (int k = 0; k < (levels_first ? levels : 0); ++k) whole();
          for (int k = 0; k < items; ++k) power();
          for (int k = 0; k < (levels_first ? 0 : levels); ++k) whole();
          return level * 100 + count;
        };
        g.power.note(items + levels > 0 && (has == take(true) || (items && levels && has == take(false))), frame,
                     "level " + std::to_string(p.power) + " and " + std::to_string(p.power_count) + " of " + std::to_string(p.power_need) +
                         " to level " + std::to_string(now.power) + " and " + std::to_string(now.power_count) + " with " +
                         std::to_string(items) + " power and " + std::to_string(levels) + " level items taken");
        g.level_up += now.power > p.power;
        g.power_up += now.power == p.power;
        g.power_twice += items + levels >= 2;
        g.events += at + "power " + std::to_string(now.power) + "+" + std::to_string(now.power_count) +
                    (items + levels >= 2 ? " (" + std::to_string(items + levels) + " items at once)" : "") + "; ";
      }
      // --- Bombs, against the game's display.
      if (now.pieces > p.pieces) ++g.pickups;
      if (!lost && (now.bombs < p.bombs || now.pieces < p.pieces) && now.bombs <= p.bombs) ++g.uses;
      g.steady = now.pieces == p.pieces && now.bombs == p.bombs ? g.steady + 1 : 0;
      if (g.steady >= 30 && now.pieces <= kPieceMost) {
        const std::vector<uint32_t> &s = machine_->screen();
        const bool whole = blk_bomb(s);
        const int row = blk_pieces(s, 8 * now.bombs);
        if (now.bombs == 0) g.bomb_none.note(!whole, frame, "a whole bomb drawn, none held");
        if (now.bombs + now.pieces > 0 && !whole && row == 0) {
          ++g.faded;
        } else if (now.bombs + now.pieces > 0) {
          g.bombs.note(row == now.pieces && whole == (now.bombs > 0), frame,
                       std::string(whole ? "a bomb and " : "") + std::to_string(row) + " pieces drawn, " + std::to_string(now.bombs) + " and " +
                           std::to_string(now.pieces) + " held");
          g.most_pieces = std::max(g.most_pieces, row);
        }
      }
    } else {
      // --- Rank: it creeps up in every frame, and falls as a life is lost.
      const double rise = static_cast<double>(p.rank_raw) - now.rank_raw;
      const bool back = ram.u8(kPinkShip) == 0xCE && g.ship_state == 0xA0;  // the ship comes back after a loss
      if (back)
        g.rank_loss.note(rise < 0 && rank_fill(now.rank_raw, now.rank_top) < rank_fill(p.rank_raw, p.rank_top), frame,
                         "a life lost, the rank " + hex32(p.rank_raw) + " to " + hex32(now.rank_raw));
      else if (rise >= 0 && rise < 0x400) {
        (fire ? g.rise_held : g.rise_free) += rise;
        ++(fire ? g.n_held : g.n_free);
      }
      // --- Ships: one more exactly as a 1UP is taken; one less as the ship comes back after a loss, but for six, which
      // stay six.
      const int d = now.lives - p.lives;
      if ((d || back) && frame != g.set_at + 1) {
        const bool taken = d == 1 && left.count(6), endless = back && d == 0 && now.lives == 6, less = back && d == -1 && p.lives < 6;
        g.ships.note(taken || endless || less, frame, std::to_string(p.lives) + " to " + std::to_string(now.lives));
        g.extends += taken;
        g.losses += less;
        g.losses_at_six += endless;
        g.ship_note += at + std::to_string(p.lives) + " to " + std::to_string(now.lives) + (taken ? " (a 1UP taken)" : " (a life lost)") + "; ";
        if (taken && now.lives == 6) {
          g.caught = true;
          g.caught_at = frame;
        }
        if (d) g.shown_set = -1;  // the game's own change: its display shows the stock again
      }
      auto set = [&](uint32_t ships, bool hits) {
        g.set_at = frame;
        if (ships && ships != now.lives && g.shown_set < 0) g.shown_set = now.lives;
        if (ships) machine_->poke_work_ram(kPinkLives, static_cast<uint8_t>(ships));
        if (hits) machine_->poke_work_ram(kPinkHits, 0x0B), machine_->poke_work_ram(kPinkHits + 1, 0);
      };
      if (g.poked && !g.caught && d > 0) set(kShipsSet, true);  // short of six: again
      if (g.losses_at_six == 2 && !g.back_to_two && !back) {
        g.back_to_two = true;
        set(2, false);
      }
      const std::vector<uint32_t> &s = machine_->screen();
      g.steady = d == 0 ? g.steady + 1 : 0;
      if (g.steady == 90 && now.lives == 6 && g.six_shot.empty()) {
        std::string unused;
        g.six_shot = "pink-gadgets-overflow.png";
        g.pictures = g.pictures && shoot(g.six_shot, unused);
      }
      auto cell = [&](int k) {
        std::vector<uint32_t> v;
        for (int y = 0; y < kIconRows; ++y)
          for (int x = 0; x < kIconStep; ++x) v.push_back(upright(s, kIconStep * k + x, kIconY0 + y));
        return v;
      };
      if (g.steady >= 60 && now.lives >= 1 && g.icon_seen < 200) {
        const std::vector<uint32_t> v = cell(0);
        if (g.icon.empty()) {
          g.icon = v;
          g.icon_same.assign(v.size(), 1);
        }
        for (size_t i = 0; i < v.size(); ++i) g.icon_same[i] = g.icon_same[i] && v[i] == g.icon[i];
        ++g.icon_seen;
      } else if (g.steady >= 60 && g.icon_seen >= 200) {
        int n = 0;
        for (; n < kIconMost; ++n) {
          const std::vector<uint32_t> v = cell(n);
          int all = 0, same = 0;
          for (size_t i = 0; i < v.size(); ++i)
            if (g.icon_same[i]) ++all, same += v[i] == g.icon[i];
          if (all < 30 || same * 10 < all * 9) break;
        }
        // The game has a picture for up to five; for six it draws two.
        auto drawn_for = [](int ships) { return ships == 6 ? 2 : ships; };
        if (g.shown_set >= 0) {
          // The stock this test set in memory: the display keeps the count it had until the game's own code changes it.
          g.icons_set.note(n == drawn_for(g.shown_set), frame,
                           std::to_string(n) + " icons drawn, " + std::to_string(now.lives) + " set and " + std::to_string(g.shown_set) +
                               " before the set");
        } else if (now.lives == 6) {
          ++g.six;
          g.six_drawn_two += n == 2;
        } else {
          g.icons.note(n == now.lives, frame, std::to_string(n) + " icons drawn, " + std::to_string(now.lives) + " held");
          ++g.icon_counts[now.lives];
        }
      }
      // --- Shield: it grows by one a frame once the shot has been let go a while (20 frames from the start of a short
      // press), and is gone as the shot is pressed.
      const uint32_t moved = counter - g.prev_counter;
      g.shot_up = fire ? 0 : g.shot_up + 1;
      if (ram.u8(kPinkShip) == 0xCE && g.ship_state == 0xCE && p.charge != now.charge && moved == 1) {
        const bool grew = now.charge == p.charge + 1 && g.shot_up >= 16, gone = now.charge == 0 && g.shot_up <= 2;
        g.charge.note(grew || gone || now.charge == kFullCharge, frame,
                      "the charge " + std::to_string(p.charge) + " to " + std::to_string(now.charge) + " with the shot up for " + std::to_string(g.shot_up));
        g.shield_full += now.charge == kFullCharge && p.charge == kFullCharge - 1;
        g.shield_let_go += gone && p.charge == kFullCharge;
      }
      // Its bar on the game's own display: as many pixels as half the charge. Its look when full and when empty is
      // learned; where the two are the same the bar's frame lies over it.
      std::vector<uint32_t> bar;
      for (int y = 0; y < kBarRows; ++y)
        for (int x = 0; x < kBarW; ++x) bar.push_back(upright(s, kBarX + x, kBarY + y));
      if (g.bar_full.empty() && now.charge == kFullCharge - 2 && p.charge == kFullCharge - 3) g.bar_full = bar;
      if (g.bar_empty.empty() && now.charge == 0 && g.steady > 60 && fire) g.bar_empty = bar;
      if (!g.bar_full.empty() && !g.bar_empty.empty() && now.charge >= 8 && now.charge < kFullCharge - 4 && now.charge == p.charge + 1) {
        int frame_px = 0, frame_same = 0, lit = 0;
        bool run = true;
        for (int x = 0; x < kBarW; ++x) {
          int fill = 0, same = 0;
          for (int y = 0; y < kBarRows; ++y) {
            const size_t i = static_cast<size_t>(y) * kBarW + x;
            if (g.bar_full[i] == g.bar_empty[i])
              ++frame_px, frame_same += bar[i] == g.bar_full[i];
            else
              ++fill, same += bar[i] == g.bar_full[i];
          }
          if (fill && same < fill) run = false;
          if (run) lit = x + 1;
        }
        if (frame_same * 10 < frame_px * 8)
          ++g.bar_faded;
        else
          g.bar.note(std::abs(lit - now.charge / 2) <= 3, frame, std::to_string(lit) + " px drawn, " + std::to_string(now.charge) + " held");
      }
      // --- Speed: how far the ship goes in a frame with the stick to one side.
      auto held = [&](B b) { return machine_->button(b); };
      const uint32_t x = ram.u32(kPinkShip + 0x1C);
      const int col = static_cast<int>(x >> 16);
      const int dir = held(B::p1_up) || held(B::p1_down) ? 0 : held(B::p1_left) && !held(B::p1_right) ? -1 : held(B::p1_right) && !held(B::p1_left) ? 1 : 0;
      if (dir && dir == g.prev_dir && moved == 1 && ram.u8(kPinkShip) == 0xCE && col > 410 && col < 614 && now.ship_speed == p.ship_speed)
        ++g.speed_seen[now.ship_speed][std::abs(static_cast<int32_t>(x - g.prev_x)) >> 8];
      g.prev_x = x;
      g.prev_dir = dir;
      if (!g.poked && frame >= g.play_from + kCoinAfter + kPokeAt && ram.u8(kPinkShip) == 0xCE && ram.u16(kPinkHitsLess) < 0x100) {
        g.poked = true;
        g.poked_at = frame;
        set(kShipsSet, true);
      }
    }
  } else {
    // Out of play (a game over, the continue's countdown, between stages): the game's display is something else, and
    // in the frames after a continue it still shows the countdown over the stock. Nothing counts as steady across it.
    g.steady = 0;
    if (g.have_prev && now.lives != g.prev.lives && frame != g.set_at + 1) g.shown_set = -1;  // the game's own change
  }

  // --- The boss of stage 1, worth 100,000: from the frame it joins the fight to its end.
  {
    using State = BossWatch::State;
    const BossWatch &b = gadgets_.boss();
    if (!g.joined && now.stage_counter == 2)
      for (uint32_t i = 0; i < kSlotCount; ++i) {
        const uint32_t a = eyes.slots + i * eyes.size;
        const uint32_t up = ram.u16(a + eyes.up), across = ram.u16(a + eyes.up + 4);
        if ((ram.u32(a) & 0x80004100u) == 0x80000100u && ram.u32(a + eyes.score) == eyes.boss_score && up < 320 && across >= 392 && across < 632)
          g.joined = frame;
      }
    const bool here = b.state() == State::kHere && b.core().score == eyes.boss_score;
    if (!g.came && here) {
      g.came = frame;
      g.boss_top = b.core().health;
      g.boss_note = "joined the fight at frame " + std::to_string(g.joined) + ", shown from " + std::to_string(frame) + " with health " + std::to_string(b.core().health);
    }
    if (g.came && !g.ended) {
      const uint32_t slot = eyes.slots + static_cast<uint32_t>(b.core().slot) * eyes.size;
      const int word = static_cast<int16_t>(ram.u16(slot + eyes.health));
      if (here) {
        g.boss_health.note(word == b.core().health, frame, std::to_string(b.core().health) + " shown, " + std::to_string(word) + " held");
        if (next && frame > g.came) {
          const uint32_t went = b.elapsed() - g.prev_elapsed;
          g.boss_clock.note(went == (counter != g.prev_counter ? 1u : 0u), frame, "it moved " + std::to_string(went));
          g.boss_falls += b.core().health < g.prev_health;
        }
        if (!g.boss_poked && pink && b.elapsed() >= 900) {
          g.boss_poked = true;
          machine_->poke_work_ram(slot + eyes.health, 0);
          machine_->poke_work_ram(slot + eyes.health + 1, 2);
        }
      } else {
        g.ended = frame;
        g.beaten = b.state() == State::kBeaten;
        g.end_score = g.prev_score;
        g.boss_note += std::string(g.beaten ? ", beaten" : ", NOT beaten") + " at " + std::to_string(frame) + " after " + std::to_string(b.elapsed()) +
                       " of the game's frames";
      }
      g.prev_health = b.core().health;
      g.prev_elapsed = b.elapsed();
    }
    // The game pays for it as it goes to pieces.
    if (g.beaten && !g.end_right && now.score > g.prev_score) {
      if (now.score >= g.end_score + eyes.boss_points) {
        g.end_right = b.core().health == 0;
        g.boss_note += ", the score " + std::to_string(g.end_score) + " to " + std::to_string(now.score) + " by frame " + std::to_string(frame);
      }
    }
  }
  if (pink) g.ship_state = ram.u8(kPinkShip);
  g.prev_score = now.score;
  g.prev_counter = counter;
  remember();
}

void App::add_games_gadget_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want || st_->stage_frames > 120) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  auto fast = [&](bool on) {
    S_.push_back([this, on] {
      const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
      push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), on);
      return true;
    });
  };
  auto look = [this] {
    Panel p;
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    p.words = std::move(log.boxes);
    log.boxes.clear();
    p.read = read_canvas(p.rgb, p.w, p.h);
    present();
    return p;
  };
  auto save = [this](const Panel &p, const std::string &file) {
    const bool ok = p.read && write_png(st_->out / file, p.rgb, p.w, p.h);
    g.pictures = g.pictures && ok;
    g.shots.insert(file);
  };
  auto play = [&](int credit) {
    S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
    select_entry(0);  // Play
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this, credit] {
      if (mode_ != Mode::kGame) return false;
      g.credit = credit;
      g.play_from = 0;
      g.have_prev = g.have_crc = g.played = false;
      g.stage = 0;
      g.driving = true;
      return true;
    });
  };
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(30));

  if (opt_.selftest_phase == kRankGaugeSelftestPhase) {
    auto measure = [this, look](int k) {
      const Panel p = look();
      const PlayReading &now = gadgets_.play();
      Gauge &m = gauges[k];
      const SDL_FRect r = gadgets_.rank_gauge();
      m = {p.read, machine_->frame(), now.rank_raw, now.rank_top, gauge_filled(p, r), r.w, r.w * static_cast<double>(rank_fill(now.rank_raw, now.rank_top))};
      return p;
    };
    auto late = [this] { return g.play_from && machine_->frame() > g.play_from + kCoinAfter + kRankGiveUp; };
    play(1);
    S_.push_back([this, late] { return (g.play_from && machine_->frame() >= g.play_from + kCoinAfter + 420 && gadgets_.play().in_play) || late(); });
    S_.push_back([this, measure, save] {
      save(measure(0), "rank-gauge-before.png");
      g.hold = true;
      return true;
    });
    // While the shot is held: measured each second, so the last stands as the life is lost.
    S_.push_back([this, measure, late] {
      if (!g.lost && machine_->frame() % 60 == 0 && machine_->frame() != gauges[1].frame) measure(1);
      return g.lost || late();
    });
    S_.push_back(wait(30));
    S_.push_back([this, measure, save, step] {
      save(measure(2), "rank-gauge-direction.png");
      const Gauge &a = gauges[0], &b = gauges[1], &c = gauges[2];
      const bool up = a.read && b.read && g.held >= 300 && b.filled > a.filled + 0.05, down = g.lost && c.read && c.filled < b.filled - 1;
      step("rank-gauge-direction", up && down && a.right() && b.right() && c.right() && a.top == c.top && g.pictures, "rank-gauge-direction.png",
           "a credit of Ibara: the gauge on the picture filled " + a.said() + " before the shot was held, " + b.said() + " after " +
               std::to_string(g.held) + " frames of it held (" + (up ? "fuller" : "NOT fuller") + "), and " + c.said() + " once a life was " +
               (g.lost ? "lost" : "NOT lost") + " (" + (down ? "emptier" : "NOT emptier") + "); empty is the easiest a credit begins with, full the hardest, 0");
      g.driving = false;
      quit_ = true;
      return true;
    });
    return;
  }

  // --- 33 and 34 ---
  const bool pink = opt_.selftest_phase == kPinkGadgetsSelftestPhase;
  const std::string name = pink ? "pink-gadgets" : "blk-gadgets";
  auto late = [this] { return g.play_from && machine_->frame() > g.play_from + kCoinAfter + kBossGiveUp; };
  // Both layouts in play, and what the panels write against what the game holds.
  auto pictures = [this, look, save, pink](const std::string &file) {
    const Settings keep = settings_;
    for (const GadgetLayout lay : {GadgetLayout::kFull, GadgetLayout::kCompact}) {
      settings_.gadget_layout = lay;
      const Panel p = look();
      save(p, lay == GadgetLayout::kFull ? file + ".png" : file + "-compact.png");
      const PlayReading &now = gadgets_.play();
      std::string missing;
      auto want = [&](const char *region, const std::string &text) {
        if (!p.says(region, text)) missing += std::string(missing.empty() ? "" : ", ") + region + " \"" + text + "\"";
      };
      if (now.in_play) {
        if (pink) {
          want("the ships gadget", std::to_string(now.lives));
          if (now.lives == 6) want("the ships gadget", "ENDLESS");
          want("the shield gadget", now.charge >= kFullCharge ? "READY" : std::to_string(now.charge * 100 / kFullCharge) + "%");
          want("the rank gadget", std::to_string(static_cast<int>(rank_fill(now.rank_raw, now.rank_top) * 100)) + "%");
        } else {
          want("the shot power gadget", "LV " + std::to_string(now.power));
          want("the medal gadget", std::to_string(now.medal_value));
          want("the bomb gadget", std::to_string(now.pieces) + "/40");
        }
        want("the item gadget", gadget_item_name(gadget_drop(now.next_codes[0], now.medal_step).kind));
      }
      const GadgetPlan &plan = gadgets_.last_plan();
      const bool set = pink ? plan.rank.w > 0 && plan.lives.w > 0 && plan.shield.w > 0 && plan.items.w > 0 && plan.boss.w > 0 && plan.pace.w > 0 &&
                                  plan.medal.w <= 0 && plan.bombs.w <= 0 && plan.power.w <= 0
                            : plan.power.w > 0 && plan.medal.w > 0 && plan.items.w > 0 && plan.bombs.w > 0 && plan.boss.w > 0 && plan.pace.w > 0 &&
                                  plan.rank.w <= 0 && plan.lives.w <= 0 && plan.shield.w <= 0;
      if (!set) missing += std::string(missing.empty() ? "" : ", ") + "the game's own set of panels";
      if (!missing.empty() || !now.in_play) {
        g.words = false;
        g.words_note += file + ": NOT drawn: " + (now.in_play ? missing : "no credit in play") + "; ";
      }
    }
    settings_ = keep;
  };
  play(1);
  fast(true);
  if (pink) {
    S_.push_back([this, late] { return (g.caught && machine_->frame() >= g.caught_at + 40) || late(); });
    S_.push_back([pictures] {
      pictures("pink-gadgets-six-ships");
      return true;
    });
  }
  S_.push_back([this, late] {
    const BossWatch &b = gadgets_.boss();
    return (g.came && b.state() == BossWatch::State::kHere && b.elapsed() >= 420 && gadgets_.play().in_play) || g.ended || late();
  });
  S_.push_back([pictures, name] {
    pictures(name);
    return true;
  });
  S_.push_back([this, late] { return (g.ended && machine_->frame() >= g.ended + (g.end_right ? 60 : 600)) || late(); });
  fast(false);
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(6));
  select_entry(6);  // Quit to menu
  S_.push_back([this] {
    g.driving = false;
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
  S_.push_back(wait(20));
  play(2);
  fast(true);
  S_.push_back([this] { return g.play_from && machine_->frame() >= g.play_from + kCoinAfter + kSecondFor; });
  fast(false);
  S_.push_back(wait(4));
  // The panels at their widest, Full and Compact: every word inside its panel and clear of every other, all placed.
  S_.push_back([this, look, save, name, pink] {
    const Settings keep = settings_;
    const PlayReading real = gadgets_.play();
    PlayReading w = real;
    w.in_play = true;
    w.power = 5, w.power_count = 5, w.power_need = 6;
    w.medal_step = 18, w.medal_value = 10000, w.medals_out = 12;
    w.bombs = 4, w.pieces = 39;
    w.lives = 6, w.hits = 0, w.extend_next = pink;
    w.charge = 127, w.ship_speed = 3;
    w.rank_raw = 0x10, w.rank_top = 0xE00000;
    w.drop_place = 24;
    w.next_codes = pink ? std::vector<uint8_t>{6, 1, 3, 0, 3, 0} : std::vector<uint8_t>{3, 13, 4, 0, 3, 0};
    std::vector<BossWatch::Part> parts;
    for (int i = 0; i < 14; ++i) parts.push_back({i, 1, 0x2d, 10000, 25 - i, 25});
    gadgets_.boss().show_for_test(BossWatch::State::kHere, {20, 1, 0x2d, 100000, 500, 500}, parts, 999 * 60 + 59);
    gadgets_.pace().show_for_test(-88888888, 88888888);
    for (const GadgetLayout lay : {GadgetLayout::kFull, GadgetLayout::kCompact}) {
      settings_.gadget_layout = lay;
      gadgets_.show_for_test(w);
      const Panel p = look();
      const bool full = lay == GadgetLayout::kFull;
      save(p, name + (full ? "-widest.png" : "-widest-compact.png"));
      const GadgetPlan plan = gadgets_.last_plan();
      int words = 0, bad = 0, placed = 0;
      std::string first;
      for (const SDL_FRect &r : plan.boxes()) placed += r.w > 0 && r.y + r.h <= static_cast<float>(p.h);
      for (size_t i = 0; i < p.words.size(); ++i) {
        const InkBox &a = p.words[i];
        if (a.region.size() < 7 || a.region.compare(a.region.size() - 7, 7, " gadget") != 0) continue;
        ++words;
        const SDL_FRect &r = a.region_rect;
        if (a.ink.x < r.x - 1 || a.ink.y < r.y - 1 || a.ink.x + a.ink.w > r.x + r.w + 1 || a.ink.y + a.ink.h > r.y + r.h + 1) {
          if (!bad++) first = "\"" + a.text + "\" outside " + a.region;
        }
        for (size_t j = i + 1; j < p.words.size(); ++j) {
          const InkBox &o = p.words[j];
          if (o.region != a.region) continue;
          const float ox = std::min(a.ink.x + a.ink.w, o.ink.x + o.ink.w) - std::max(a.ink.x, o.ink.x);
          const float oy = std::min(a.ink.y + a.ink.h, o.ink.y + o.ink.h) - std::max(a.ink.y, o.ink.y);
          if (ox > 0.5f && oy > 0.5f && !bad++) first = "\"" + a.text + "\" over \"" + o.text + "\" in " + a.region;
        }
      }
      const bool ok = plan.layout == lay && !plan.crowded && placed == 8 && words >= 20 && !bad;
      g.wide = g.wide && ok;
      g.wide_note += std::string(full ? "Full" : "Compact") + ": " + std::to_string(placed) + " panels, " + std::to_string(words) + " words, " +
                     std::to_string(bad) + " outside or overlapping" + (first.empty() ? "" : " (" + first + ")") + "; ";
    }
    gadgets_.show_for_test(real);
    settings_ = keep;
    return true;
  });
  // The Gadgets page has a row for each gadget the game has, and none for another.
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(6));
  select_entry(4);  // Settings
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(6));
  S_.push_back([this] {
    if (ui_->page() != Page::kSettings) return st_->stage_frames > 200;
    if (ui_->tab() == 5) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, SDL_SCANCODE_E, true);
      push_key(window_, SDL_SCANCODE_E, false);
    }
    return false;
  });
  S_.push_back([this] {
    ui_->set_more(true);  // the rows behind the page's last
    return true;
  });
  S_.push_back(wait(48));
  S_.push_back([this, look, save, name, pink] {
    const Panel p = look();
    save(p, name + "-page.png");
    std::string bad;
    auto row = [&](S s, bool has) {
      if (p.has(tr(s)) != has) bad += std::string(bad.empty() ? "" : ", ") + tr(s) + (has ? " missing" : " shown");
    };
    row(S::kGadgetRank, pink);
    row(S::kGadgetPower, !pink);
    row(S::kGadgetMedal, !pink);
    row(S::kGadgetLives, pink);
    row(S::kGadgetItems, true);
    row(S::kGadgetBombs, !pink);
    row(S::kGadgetShield, pink);
    row(S::kGadgetBoss, true);
    row(S::kGadgetPace, true);
    g.page = ui_->page() == Page::kSettings && ui_->tab() == 5 && bad.empty();
    g.page_note = g.page ? "the Gadgets page has the rows of this game's gadgets alone" : "the Gadgets page is NOT right: " + bad;
    return true;
  });
  S_.push_back([this, step, name, pink] {
    const bool boss = g.joined && g.came == g.joined && g.boss_health.all > 300 && !g.boss_health.wrong && !g.boss_clock.wrong && g.boss_falls >= 10 && g.end_right;
    const bool pace = g.pace.all > 500 && !g.pace.wrong && g.pace_differs > 100;
    const bool drops = g.drops.all >= 4 && !g.drops.wrong && g.drops_at_once * 4 <= g.drops.all;
    const bool meter = g.counter.all > 3000 && !g.counter.wrong && g.repeats > 0;
    bool own = false;
    std::string note;
    if (pink) {
      // Each speed's step across against the ship's own: its table's share of it.
      std::string speeds;
      auto usual = [](const std::map<int, int> &m) {
        int best = 0, n = 0;
        for (const auto &[d, k] : m)
          if (k > n) best = d, n = k;
        return std::pair{best, n};
      };
      const double base = usual(g.speed_seen[1]).first;
      bool speed_ok = base > 0;
      const double share[4] = {0.75, 1, 1.5, 2};
      for (int k = 0; k < 4; ++k) {
        const auto [d, n] = usual(g.speed_seen[k]);
        speed_ok = speed_ok && n >= 5 && std::abs(d - base * share[k]) <= 2;
        speeds += (k ? ", " : "") + num(d / 256.0) + " px at " + num(share[k] * 100, 0) + "% (" + std::to_string(n) + " frames)";
      }
      const double held = g.n_held ? g.rise_held / g.n_held : 0, free = g.n_free ? g.rise_free / g.n_free : 0;
      const bool rank = held > 0 && free > 0 && g.rank_loss.all >= 2 && !g.rank_loss.wrong;
      // As many icons as ships, in every frame looked at; and while a stock this test set stands, the count from before
      // it, which is what the display shows for hundreds of frames after the credit's first poke.
      const bool icons = g.icons.all > 1000 && !g.icons.wrong && g.icon_counts.size() >= 3 && g.icon_counts[5] > 100 && g.icons_set.all > 100 &&
                         !g.icons_set.wrong;
      const bool ships = g.caught && g.extends >= 1 && g.losses >= 3 && g.losses_at_six >= 1 && !g.ships.wrong && icons && g.six > 60 && g.six_drawn_two * 10 >= g.six * 9;
      const bool shield = g.shield_full >= 1 && g.shield_let_go >= 1 && !g.charge.wrong && g.charge.all > 200 && g.bar.all > 100 && !g.bar.wrong;
      own = rank && ships && shield && speed_ok && g.upper.all >= 2 && !g.upper.wrong;
      std::string counts;
      for (const auto &[n, k] : g.icon_counts) counts += (counts.empty() ? "" : ", ") + std::to_string(n) + " in " + std::to_string(k);
      note = "SHIPS: five set at frame " + std::to_string(g.poked_at) + " with the hits for a 1UP; " + g.ship_note + g.ships.said("changes") +
             " right; with six in stock the game drew two icons in " + std::to_string(g.six_drawn_two) + " of " + std::to_string(g.six) +
             " frames, otherwise as many as the gadget says in " + g.icons.said("frames") + " (" + counts +
             "), and while a number this test set stood, as many as it had before in " +
             g.icons_set.said("frames") + "; with the hits there, " + g.upper.said("drops") + " a 1UP from the upper half alone; RANK: it rose " + num(held, 1) +
             " a frame with the shot held and " + num(free, 1) + " without, and fell at " + g.rank_loss.said("lives lost") + "; SHIELD: " +
             g.charge.said("changes") + " as the shot was let go or pressed, full " + std::to_string(g.shield_full) + " times and let go whole " +
             std::to_string(g.shield_let_go) + ", its bar on the game's display as long in " + g.bar.said("frames") + " (" + std::to_string(g.bar_faded) +
             " with the display faded); SPEED: " + speeds + (speed_ok ? "" : " NOT as the table says") + "; ";
    } else {
      const bool power = g.power.all >= 3 && !g.power.wrong && g.level_up >= 1 && g.power_up >= 1 && g.power_lost.all >= 2 && !g.power_lost.wrong &&
                         g.pair_gone && g.power_twice >= 1;
      const bool medal = g.medals.all >= 1 && !g.medals.wrong && g.lets.all >= 1 && !g.lets.wrong;
      const bool bombs = g.uses >= 2 && g.pickups >= 5 && g.bombs.all > 500 && !g.bombs.wrong && g.bomb_none.all > 200 && !g.bomb_none.wrong && g.most_pieces >= 5;
      own = power && medal && bombs;
      note = "SHOT POWER: " + g.power.said("changes") + " as items were taken (" + g.events + "), " +
             (g.pair_at ? "a power item copied at frame " + std::to_string(g.pair_at) + " (slot " + std::to_string(g.pair_from) + " to " +
                              std::to_string(g.pair_to) + ") and the two " + (g.pair_gone ? "gone at " + std::to_string(g.pair_gone) : "NOT gone")
                        : std::string("NO power item to copy")) +
             (g.power_twice ? ", " : ", NO two items taken in one frame, ") + g.power_lost.said("lives lost") +
             " took a level; MEDAL: " + g.medals.said("steps up") + " as one was taken, " + g.lets.said("ends of the chain") +
             " as the last was let fall; BOMBS: " + std::to_string(g.pickups) + " pickups and " + std::to_string(g.uses) +
             " uses, as the game's display shows them in " + g.bombs.said("frames") + " (up to " + std::to_string(g.most_pieces) + " pieces, " +
             std::to_string(g.faded) + " with the display faded), no bomb drawn in " + g.bomb_none.said("frames without one") + "; ";
    }
    note += "NEXT DROP: " + g.drops.said("drops") + " as shown before (" + g.drop_note + (g.drops_at_once ? "; " + std::to_string(g.drops_at_once) + " more taken in the frame it came" : std::string()) + "); BOSS: " + g.boss_note + ", its health the game's in " +
            g.boss_health.said("frames") + ", down " + std::to_string(g.boss_falls) + " times" + (g.boss_poked ? " (set to 2 after 900 frames)" : "") +
            ", its clock with the game's frames in " + g.boss_clock.said("frames") + "; SCORE PACE: the second credit's difference from the first as noted here in " +
            g.pace.said("frames") + "; SPEED METER: the counter against the drawings in " + g.counter.said("frames") + ", " + std::to_string(g.still) + " still and " +
            std::to_string(g.repeats) + " repeated; " + (g.words ? "the panels write what the game holds; " : g.words_note) + "at their widest: " + g.wide_note + g.page_note;
    step(name, own && boss && pace && drops && meter && g.words && g.wide && g.page && g.pictures, name + ".png", note);
    g.driving = false;
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct GamesGadgetSteps;
}  // namespace

template <>
void App::group_steps<GamesGadgetSteps>() {
  add_games_gadget_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kRankGaugeSelftestPhase && p <= kPinkGadgetsSelftestPhase; },
    &App::group_steps<GamesGadgetSteps>);
[[maybe_unused]] const bool kRankGaugeGroup = selftest_group("rank-gauge", 150, [](SelftestRun &r) {
  games_gadget_selftests(r.log, r.options, r.art, kRankGaugeSelftestPhase);
});
[[maybe_unused]] const bool kBlkGadgetsGroup = selftest_group("blk-gadgets", 160, [](SelftestRun &r) {
  games_gadget_selftests(r.log, r.options, r.art, kBlkGadgetsSelftestPhase);
});
[[maybe_unused]] const bool kPinkGadgetsGroup = selftest_group("pink-gadgets", 170, [](SelftestRun &r) {
  games_gadget_selftests(r.log, r.options, r.art, kPinkGadgetsSelftestPhase);
});

}  // namespace

}  // namespace rg
