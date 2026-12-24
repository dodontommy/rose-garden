// The enemy bullets' self-test (bullets.h; findings.md, "Enemy bullets"), the group `bullets`: no start of the program,
// the machine alone, as the program runs it, the three games side by side (a thread each; Ibara's set is the
// self-test's, Black Label's and Pink Sweets' zips are looked for in ROSEGARDEN_SELFTEST_ROMS). Each game is offered
// (bullet_layout); these stretches hold the finder and the marks to what they do today.
//
// Each game plays from power-on the achievements' credit (ach_play_held; the coin at 1500, as the scenarios'), put on
// again after a game over by a coin and Start every 180 frames, as bullet-survey's credits were; from frame kFrom to its
// stretch's end every enemy bullet the game's memory holds is held against the draws taken for it (BulletTally):
// - `bullets-ibara`, `bullets-blk`, `bullets-pink`: the bar. Bullets were there to find (kEnough at least, the most on
//   one screen noted); none the player's collision takes, on the screen and drawn, without its draw (MISSED); none on
//   the screen unmarked (held back, or missed) in any list after its first BulletPairing::kHoldMost (from when its slot
//   was given out or it could first hit); and no more lists with a
//   draw wrongly marked (one whose source in video RAM is not a bullet's picture) than the stretch's count today
//   (Stretch::most_wrong; over the whole 60,000-frame credit, measured by hand, fewer than 2 in 1000: findings.md). The
//   picture: the list with the most bullets, as the board showed it and with the marks; a list with a bullet missed gets
//   its own. At the stretch's end the finder forgets (as a state loaded): no marks shown then nor over the next two
//   pictures.
// - `bullets-marks`: for each game, the marks over a finished picture with many bullets: each look (outline 1 and 2
//   pixels, tint, box) changes the picture, and only round the bullets' boxes, the outlines never on a bullet's own
//   pixels; the board's video RAM is the same after (its CRC); and the cost of a frame's marks with 500 bullets (the
//   screen's bullets copied about; the fastest of 20, the machine being busy with the other games; the 2-pixel
//   outline, not offered, noted only), and the finder's own cost a frame on average (its most noted), are within
//   kMarksBudgetUs. The picture: a row a game, the board's
//   picture, then each look.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "bullets.h"
#include "bullets_tally.h"
#include "crc32.h"
#include "machine_engine.h"
#include "png.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

constexpr uint64_t kCoinAt = 1500;  // the scenarios' coin
constexpr uint64_t kFrom = 2000;    // the first frame watched
constexpr uint64_t kEnough = 3000;  // bullets on the screen, summed over the lists, at least
constexpr double kMarksBudgetUs = 2000;  // a frame's marks with 500 bullets, and the finder's frame, at most
constexpr int kW = ibara::Machine::kScreenWidth, kH = ibara::Machine::kScreenHeight;

struct Stretch {
  const char *mame_set;
  const char *step;
  uint64_t to;          // the last frame
  uint64_t marks_from;  // the marks' test: the first shown picture from here with kMarksMin bullets
  uint64_t most_wrong;  // lists with a draw wrongly marked, at most: the count measured (findings.md)
};
constexpr Stretch kStretches[] = {
    {"ibara", "bullets-ibara", 10000, 8000, 4},
    {"ibarablk", "bullets-blk", 10000, 8000, 4},
    {"pinkswts", "bullets-pink", 11000, 9100, 3},
};
constexpr size_t kMarksMin = 16;

struct MarksResult {
  bool done = false;
  uint64_t frame = 0;
  size_t bullets = 0;
  std::string problem;
  size_t over_checked = 0;  // the bullets' own pixels the outlines were checked to leave alone
  double us[4] = {};  // outline 1, outline 2, tint, box: a frame's marks with 500 bullets
  std::vector<uint32_t> panels[5];  // the picture, then each look with the screen's own bullets
};

struct GameRun {
  const GameDesc *game = nullptr;
  const Stretch *stretch = nullptr;
  std::string problem;
  BulletTally tally;
  std::vector<uint32_t> most_plain, most_marked;
  uint64_t most_frame = 0;
  std::vector<std::pair<uint64_t, std::vector<uint32_t>>> missed_shots;
  uint64_t to = 0;               // the last frame: the stretch's, or ROSEGARDEN_BULLETS_TO's
  std::vector<uint64_t> asked;   // ROSEGARDEN_BULLETS_SHOOT's frames
  std::vector<std::pair<uint64_t, std::vector<uint32_t>>> asked_shots;  // each: as shown, then marked
  double finder_mean_us = 0, finder_max_us = 0;
  double seconds = 0;
  MarksResult marks;
  std::string forget_note, forget_problem;
};

const BulletLook kLooks[4] = {
    {BulletMarkStyle::kOutline, 0xffffff, 1, 0},
    {BulletMarkStyle::kOutline, 0x40ff40, 2, 0},
    {BulletMarkStyle::kTint, 0x00e0ff, 1, 170},
    {BulletMarkStyle::kBox, 0xffff00, 1, 0},
};

// The marks' test on the picture the board shows now.
void test_marks(const ibara::Machine &m, const std::vector<BulletMark> &shown, MarksResult &out) {
  out.done = true;
  out.frame = m.frame();
  out.bullets = shown.size();
  const std::vector<uint32_t> base = m.screen();
  const std::vector<uint32_t> &vram = m.video_ram();
  const uint32_t vram_before = ibara::crc32(0, vram.data(), vram.size() * sizeof(uint32_t));
  std::vector<uint8_t> scratch;
  out.panels[0] = base;
  // 500 bullets: the screen's own, copied about it.
  std::vector<BulletMark> many;
  for (size_t i = 0; many.size() < 500 && !shown.empty(); ++i) {
    BulletMark mk = shown[i % shown.size()];
    const int k = static_cast<int>(i / shown.size());
    mk.x = static_cast<int16_t>(mk.x + (k * 37) % 120 - 60);
    mk.y = static_cast<int16_t>(mk.y + (k * 53) % 90 - 45);
    many.push_back(mk);
  }
  for (int s = 0; s < 4; ++s) {
    const BulletLook &look = kLooks[s];
    // Each look over the screen's bullets: something changes, and nothing away from their boxes.
    std::vector<uint32_t> pic = base;
    draw_bullet_marks(pic, vram, shown, look, scratch);
    std::vector<uint8_t> near(static_cast<size_t>(kW) * kH, 0);
    std::vector<uint8_t> shape(static_cast<size_t>(kW) * kH, 0);  // every bullet's opaque pixels
    for (const BulletMark &mk : shown) {
      if (!mk.drawn) continue;
      for (int j = 0; j < mk.h; ++j)
        for (int i = 0; i < mk.w; ++i) {
          const int x = mk.x + i, y = mk.y + j;
          if (x < 0 || x >= kW || y < 0 || y >= kH) continue;
          const int sy = (mk.src_y + (mk.flip_y ? mk.h - 1 - j : j)) & (ibara::Cv1kBlitter::kVramHeight - 1);
          const int sx = (mk.src_x + (mk.flip_x ? mk.w - 1 - i : i)) & (ibara::Cv1kBlitter::kVramWidth - 1);
          if (vram[static_cast<size_t>(sy) * ibara::Cv1kBlitter::kVramWidth + sx] & 0x20000000u)
            shape[static_cast<size_t>(y) * kW + x] = 1;
        }
    }
    const int pad = look.width + 1;
    for (const BulletMark &mk : shown)
      for (int y = std::max(0, mk.y - pad); y < std::min(kH, mk.y + mk.h + pad); ++y)
        for (int x = std::max(0, mk.x - pad); x < std::min(kW, mk.x + mk.w + pad); ++x)
          near[static_cast<size_t>(y) * kW + x] = 1;
    size_t changed = 0, away = 0, over = 0;
    for (size_t i = 0; i < pic.size(); ++i)
      if ((pic[i] & 0xffffff) != (base[i] & 0xffffff)) {
        ++changed;
        away += !near[i];
        over += shape[i];
      }
    const char *names[4] = {"the 1-pixel outline", "the 2-pixel outline", "the tint", "the box"};
    if (changed == 0) out.problem += std::string(out.problem.empty() ? "" : "; ") + names[s] + " changed nothing";
    if (away) {
      out.problem += std::string(out.problem.empty() ? "" : "; ") + names[s] + " changed " + std::to_string(away) +
                     " pixels away from the bullets";
    }
    if (look.style == BulletMarkStyle::kOutline && over) {
      out.problem += std::string(out.problem.empty() ? "" : "; ") + names[s] + " painted " + std::to_string(over) +
                     " pixels of the bullets themselves";
    }
    if (look.style == BulletMarkStyle::kOutline) out.over_checked += shape.size() - static_cast<size_t>(
                                                                         std::count(shape.begin(), shape.end(), 0));
    out.panels[1 + s] = std::move(pic);
    // Its cost with 500: the fastest of 20 (the others' share of a machine busy with other work is not the marks').
    constexpr int kReps = 20;
    double fastest = 1e9;
    for (int r = 0; r < kReps; ++r) {
      std::vector<uint32_t> copy = base;
      const auto t = std::chrono::steady_clock::now();
      draw_bullet_marks(copy, vram, many, look, scratch);
      fastest = std::min(fastest, std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
    }
    out.us[s] = fastest * 1e6;
  }
  if (ibara::crc32(0, vram.data(), vram.size() * sizeof(uint32_t)) != vram_before)
    out.problem += std::string(out.problem.empty() ? "" : "; ") + "the video RAM changed";
}

void run_game(GameRun &g, const std::filesystem::path &set) {
  RomSetResult r = read_rom_set(set, g.game);
  if (!r.problems.empty()) {
    g.problem = "its set could not be read: " + describe(r.problems);
    return;
  }
  const ibara::Game *machine_game = ibara::find_game(g.game->mame_set);
  // The layout the program offers (Settings > Display, Enemy bullets).
  const BulletLayout *layout = bullet_layout(g.game->mame_set);
  if (!machine_game || !layout) {
    g.problem = "the machine or the bullets do not know it";
    return;
  }
  std::unique_ptr<ibara::Machine> m;
  try {
    ibara::Roms roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]),
                                               std::move(r.files.data[2]), r.files.data[3], *machine_game);
    const ibara::RtcTime clock = {2026, 12, 18, 6, 12, 0, 0};  // the self-test's, so a run repeats
    m = std::make_unique<ibara::Machine>(std::move(roms), clock);
  } catch (const ibara::RomError &e) {
    g.problem = e.what();
    return;
  }
  m->set_cpu_timing(ibara::Machine::CpuTiming::cache);
  ibara::recomp::use_recompiler(*m);
  BulletFinder finder(*layout);
  g.tally.pictures_each = 2;
  g.tally.asked = g.asked;
  std::vector<uint32_t> plain;
  g.tally.picture = [&g, &plain](uint64_t frame, const std::string &what, const std::vector<uint32_t> &pic) {
    if (what == "plain") {
      plain = pic;  // the "most" and "asked" pictures come right after their plain one
    } else if (what == "most") {
      g.most_plain = plain;
      g.most_marked = pic;
      g.most_frame = frame;
    } else {
      if (what.find("missed") != std::string::npos) g.missed_shots.emplace_back(frame, pic);
      if (what.find("asked") != std::string::npos) {
        g.asked_shots.emplace_back(frame, plain);
        g.asked_shots.emplace_back(frame, pic);
      }
    }
  };
  const auto started = std::chrono::steady_clock::now();
  double finder_s = 0;
  uint64_t watched = 0;
  while (m->frame() < g.to) {
    const uint64_t f = m->frame() + 1;
    for (size_t b = 0; b < static_cast<size_t>(ibara::Button::count); ++b) {
      const auto button = static_cast<ibara::Button>(b);
      bool down = f >= kCoinAt && ach_play_held(button, f - kCoinAt);
      // On again after a game over: a coin and Start every 180 frames.
      if (f >= kCoinAt + 3000) {
        if (button == ibara::Button::coin1) down = down || (f % 180 >= 51 && f % 180 < 55);
        if (button == ibara::Button::start1) down = down || (f % 180 >= 57 && f % 180 < 59);
      }
      m->set_button(button, down);
    }
    const bool watching = f >= kFrom;
    if (watching) finder.begin_frame();
    m->set_draw_log(watching ? &finder.log() : nullptr);
    m->run_frame();
    if (!watching) continue;
    const auto t = std::chrono::steady_clock::now();
    finder.end_frame(*m);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
    finder_s += s;
    g.finder_max_us = std::max(g.finder_max_us, s * 1e6);
    ++watched;
    g.tally.add(*m, finder);
    if (!g.marks.done && f >= g.stretch->marks_from && finder.shown().size() >= kMarksMin)
      test_marks(*m, finder.shown(), g.marks);
  }
  if (!g.marks.done && !finder.shown().empty()) test_marks(*m, finder.shown(), g.marks);
  // A state loaded (forget()): the bullets kept for each buffer are the play's before, shown neither now nor over the
  // next two pictures (the list after forget() goes unpaired, the board shows the other buffer first); the third list's
  // pairing marks again.
  {
    const size_t before = finder.shown().size();
    finder.forget();
    std::string wrong;
    if (!finder.shown().empty()) wrong = "shown() kept " + std::to_string(finder.shown().size()) + " marks";
    size_t after = 0;
    for (int k = 1; k <= 8; ++k) {
      finder.begin_frame();
      m->run_frame();
      finder.end_frame(*m);
      if (k <= 2 && !finder.shown().empty() && wrong.empty())
        wrong = std::to_string(finder.shown().size()) + " marks shown " + std::to_string(k) + " frames after";
      after = std::max(after, finder.shown().size());
    }
    g.forget_note = "forget() at frame " + std::to_string(g.to) + " with " + std::to_string(before) +
                    " marks shown: none shown then and over the next two pictures, " + std::to_string(after) +
                    " at most over the six after";
    if (!wrong.empty()) g.forget_problem = "after forget(), " + wrong;
  }
  m->set_draw_log(nullptr);
  g.tally.finish();
  g.finder_mean_us = watched ? finder_s * 1e6 / static_cast<double>(watched) : 0;
  g.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
}

// Pictures side by side, upright.
std::vector<uint32_t> sheet_of(const std::vector<const std::vector<uint32_t> *> &pics, int &w_out) {
  constexpr int kGap = 8, kUw = kH, kUh = kW;
  const int n = static_cast<int>(pics.size());
  w_out = n * kUw + (n - 1) * kGap;
  std::vector<uint32_t> sheet(static_cast<size_t>(w_out) * kUh, 0x101018);
  for (int i = 0; i < n; ++i) {
    if (pics[i]->size() != static_cast<size_t>(kW) * kH) continue;
    const std::vector<uint32_t> up = upright(*pics[i], 1);
    for (int y = 0; y < kUh; ++y)
      std::copy_n(up.begin() + static_cast<std::ptrdiff_t>(y) * kUw, kUw,
                  sheet.begin() + static_cast<std::ptrdiff_t>(y) * w_out + i * (kUw + kGap));
  }
  return sheet;
}

std::string fixed1(double v) {
  char s[32];
  std::snprintf(s, sizeof s, "%.1f", v);
  return s;
}

}  // namespace

static void bullets_selftests(SelftestLog &log, const Options &options) {
  if (!options.game) {
    for (const Stretch &s : kStretches) log.steps.push_back({s.step, false, "", "no ROM set given"});
    log.steps.push_back({"bullets-marks", false, "", "no ROM set given"});
    return;
  }
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  // For research (findings.md, "Enemy bullets"): the stretches played on to another last frame, and frames pictured
  // whatever they show (OUT/<step>-asked-<frame>.png: as shown, and marked).
  const char *to_env = SDL_getenv("ROSEGARDEN_BULLETS_TO");
  const uint64_t to = to_env && *to_env ? std::strtoull(to_env, nullptr, 10) : 0;
  std::vector<uint64_t> shoot;
  if (const char *e = SDL_getenv("ROSEGARDEN_BULLETS_SHOOT"))
    for (const char *c = e; *c;) {
      char *end = nullptr;
      const uint64_t f = std::strtoull(c, &end, 10);
      if (end == c) break;
      shoot.push_back(f);
      c = *end ? end + 1 : end;
    }
  std::vector<std::unique_ptr<GameRun>> runs;
  std::vector<std::filesystem::path> sets;
  std::vector<const Stretch *> absent;
  std::error_code ec;
  for (const Stretch &s : kStretches) {
    const GameDesc *game = nullptr;
    for (const GameDesc &g : games())
      if (std::string(g.mame_set) == s.mame_set) game = &g;
    const bool given = game == &default_game();
    const std::filesystem::path set = !game ? std::filesystem::path()
                                      : given ? *options.game
                                      : roms && *roms ? path_from_utf8(roms) / (std::string(s.mame_set) + ".zip")
                                                      : std::filesystem::path();
    if (set.empty() || (!given && !std::filesystem::is_regular_file(set, ec))) {
      absent.push_back(&s);
      continue;
    }
    auto r = std::make_unique<GameRun>();
    r->game = game;
    r->stretch = &s;
    r->to = to ? to : s.to;
    r->asked = shoot;
    runs.push_back(std::move(r));
    sets.push_back(set);
  }
  {
    std::vector<std::future<void>> all;
    for (size_t i = 0; i < runs.size(); ++i)
      all.push_back(std::async(std::launch::async, run_game, std::ref(*runs[i]), sets[i]));
    for (auto &f : all) f.get();
  }
  for (const Stretch *s : absent)
    log.steps.push_back({s->step, false, "", std::string("its set is not at hand (ROSEGARDEN_SELFTEST_ROMS)")});

  for (const auto &gp : runs) {
    const GameRun &g = *gp;
    SelftestLog::Step step{g.stretch->step, false, "", ""};
    if (!g.problem.empty()) {
      step.note = g.problem;
      log.steps.push_back(step);
      continue;
    }
    const BulletTally &t = g.tally;
    std::string wrong;
    if (t.bullets < kEnough)
      wrong += "only " + std::to_string(t.bullets) + " bullets on the screen (" + std::to_string(kEnough) + " asked)";
    if (t.missed)
      wrong += std::string(wrong.empty() ? "" : "; ") + std::to_string(t.missed) + " MISSED in " +
               std::to_string(t.lists_missed) + " lists";
    if (t.held_long)
      wrong += std::string(wrong.empty() ? "" : "; ") + std::to_string(t.held_long) + " times a bullet UNMARKED past " +
               "its first " + std::to_string(BulletPairing::kHoldMost) + " lists";
    if (t.lists_wrong > g.stretch->most_wrong)
      wrong += std::string(wrong.empty() ? "" : "; ") + "a draw wrongly marked in " + std::to_string(t.lists_wrong) +
               " lists of " + std::to_string(t.lists) + " (" + std::to_string(g.stretch->most_wrong) + " at most)";
    if (t.unknown) wrong += std::string(wrong.empty() ? "" : "; ") + std::to_string(t.unknown) + " pairs unchecked";
    if (!g.forget_problem.empty()) wrong += std::string(wrong.empty() ? "" : "; ") + g.forget_problem;
    step.ok = wrong.empty();
    std::string note = std::string(g.game->title_en) + ", frames " + std::to_string(kFrom) + " to " +
                       std::to_string(g.to) + ": " + t.summary();
    if (!t.wrong_frames.empty()) {
      note += "; wrongly taken at";
      for (size_t i = 0; i < t.wrong_frames.size() && i < 8; ++i) note += " " + std::to_string(t.wrong_frames[i]);
    }
    note += "; the finder " + fixed1(g.finder_mean_us) + " us a frame (the most " + fixed1(g.finder_max_us) + "), " +
            fixed1(g.seconds) + " s; " + g.forget_note;
    if (!wrong.empty() && !t.wrong_notes.empty()) {
      note += "; " + std::to_string(t.edge_wrong) + " of the wrongly taken of bullets past an edge; the first:";
      for (size_t i = 0; i < t.wrong_notes.size() && i < 12; ++i) note += (i ? ", " : " ") + t.wrong_notes[i];
    }
    step.note = wrong.empty() ? note : wrong + " — " + note;
    const std::string base = std::string(g.stretch->step);
    if (!g.most_marked.empty()) {
      int w = 0;
      const std::vector<uint32_t> sheet = sheet_of({&g.most_plain, &g.most_marked}, w);
      if (ibara::write_png(log.out / (base + ".png"), sheet, w, kW)) {
        step.shot = base + ".png";
        step.note += "; the picture: frame " + std::to_string(g.most_frame) + " as shown, and marked";
      }
    }
    for (size_t i = 0; i + 1 < g.asked_shots.size(); i += 2) {
      int w = 0;
      const std::vector<uint32_t> sheet = sheet_of({&g.asked_shots[i].second, &g.asked_shots[i + 1].second}, w);
      ibara::write_png(log.out / (base + "-asked-" + std::to_string(g.asked_shots[i].first) + ".png"), sheet, w, kW);
    }
    if (!wrong.empty() && !t.wrong_notes.empty()) {
      // Every draw wrongly taken (the first 256), a line each, for a person to look at.
      std::string all;
      for (const std::string &line : t.wrong_notes) all += line + "\n";
      all += "\nthe marked pairs by the draw's attribute:\n";  // BulletTally::pages
      for (const std::string &line : t.pages) all += line + "\n";
      std::ofstream(log.out / (base + "-wrong.txt"), std::ios::binary) << all;
    }
    if (!t.unmarked_notes.empty()) {
      // Each bullet unmarked past its first kHoldMost lists (the first 200), a line each.
      std::string all;
      for (const std::string &line : t.unmarked_notes) all += line + "\n";
      std::ofstream(log.out / (base + "-unmarked.txt"), std::ios::binary) << all;
    }
    for (const auto &[frame, pic] : g.missed_shots) {
      const std::vector<uint32_t> up = upright(pic, 2);
      ibara::write_png(log.out / (base + "-missed-" + std::to_string(frame) + ".png"), up, 2 * kH, 2 * kW);
    }
    log.steps.push_back(step);
  }

  // Each game's marks, judged alike; the picture: a row of each.
  SelftestLog::Step marks{"bullets-marks", false, "", ""};
  std::string wrong, note;
  std::vector<uint32_t> sheet;
  int sheet_w = 0, sheet_h = 0, judged = 0;
  for (const auto &gp : runs) {
    const GameRun &g = *gp;
    if (!g.problem.empty()) continue;
    const std::string title = g.game->title_en;
    const MarksResult &mr = g.marks;
    if (!mr.done) {
      wrong += std::string(wrong.empty() ? "" : "; ") + title + ": no picture with bullets to mark";
      continue;
    }
    ++judged;
    if (!mr.problem.empty()) wrong += std::string(wrong.empty() ? "" : "; ") + title + ": " + mr.problem;
    // The 2-pixel outline is not offered (bullet_look): its cost is noted, not held to the budget.
    const double worst = std::max({mr.us[0], mr.us[2], mr.us[3], g.finder_mean_us});
    if (worst > kMarksBudgetUs)
      wrong += std::string(wrong.empty() ? "" : "; ") + title + ": over the budget of " + fixed1(kMarksBudgetUs) +
               " us";
    note += std::string(note.empty() ? "" : "; ") + title + ", frame " + std::to_string(mr.frame) + " with " +
            std::to_string(mr.bullets) + " bullets: the looks change the picture round the bullets only, the " +
            "outlines none of the bullets' own " + std::to_string(mr.over_checked) + " pixels, the video RAM the " +
            "same after; a frame's marks with 500 bullets: outline " + fixed1(mr.us[0]) + " us, 2-pixel outline " +
            fixed1(mr.us[1]) + " us, tint " + fixed1(mr.us[2]) + " us, box " + fixed1(mr.us[3]) + " us; the finder " +
            fixed1(g.finder_mean_us) + " us a frame, the most " + fixed1(g.finder_max_us) + " us";
    int w = 0;
    const std::vector<uint32_t> row =
        sheet_of({&mr.panels[0], &mr.panels[1], &mr.panels[2], &mr.panels[3], &mr.panels[4]}, w);
    constexpr int kRowGap = 8;
    if (sheet.empty()) {
      sheet_w = w;
    } else {
      sheet.resize(sheet.size() + static_cast<size_t>(kRowGap) * sheet_w, 0x101018);
      sheet_h += kRowGap;
    }
    if (w == sheet_w) {
      sheet.insert(sheet.end(), row.begin(), row.end());
      sheet_h += kW;
    }
  }
  if (judged == 0 && wrong.empty()) wrong = "no game showed bullets to mark";
  marks.ok = wrong.empty() && judged > 0;
  marks.note = wrong.empty() ? note : wrong + " — " + note;
  if (!sheet.empty() && ibara::write_png(log.out / "bullets-marks.png", sheet, sheet_w, sheet_h)) {
    marks.shot = "bullets-marks.png";
    marks.note += "; the picture: a row a game, as shown, outline, 2-pixel outline, tint, box";
  }
  log.steps.push_back(marks);
}

namespace {

[[maybe_unused]] const bool kBulletsGroup = selftest_group("bullets", 365, [](SelftestRun &r) {
  bullets_selftests(r.log, r.options);
});

}  // namespace

}  // namespace rg
