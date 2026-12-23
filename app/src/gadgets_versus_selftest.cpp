// The self-test's starts for the boss and score pace gadgets (gadgets_versus.cpp), each from a factory-fresh EEPROM
// with the art at hand. What the gadgets say is held, board frame by board frame, against the game's own memory as
// this file reads it, and against the picture of the panel.
//   30. A credit with the achievements' presses (ach_selftest.cpp), continued, to stage 1's boss and through it.
//       gadget-boss-bar     the panel shows the boss from the frame its body joins the fight; its health is the
//                           game's in every frame, never rises, falls in the frames the game flashes a shot's hit,
//                           and is zero at the frame the 100,000 for the boss lands; the bar on the picture is as long
//                           as that health; the clock starts at 0 there and moves by one exactly in the frames the
//                           game's frame counter does (it stands still in the game's slowdown), holds while the board
//                           is paused, goes with the game in slow motion, stops at the boss's end, and goes on from
//                           where it was after a state is loaded; a credit lost to the boss (that state again, the
//                           ship left alone) takes it off the panel in the frame the game empties its slots, and it
//                           stays off through the title; the panels at their widest hold their words.
//   31. Three credits.
//       gadget-score-pace   the first (long-play's presses, no best yet) ends at its game over and its curve is written;
//                           the second (the achievements' presses, made casual by slow motion) shows in every frame the
//                           difference from the first's score at the same frame of the stage, as noted here from the
//                           game's memory, ends higher, and leaves the file as it was; the third, plain, is left
//                           once it is ahead and its curve takes the first's place.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>

#include "app.h"
#include "ink_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using namespace selftest;

constexpr const char *kSteps[] = {"gadget-boss-bar", "gadget-score-pace"};
constexpr uint64_t kCoinAfter = 10;           // the coin, frames after Play
constexpr uint64_t kBossGiveUp = 15000;       // frames after the coin: stage 1's boss is beaten well before
constexpr uint64_t kPaceGiveUp = 6000;        // and a credit without continues is over
constexpr uint64_t kLoseGiveUp = 9000;        // the ship left alone before the boss is lost, and the count to continue
constexpr uint64_t kSavedFor = 300;           // frames from a state saved to where it is loaded back
constexpr uint32_t kBossScore = 100000;       // stage 1's boss (findings.md)

// Ibara's addresses, for this file's own reading (findings.md).
constexpr uint32_t kSlots = 0x0C26CD40, kSlotSize = 0xB4, kSlotCount = 192;
constexpr uint32_t kHitFlash = 0x84, kFlashFrom = 6;  // a slot's byte: frames left of the flash a hit sets
constexpr uint32_t kCounter = 0x0C286298, kStageCounter = 0x0C392B08, kPlayer = 0x0C283794;

struct Mem {
  const std::vector<uint8_t> &ram;
  explicit Mem(const ibara::Machine &m) : ram(m.work_ram()) {}
  uint32_t u8(uint32_t a) const { return ram[a - ibara::Machine::kWorkRamBase]; }
  uint32_t u16(uint32_t a) const { return u8(a) << 8 | u8(a + 1); }
  uint32_t u32(uint32_t a) const { return u16(a) << 16 | u16(a + 2); }
};

// What the picture of a panel says: its words, and how far the boss's bar is filled.
struct Panel {
  bool read = false;
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  std::vector<InkBox> words;
  bool says(const std::string &region, const std::string &text) const {
    return std::any_of(words.begin(), words.end(),
                       [&](const InkBox &b) { return b.region == region && b.text == text; });
  }
};

struct Moment {
  uint32_t elapsed = 0;
  int health = 0, top = 0;
  size_t parts = 0;
};

struct Versus {
  // Both starts: the credit driven.
  bool driving = false, fast = false;
  uint64_t play_from = 0;
  int credit = 0;
  bool have_prev = false;
  uint64_t prev_frame = 0;
  // start 30
  uint64_t body_joined = 0, came = 0, ended = 0;
  bool came_right = false, none_before = true, beaten = false, end_right = false;
  std::string end_note;
  uint32_t prev_counter = 0, prev_score = 0, prev_elapsed = 0, end_elapsed = 0;
  int prev_health = 0, first_health = 0;
  int frames = 0, health_wrong = 0, rises = 0, falls = 0, falls_hit = 0, still = 0, clock_wrong = 0, most_parts = 0;
  std::string first_wrong;
  std::map<uint64_t, Moment> timeline;
  bool again = false;  // after the load: frames seen before come again
  int again_seen = 0, again_wrong = 0;
  uint64_t pause_frame = 0, slow_frame = 0, saved_at = 0;
  uint32_t pause_elapsed = 0, slow_elapsed = 0, slow_counter = 0;
  bool pause_ok = false, slow_ok = false, load_ok = false;
  std::string pause_note, slow_note, bar_note;
  int bars = 0, bars_ok = 0;
  bool shot = false, wide_ok = false;
  std::string wide_note;
  bool stopped = false;                      // the clock, a while after the boss's end
  bool losing = false, was_here = false;     // the ship left alone; the panel showed the boss a frame ago
  uint64_t lose_from = 0, left = 0;          // the first frame after it with no enemy left in the slots
  uint64_t title = 0;                        // and with no credit running
  bool left_here = false, left_blank = true, blank_shown = false;
  // start 31
  using Curve = std::map<uint32_t, uint32_t>;  // the game's frame in the stage: the score as it left it
  struct Credit {
    std::map<uint32_t, Curve> stages;  // by the stage counter
    uint32_t stage_from = 0, stage = 0;
    uint64_t over_at = 0;
    uint32_t score = 0, top_score = 0;
    bool casual = false;
    int frames = 0, wrong = 0, ahead = 0, behind = 0;
    std::string first_wrong;
    std::string file;           // the curve's file after it
    uint32_t file_score = 0;
    bool shown_right = false;
  } credits[4];
  bool pace_shot = false;
};
Versus g;

std::string read_text(const std::filesystem::path &f) {
  std::ifstream in(f, std::ios::binary);
  return in ? std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) : std::string();
}

bool versus(int phase) { return phase == kBossSelftestPhase || phase == kPaceSelftestPhase; }

}  // namespace

void versus_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int only) {
  const size_t before = log.steps.size();
  std::error_code ec;
  for (const auto &[phase, name] :
       {std::pair{kBossSelftestPhase, "selftest-boss"}, std::pair{kPaceSelftestPhase, "selftest-pace"}}) {
    if (only && phase != only) continue;
    g = Versus{};
    const std::filesystem::path d = options.data / name;
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(game_dir(d, "ibara") / "cache", ec);
    for (const auto &f : std::filesystem::directory_iterator(game_dir(first, "ibara") / "cache", ec))
      std::filesystem::copy_file(f.path(), game_dir(d, "ibara") / "cache" / f.path().filename(), ec);
    Settings s;
    s.first_run_done = true;
    save_settings(d, s);
    Options o = options;
    o.selftest_phase = phase;
    o.log = &log;
    o.data = d;
    App app(std::move(o));
    app.run();
  }
  for (const char *s : kSteps) {
    if (only && (only == kBossSelftestPhase) != (s == kSteps[0])) continue;
    bool seen = false;
    for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == s;
    if (!seen) log.steps.push_back({s, false, "", "its start ended before this step"});
  }
}

void App::versus_inputs() {
  if (!versus(opt_.selftest_phase) || !machine_ || !g.driving || mode_ != Mode::kGame || player_) return;
  if (g.play_from == 0) g.play_from = machine_->frame();
  const uint64_t f = machine_->frame() + 1, coin = g.play_from + kCoinAfter;
  using B = ibara::Button;
  constexpr B kUsed[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right};
  const bool boss = opt_.selftest_phase == kBossSelftestPhase;
  // The boss's credit goes on after its first game over: a coin and Start every 180 frames.
  const bool go_on = boss && ach_.tracker().game_overs() > 0;
  for (const B b : kUsed) {
    bool down = false;
    if (f >= coin) down = !boss && g.credit == 1 ? long_play_held(b, f - coin) : ach_play_held(b, f - coin);
    if (go_on && b == B::coin1) down = down || (f % 180 >= 51 && f % 180 < 55);
    if (go_on && b == B::start1) down = down || (f % 180 >= 57 && f % 180 < 59);
    input_.press(b, down && !g.losing);
  }
}

void App::versus_after_frame() {
  if (!versus(opt_.selftest_phase) || !machine_ || !g.driving || player_ || g.play_from == 0) return;
  const Mem ram(*machine_);
  const uint64_t frame = machine_->frame();
  const uint32_t counter = ram.u32(kCounter), score = ram.u32(kPlayer + 0x270), stage = ram.u8(kStageCounter);
  const bool next = g.have_prev && frame == g.prev_frame + 1;  // not over a load

  if (opt_.selftest_phase == kBossSelftestPhase) {
    const BossWatch &b = gadgets_.boss();
    using State = BossWatch::State;
    if (g.losing) {
      if (!g.left) {
        bool any = false;
        for (uint32_t i = 0; i < kSlotCount; ++i) any = any || (ram.u32(kSlots + i * kSlotSize) & 0x80000000u);
        if (!any) {
          g.left = frame;
          g.left_here = g.was_here;
        }
        g.was_here = b.state() == State::kHere;
      }
      if (g.left) g.left_blank = g.left_blank && b.state() == State::kNone && b.parts().empty();
      if (!g.title && stage < 2) g.title = frame;
    }
    // This file's own look for stage 1's boss: the enemy worth 100,000, from the frame it is in the fight.
    if (!g.body_joined && stage == 2)
      for (uint32_t i = 0; i < kSlotCount; ++i) {
        const uint32_t a = kSlots + i * kSlotSize, flags = ram.u32(a);
        if ((flags & 0x80000100u) == 0x80000100u && ram.u32(a + 0x40) == kBossScore) g.body_joined = frame;
      }
    if (!g.came && b.state() != State::kHere) g.none_before = g.none_before && b.state() == State::kNone;
    if (!g.came && b.state() == State::kHere) {
      g.came = frame;
      g.first_health = b.core().health;
      g.came_right = g.body_joined == frame && b.timed() && b.elapsed() == 0 && b.core().score == kBossScore;
    }
    if (g.came && !g.ended) {
      const uint32_t slot = kSlots + static_cast<uint32_t>(b.core().slot) * kSlotSize;
      const int word = static_cast<int16_t>(ram.u16(slot + 0x3C));
      const bool here = b.state() == State::kHere;
      auto wrong = [&](int &n, const std::string &what) {
        ++n;
        if (g.first_wrong.empty()) g.first_wrong = "frame " + std::to_string(frame) + ": " + what;
      };
      if (here) {
        ++g.frames;
        if (word != b.core().health)
          wrong(g.health_wrong, "health " + std::to_string(b.core().health) + " shown, the game holds " + std::to_string(word));
        g.most_parts = std::max(g.most_parts, static_cast<int>(b.parts().size()));
        const Moment now{b.elapsed(), b.core().health, b.core().top, b.parts().size()};
        if (const auto it = g.timeline.find(frame); it != g.timeline.end() && g.again) {
          ++g.again_seen;
          const Moment &m = it->second;
          if (m.elapsed != now.elapsed || m.health != now.health || m.top != now.top || m.parts != now.parts)
            wrong(g.again_wrong, "after the load " + std::to_string(now.elapsed) + " frames and health " +
                                     std::to_string(now.health) + "/" + std::to_string(now.top) + ", before it " +
                                     std::to_string(m.elapsed) + " and " + std::to_string(m.health) + "/" +
                                     std::to_string(m.top));
        }
        g.timeline[frame] = now;
      }
      if (next && frame > g.came) {
        const bool moved = counter != g.prev_counter;
        const uint32_t d = b.elapsed() - g.prev_elapsed;
        g.still += !moved;
        if (d != (moved ? 1u : 0u))
          wrong(g.clock_wrong, "the clock moved " + std::to_string(d) + " as the game's counter " + (moved ? "moved" : "stood"));
        if (b.core().health > g.prev_health) ++g.rises;
        if (b.core().health < g.prev_health) {
          ++g.falls;
          g.falls_hit += ram.u8(slot + kHitFlash) == kFlashFrom;
        }
      }
      if (!here) {
        g.ended = frame;
        g.end_elapsed = b.elapsed();
        g.beaten = b.state() == State::kBeaten;
        g.end_right = g.beaten && word == 0 && b.core().health == 0 && g.prev_health > 0 && score >= g.prev_score + kBossScore;
        g.end_note = std::string(g.beaten ? "beaten" : "NOT beaten") + " at frame " + std::to_string(frame) + ", health " +
                     std::to_string(g.prev_health) + " to " + std::to_string(b.core().health) + " (the game holds " +
                     std::to_string(word) + "), the score " + std::to_string(g.prev_score) + " to " + std::to_string(score);
      }
      g.prev_health = b.core().health;
      g.prev_elapsed = b.elapsed();
    }
  } else if (g.credit >= 1 && g.credit <= 3) {
    Versus::Credit &c = g.credits[g.credit];
    const uint32_t state = ram.u8(kPlayer);
    if (stage >= 2 && stage < 8 && !c.over_at) {
      if (stage != c.stage) {
        c.stage = stage;
        c.stage_from = counter;
      }
      const uint32_t at = counter - c.stage_from;
      c.stages[stage][at] = score;
      c.score = score;
      c.casual = c.casual || rec_.casual;
      ++c.frames;
      const ScorePace &p = gadgets_.pace();
      if (g.credit > 1) {
        // The first credit at this point: its last score by then in the stage; past its end, what it ended with.
        const Versus::Credit &one = g.credits[1];
        uint32_t best = one.score;
        if (const auto s = one.stages.find(stage); s != one.stages.end()) {
          const auto after = s->second.upper_bound(at);
          best = after == s->second.begin() ? 0 : std::prev(after)->second;
        }
        const int64_t want = static_cast<int64_t>(score) - best;
        c.ahead += want > 0;
        c.behind += want < 0;
        if (!p.compares() || p.difference() != want) {
          ++c.wrong;
          if (c.first_wrong.empty())
            c.first_wrong = "frame " + std::to_string(frame) + ": " + (p.compares() ? std::to_string(p.difference()) : "nothing") +
                            " shown, " + std::to_string(want) + " wanted";
        }
      } else if (p.compares() || p.state() == ScorePace::State::kWaiting) {
        ++c.wrong;
        if (c.first_wrong.empty())
          c.first_wrong = "frame " + std::to_string(frame) + ": " + (p.compares() ? "a difference with NO best" : "NOT followed");
      }
      if (state == 0) c.over_at = frame;
    }
  }
  g.have_prev = true;
  g.prev_frame = frame;
  g.prev_counter = counter;
  g.prev_score = score;
}

void App::add_versus_steps() {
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
  auto bound = [this](Sys s) {
    const Binding &b = settings_.controls.bind[bind_index(s)];
    return b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str());
  };
  // Fast-forward, by its key, held or let go.
  auto fast = [&](bool on) {
    S_.push_back([this, bound, on] {
      push_key(window_, bound(Sys::kFastForward), on);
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
  auto play = [&](int credit) {
    S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
    select_entry(0);  // Play
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this, credit] {
      if (mode_ != Mode::kGame) return false;
      g.credit = credit;
      g.play_from = 0;
      g.have_prev = false;
      g.driving = true;
      return true;
    });
  };
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(30));

  if (opt_.selftest_phase == kBossSelftestPhase) {
    using State = BossWatch::State;
    auto given_up = [this] { return g.play_from && machine_->frame() > g.play_from + kCoinAfter + kBossGiveUp; };
    // The bar on the picture: how far it is filled along its lower half, against the health it stands for.
    auto check_bar = [this, look](const char *file, const std::vector<std::string> &words) {
      const Panel p = look();
      const BossWatch &b = gadgets_.boss();
      const SDL_FRect r = gadgets_.boss_bar();
      const bool here = b.state() == State::kHere;
      std::string missing;
      for (const std::string &w : words)
        if (!p.says("the boss gadget", w)) missing += (missing.empty() ? "" : ", ") + w;
      int filled = 0;
      if (p.read && r.w > 4) {
        const int y = static_cast<int>(r.y + r.h * 0.7f), x0 = static_cast<int>(r.x) + 1, x1 = static_cast<int>(r.x + r.w) - 1;
        const SDL_FColor c = rgb(palette::kCrimson);
        for (int x = x0; x < x1; ++x) {
          const uint8_t *q = &p.rgb[(static_cast<size_t>(y) * p.w + x) * 3];
          filled += std::abs(q[0] - c.r * 255) < 14 && std::abs(q[1] - c.g * 255) < 14 && std::abs(q[2] - c.b * 255) < 14;
        }
      }
      const double inner = r.w - 2;
      const double want = inner * (b.core().top ? static_cast<double>(b.core().health) / b.core().top : 0);
      const bool wrote = p.read && write_png(st_->out / file, p.rgb, p.w, p.h);
      const bool ok = p.read && r.w > 4 && std::abs(filled - want) <= 1.5 && missing.empty() && wrote;
      ++g.bars;
      g.bars_ok += ok;
      g.bar_note += std::string(here ? "health " : "at the end, health ") + std::to_string(b.core().health) + "/" +
                    std::to_string(b.core().top) + " drawn " + std::to_string(filled) + " of " +
                    std::to_string(static_cast<int>(inner)) + " px" + (std::abs(filled - want) <= 1.5 ? "" : " (WRONG)") +
                    (missing.empty() ? "" : ", NOT written: " + missing) + "; ";
      return wrote;
    };
    auto words_now = [this] {
      const BossWatch &b = gadgets_.boss();
      const int share = b.core().top ? (b.core().health * 100 + b.core().top - 1) / b.core().top : 0;
      return std::vector<std::string>{std::to_string(b.elapsed() / 60), std::to_string(share) + "%"};
    };
    play(1);
    fast(true);
    S_.push_back([this, given_up] {
      return (gadgets_.boss().state() == State::kHere && gadgets_.boss().elapsed() >= 300) || given_up();
    });
    S_.push_back([check_bar, words_now] {
      check_bar("boss-gadget-early.png", words_now());
      return true;
    });
    // Paused: the board stands, and the clock with it.
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(6));
    S_.push_back([this] {
      g.pause_frame = machine_->frame();
      g.pause_elapsed = gadgets_.boss().elapsed();
      return true;
    });
    S_.push_back(wait(60));
    S_.push_back([this] {
      const bool paused = mode_ == Mode::kMenu && ui_->page() == Page::kPause;
      g.pause_ok = paused && machine_->frame() == g.pause_frame && gadgets_.boss().elapsed() == g.pause_elapsed;
      g.pause_note = std::string(paused ? "paused" : "NOT paused") + " for 60 loops at " + std::to_string(g.pause_elapsed) +
                     " frames, the clock " + (g.pause_ok ? "held" : "did NOT hold");
      return true;
    });
    select_entry(0);  // Resume
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 60; });
    // Slow motion: the board runs one frame every other loop, and the clock goes with the game.
    fast(false);
    S_.push_back(wait(4));
    S_.push_back([this, bound] {
      push_key(window_, bound(Sys::kSlowMotion), true);
      push_key(window_, bound(Sys::kSlowMotion), false);
      return true;
    });
    S_.push_back(wait(4));
    S_.push_back([this] {
      g.slow_frame = machine_->frame();
      g.slow_elapsed = gadgets_.boss().elapsed();
      g.slow_counter = Mem(*machine_).u32(kCounter);
      return true;
    });
    S_.push_back(wait(120));
    S_.push_back([this, bound] {
      const uint64_t ran = machine_->frame() - g.slow_frame;
      const uint32_t clock = gadgets_.boss().elapsed() - g.slow_elapsed;
      const uint32_t game = Mem(*machine_).u32(kCounter) - g.slow_counter;
      g.slow_ok = slow_ && ran >= 55 && ran <= 66 && clock == game && clock > 50;
      g.slow_note = std::string(slow_ ? "slow motion" : "NO slow motion") + ": " + std::to_string(ran) +
                    " board frames in 120 loops, the clock " + std::to_string(clock) + ", the game " + std::to_string(game);
      push_key(window_, bound(Sys::kSlowMotion), true);
      push_key(window_, bound(Sys::kSlowMotion), false);
      return true;
    });
    S_.push_back(wait(4));
    // A state saved, played on from, and loaded back: the same frames again.
    S_.push_back([this] {
      save_state(0);
      g.saved_at = machine_->frame();
      return true;
    });
    fast(true);
    S_.push_back([this, given_up] { return machine_->frame() >= g.saved_at + kSavedFor || given_up(); });
    S_.push_back([this] {
      g.load_ok = load_state(0) && machine_->frame() == g.saved_at;
      g.again = true;
      return true;
    });
    S_.push_back([this, given_up] { return machine_->frame() >= g.saved_at + kSavedFor || given_up(); });
    S_.push_back([given_up, this] {
      const BossWatch &b = gadgets_.boss();
      return (b.state() == State::kHere && b.core().health * 2 <= b.core().top) || g.ended || given_up();
    });
    S_.push_back([check_bar, words_now] {
      g.shot = check_bar("gadget-boss-bar.png", words_now());
      return true;
    });
    S_.push_back([given_up, this] {
      const BossWatch &b = gadgets_.boss();
      return (b.state() == State::kHere && b.core().health * 8 <= b.core().top) || g.ended || given_up();
    });
    S_.push_back([check_bar, words_now] {
      check_bar("boss-gadget-late.png", words_now());
      return true;
    });
    S_.push_back([given_up, this] { return (g.ended && machine_->frame() >= g.ended + 60) || given_up(); });
    S_.push_back([this, check_bar, words_now] {
      std::vector<std::string> words = words_now();
      words.push_back("BEATEN");
      check_bar("boss-gadget-beaten.png", words);
      const BossWatch &b = gadgets_.boss();
      g.stopped = g.ended && b.elapsed() == g.end_elapsed && b.state() == State::kBeaten;
      return true;
    });
    // The state again, and the ship left alone: the credit is lost with the boss on screen.
    S_.push_back([this] {
      g.losing = load_state(0);
      g.lose_from = machine_->frame();
      return true;
    });
    S_.push_back([this] {
      return !g.losing || (g.title && machine_->frame() >= g.title + 120) || machine_->frame() > g.lose_from + kLoseGiveUp;
    });
    S_.push_back([this, look] {
      const Panel p = look();
      bool numbers = false;  // a time or a share still written
      for (const InkBox &w : p.words)
        numbers = numbers || (w.region == "the boss gadget" && w.text.find_first_of("0123456789") != std::string::npos);
      g.blank_shown = p.read && p.says("the boss gadget", "BOSS") && !numbers && gadgets_.boss().state() == State::kNone;
      if (p.read) write_png(st_->out / "boss-gadget-credit-lost.png", p.rgb, p.w, p.h);
      return true;
    });
    S_.push_back([this, look, step] {
      // Both panels at their widest, Full and Compact: every word inside its panel and clear of every other, all the
      // panels placed as they are by default.
      g.wide_ok = true;
      const Settings keep = settings_;
      std::vector<BossWatch::Part> parts;
      for (int i = 0; i < 14; ++i) parts.push_back({i, 1, 0x2d, 10000, 25 - i, 25});
      gadgets_.boss().show_for_test(State::kHere, {20, 1, 0x2d, 100000, 500, 500}, parts, 999 * 60 + 59);
      gadgets_.pace().show_for_test(-88888888, 88888888);
      for (const GadgetLayout lay : {GadgetLayout::kFull, GadgetLayout::kCompact}) {
        settings_.gadget_layout = lay;
        const Panel p = look();
        const bool full = lay == GadgetLayout::kFull;
        if (p.read) write_png(st_->out / (full ? "versus-widest-full.png" : "versus-widest-compact.png"), p.rgb, p.w, p.h);
        const GadgetPlan plan = gadgets_.last_plan();
        int words = 0, outside = 0, overlaps = 0, placed = 0;
        std::string first;
        for (const SDL_FRect &r : plan.boxes()) placed += r.w > 0 && r.y + r.h <= static_cast<float>(p.h);
        for (size_t i = 0; i < p.words.size(); ++i) {
          const InkBox &a = p.words[i];
          if (a.region != "the boss gadget" && a.region != "the score pace gadget") continue;
          ++words;
          const SDL_FRect &r = a.region_rect;
          if (a.ink.x < r.x - 1 || a.ink.y < r.y - 1 || a.ink.x + a.ink.w > r.x + r.w + 1 || a.ink.y + a.ink.h > r.y + r.h + 1) {
            ++outside;
            if (first.empty()) first = "\"" + a.text + "\" outside " + a.region;
          }
          for (size_t j = i + 1; j < p.words.size(); ++j) {
            const InkBox &o = p.words[j];
            if (o.region != a.region) continue;
            const float ox = std::min(a.ink.x + a.ink.w, o.ink.x + o.ink.w) - std::max(a.ink.x, o.ink.x);
            const float oy = std::min(a.ink.y + a.ink.h, o.ink.y + o.ink.h) - std::max(a.ink.y, o.ink.y);
            if (ox > 0.5f && oy > 0.5f) {
              ++overlaps;
              if (first.empty()) first = "\"" + a.text + "\" over \"" + o.text + "\" in " + a.region;
            }
          }
        }
        // Ibara's: speed, inputs, rank, medal, items, bombs, boss and score pace (the plan has boxes for the other
        // games' own gadgets too).
        constexpr int kIbaraPanels = 8;
        const bool ok = plan.layout == lay && !plan.crowded && placed == kIbaraPanels && words >= 6 && !outside && !overlaps;
        g.wide_ok = g.wide_ok && ok;
        g.wide_note += std::string(full ? "Full" : "Compact") + ": " + std::to_string(placed) + " panels placed, " +
                       std::to_string(words) + " words in the two, " + std::to_string(outside) + " outside, " +
                       std::to_string(overlaps) + " overlapping" + (first.empty() ? "" : " (" + first + ")") + "; ";
      }
      settings_ = keep;
      const bool health_ok = g.frames > 1000 && g.health_wrong == 0 && g.rises == 0 && g.falls >= 20 &&
                             g.falls_hit == g.falls;
      const bool clock_ok = g.clock_wrong == 0 && g.still > 0 && g.pause_ok && g.slow_ok && g.stopped;
      const bool load_ok = g.load_ok && g.again_seen >= static_cast<int>(kSavedFor) - 5 && g.again_wrong == 0;
      const bool lost_ok = g.left && g.title && g.left_here && g.left_blank && g.blank_shown;
      const bool ok = g.came && g.came_right && g.none_before && health_ok && g.end_right && clock_ok && load_ok && lost_ok &&
                      g.bars == 4 && g.bars_ok == 4 && g.most_parts > 0 && g.wide_ok && g.shot;
      step("gadget-boss-bar", ok, "gadget-boss-bar.png",
           "stage 1's boss: its body joined the fight at frame " + std::to_string(g.body_joined) + ", the panel showed it from " +
               std::to_string(g.came) + (g.came_right ? ", its clock at 0" : " (NOT as wanted)") +
               (g.none_before ? "" : "; a boss shown BEFORE it") + "; health " + std::to_string(g.first_health) +
               " then, as the game holds it in " + std::to_string(g.frames - g.health_wrong) + " of " +
               std::to_string(g.frames) + " frames, down " + std::to_string(g.falls) + " times (" +
               std::to_string(g.falls_hit) + " as the game flashed a hit) and up " + std::to_string(g.rises) + " times; " +
               (g.end_note.empty() ? "NO end seen" : g.end_note) + "; up to " + std::to_string(g.most_parts) +
               " parts of its own; drawn: " + g.bar_note + "the clock went with the game's frame counter in every frame but " +
               std::to_string(g.clock_wrong) + ", both standing in " + std::to_string(g.still) + " (slowdown); " + g.pause_note +
               "; " + g.slow_note + "; it " + (g.stopped ? "stopped" : "did NOT stop") + " at " + std::to_string(g.end_elapsed) +
               " frames; a state from frame " + std::to_string(g.saved_at) + (g.load_ok ? " loaded" : " NOT loaded") + ": " +
               std::to_string(g.again_seen - g.again_wrong) + " of " + std::to_string(g.again_seen) +
               " frames played again say the same" + (g.first_wrong.empty() ? "" : "; first wrong, " + g.first_wrong) +
               "; the credit lost from that state on: " +
               (g.left && g.title
                    ? std::string(g.left_here ? "the boss on the panel" : "the boss NOT on the panel") + " until frame " +
                          std::to_string(g.left) + ", when the game emptied its slots, then " +
                          (g.left_blank && g.blank_shown ? "blank" : "NOT blank") + " to the title at " + std::to_string(g.title) +
                          " and past it"
                    : std::string("NOT back at the title")) +
               "; the panels at their widest: " + g.wide_note);
      g.driving = false;
      quit_ = true;
      return true;
    });
    return;
  }

  // --- 31: score pace ---
  for (int credit = 1; credit <= 3; ++credit) {
    play(credit);
    if (credit == 2) {
      // Slow motion for a moment: the credit is casual from here on.
      for (int i = 0; i < 2; ++i) {
        S_.push_back([this, bound] {
          push_key(window_, bound(Sys::kSlowMotion), true);
          push_key(window_, bound(Sys::kSlowMotion), false);
          return true;
        });
        S_.push_back(wait(6));
      }
    }
    fast(true);
    if (credit == 2) {
      // Its picture, well into it: the difference as the numerals write it.
      S_.push_back([this] {
        const Versus::Credit &c = g.credits[2];
        return c.frames >= 1500 || c.over_at || machine_->frame() > g.play_from + kCoinAfter + kPaceGiveUp;
      });
      S_.push_back([this, look] {
        const Panel p = look();
        const int64_t d = gadgets_.pace().difference();
        g.credits[2].shown_right = p.says("the score pace gadget", std::to_string(d < 0 ? -d : d)) &&
                                   p.says("the score pace gadget", std::to_string(g.credits[1].score));
        g.pace_shot = p.read && write_png(st_->out / "gadget-score-pace.png", p.rgb, p.w, p.h);
        return true;
      });
    }
    S_.push_back([this, credit] {
      const Versus::Credit &c = g.credits[credit];
      const uint64_t f = machine_->frame();
      if (g.play_from && f > g.play_from + kCoinAfter + kPaceGiveUp) return true;
      // The third is left as it plays, once it is ahead of the first's whole score.
      if (credit == 3) return c.score > g.credits[1].score + 1000;
      return c.over_at && f >= c.over_at + 60;
    });
    S_.push_back([this, look, credit] {
      const Panel p = look();  // looked at, not a step of its own
      const std::string name = "score-pace-credit-" + std::to_string(credit) + ".png";
      if (p.read) write_png(st_->out / name, p.rgb, p.w, p.h);
      return true;
    });
    fast(false);
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(6));
    select_entry(6);  // Quit to menu
    S_.push_back([this, credit] {
      g.driving = false;
      g.credits[credit].top_score = g.credits[credit].score;
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back(wait(20));
    S_.push_back([this, credit] {
      Versus::Credit &c = g.credits[credit];
      const std::filesystem::path f = pace_file(opt_.data, "ibara");
      c.file = read_text(f);
      c.file_score = load_pace(f, "ibara").score;
      return true;
    });
  }
  S_.push_back([this, step] {
    const Versus::Credit &a = g.credits[1], &b = g.credits[2], &c = g.credits[3];
    const bool one = a.over_at && !a.casual && a.score > 0 && a.wrong == 0 && a.file_score == a.score;
    const bool two = b.over_at && b.casual && b.frames > 1500 && b.wrong == 0 && b.score > a.score && b.file == a.file &&
                     !a.file.empty() && b.shown_right && b.ahead > 0;
    const bool three = !c.over_at && !c.casual && c.frames > 500 && c.wrong == 0 && c.score > a.score &&
                       c.file != a.file && c.file_score == c.score;
    auto said = [](const Versus::Credit &x) {
      return std::to_string(x.frames - x.wrong) + " of " + std::to_string(x.frames) + " frames right" +
             (x.first_wrong.empty() ? "" : " (first wrong, " + x.first_wrong + ")");
    };
    step("gadget-score-pace", one && two && three && g.pace_shot, "gadget-score-pace.png",
         "the first credit, plain with no best yet, " + (a.over_at ? "over at frame " + std::to_string(a.over_at) : std::string("NOT over")) +
             " with " + std::to_string(a.score) + ": no difference shown, " + said(a) + ", its curve kept with " +
             std::to_string(a.file_score) + " (" + std::to_string(a.file.size()) + " bytes); the second, " +
             (b.casual ? "casual" : "NOT casual") + ", the difference from the first at the same frame of the stage: " + said(b) +
             ", ahead in " + std::to_string(b.ahead) + " and behind in " + std::to_string(b.behind) + ", its numerals " +
             (b.shown_right ? "say so" : "do NOT say so") + ", over with " + std::to_string(b.score) + ", the first's curve " +
             (b.file == a.file ? "left as it was" : "CHANGED") + "; the third, " + (c.casual ? "CASUAL" : "plain") + ", " + said(c) +
             ", left with " + std::to_string(c.score) + ": the curve kept is now " + std::to_string(c.file_score) + "'s");
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct VersusSteps;
}  // namespace

template <>
void App::group_steps<VersusSteps>() {
  add_versus_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p == kBossSelftestPhase || p == kPaceSelftestPhase; }, &App::group_steps<VersusSteps>);
[[maybe_unused]] const bool kBossGroup = selftest_group("boss", 90, [](SelftestRun &r) {
  versus_selftests(r.log, r.options, r.art, kBossSelftestPhase);
});
[[maybe_unused]] const bool kPaceGroup = selftest_group("pace", 100, [](SelftestRun &r) {
  versus_selftests(r.log, r.options, r.art, kPaceSelftestPhase);
});

}  // namespace

}  // namespace rg
