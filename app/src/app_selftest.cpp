// --selftest OUT: the program drives itself through its real loop with synthetic input (keys pushed as SDL events,
// a virtual SDL gamepad), takes a picture of each screen at the size a 1920 x 1080 display shows, and writes
// OUT/selftest.json (format in tools/ibtools/smoke.py). Each step reports ok only for something it checked.
//
// It runs in groups (app/selftest-groups.txt, run_selftest), each a process the smoke gate runs beside the others, each
// starting the program one or more times, each start a real one (a new App: SDL, settings and saves read from the data
// folder). The group `base` cuts Ibara's art once (art-cache-kept), for the others to copy. The group `first-starts`
// starts the program four times, one after another:
//   1. a fresh data folder: the first-start guide, the title menu, the menus walked with the pad and the keyboard,
//      the game played (coin, start, fire), the pause menu, the Controls page (a rebinding, rapid fire, a pad plugged
//      in and pulled out), a state saved and loaded back, Sound and About, the language changed, back to the title;
//   2. the same folder again: the guide is not shown, the volume, the rebinding and the EEPROM written by start 1
//      are read back; start 1's credit played back from the Replays page; free play turned on and a credit begun
//      with Start alone, then slow motion and frame advance;
//   3. a folder laid out as the first versions left it (saves/eeprom.nv): the save is carried into ibara/saves;
//   4. no --game: the screen that says how to supply the set, measured with the others of its kind; Ibara's set
//      chosen there, the guide with its ROM set page, the set forgotten again (selftest_before_rom.cpp).
// Other groups, a start or a few each:
//   5. a fresh folder again: the gadgets (gadgets_selftest.cpp): their Settings page, a credit with them full and
//      compact, the speed meter against the machine's own count, the pace by the clock, CPU timing in replays;
//   6. a fresh folder again: the play gadgets (gadgets_play_selftest.cpp): a credit, its rank, medal chain, drop
//      order and bombs as the gadgets read them held against what the game does, frame by frame.
// After the achievements' (ach_selftest.cpp), the boss and score pace gadgets (gadgets_versus_selftest.cpp): stage 1's
// boss fought to its end, and three credits against each other. After the other games' own starts, each game's own
// gadgets (games_gadgets_selftest.cpp): Ibara's rank gauge, and a start each for Black Label's and Pink Sweets'.
// Then two starts each for those two games' achievements (games_ach_selftest.cpp).
//
// This file holds the runner: run_selftest, which runs the groups their files registered (selftest_groups.h), and what
// every start does once a loop and at its end. The first starts' steps are in selftest_first_starts.cpp and the files
// it names; the shared helpers in selftest_parts.h, selftest_pictures.cpp and selftest_copy_fits.cpp.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <string_view>

#include "app.h"
#include "cpu_time.h"
#include "hud.h"
#include "ink_log.h"
#include "miniz.h"
#include "selftest_groups.h"
#include "selftest_parts.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {

using namespace selftest_parts;

namespace {

struct Group {
  const char *name;
  int rank;
  void (*run)(SelftestRun &);
};
struct Steps {
  bool (*has)(int phase);
  void (App::*add)();
};

// The groups and the steps the files registered, before main (as they are made, whatever the order of the files).
std::vector<Group> &registered_groups() {
  static std::vector<Group> groups;
  return groups;
}
std::vector<Steps> &registered_steps() {
  static std::vector<Steps> steps;
  return steps;
}

}  // namespace

bool selftest_group(const char *name, int rank, void (*run)(SelftestRun &)) {
  registered_groups().push_back({name, rank, run});
  return true;
}

bool selftest_steps(bool (*has)(int phase), void (App::*add)()) {
  registered_steps().push_back({has, add});
  return true;
}

void add_registered_steps(App &app, int phase) {
  for (const Steps &s : registered_steps())
    if (s.has(phase)) (app.*s.add)();
}

// Each credit's replay is also written to OUT as replay-<group>-<n>.toml, numbered in the order of the group's credits:
// the same group on two systems must record the same file but for its `recorded` line (findings.md, "The self-test on
// a Mac"). Inputs and the EEPROM the board started with, nothing of the ROM set.
void App::selftest_keep_replay(const Replay &r) {
  static int kept = 0;
  const char *group = SDL_getenv("ROSEGARDEN_SELFTEST_GROUP");
  const std::string name = std::string("replay-") + (group && *group ? group : "all") + "-" + std::to_string(++kept) + ".toml";
  std::ofstream out(st_->out / name, std::ios::binary);
  out << replay_text(r, false);
}

void App::selftest_tick() {
  SelfTest &t = *st_;
  if (opt_.selftest_phase == kGadgetSelftestPhase) gadget_tick();
  if (opt_.selftest_phase == kPlayGadgetSelftestPhase) play_gadget_tick();
  ach_tick();   // the achievements' starts' presses (ach_selftest.cpp)
  drop_tick();  // the drop order's pictures, in its credits (drop_selftest.cpp)
  if (machine_ && mode_ == Mode::kGame && opt_.selftest_phase == 1) {
    // The game's inputs, by the machine's frame (the next frame to run is frame() + 1).
    const uint64_t frame = machine_->frame() + 1;
    auto key = [&](uint64_t at, uint64_t hold, SDL_Scancode sc) {
      if (frame == at) push_key(window_, sc, true);
      if (frame == at + hold) push_key(window_, sc, false);
    };
    key(kCoinFrame, 6, SDL_SCANCODE_5);   // coin 1
    key(kStartFrame, 6, SDL_SCANCODE_1);  // start 1
    auto fire = [&](uint64_t at, uint64_t hold) {
      if (!t.pad) return;
      if (frame == at) SDL_SetJoystickVirtualButton(t.pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
      if (frame == at + hold) SDL_SetJoystickVirtualButton(t.pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    };
    fire(1700, 6);  // confirm the ship
    fire(1800, 6);
    fire(1900, kPlayShotFrame + 1 - 1900);  // and hold fire into the stage
  }
  // A start that does not reach its end in its limit is stopped as hung (selftest_finish reports the stage it was at).
  // The limit is on the start's own clock (its main thread's CPU, SelfTest::spent_ns): a script stuck on a stage while
  // the loop and the board run on spends it as fast as on the wall clock of an idle machine, while other work on a busy
  // machine does not. A start blocked, spending none, is stopped when it has stood still (its script on one stage, the
  // board on one frame) as long on the wall clock; and any start at three times its limit on the wall clock.
  const uint64_t now = SDL_GetTicksNS();
  const uint64_t board_frame = machine_ ? machine_->frame() : 0;
  if (t.stage != t.moved_stage || board_frame != t.moved_frame) {
    t.moved_stage = t.stage;
    t.moved_frame = board_frame;
    t.moved_ns = now;
  }
  const uint64_t limit_ns = selftest::start_share_ns(renderer_, 240);
  const bool spent = t.spent_ns() > limit_ns, still = now - t.moved_ns > limit_ns, wall = now - t.started_ns > 3 * limit_ns;
  if (spent || still || wall) {
    t.stop = spent ? SelfTest::Stop::kSpent : still ? SelfTest::Stop::kStill : SelfTest::Stop::kWall;
    t.timed_out = true;
    quit_ = true;
    return;
  }
  if (t.stage < t.script.size()) {
    if (t.script[t.stage]()) {
      ++t.stage;
      t.stage_frames = 0;
      t.stage_ns = SDL_GetTicksNS();
    } else {
      ++t.stage_frames;
    }
  }
}

void App::selftest_after_frame(uint64_t frame) {
  SelfTest &t = *st_;
  const std::array<uint8_t, 3> ports = machine_->input_ports();
  // free-play-start: the coin and Start the program presses for the player, as the board's PORT_C saw them (coin 1
  // is bit 2, start 1 bit 4; low when pressed).
  if (t.free_start_frame && frame >= t.free_start_frame && frame < t.free_start_frame + 120) {
    if (!(ports[0] & 0x04)) {
      if (!t.free_first_coin) t.free_first_coin = frame;
      ++t.free_coin_frames;
    }
    if (!(ports[0] & 0x10) && t.free_first_coin) {
      if (!t.free_first_start) t.free_first_start = frame;
      ++t.free_start_frames;
    }
  }
  // rapid-fire-rate: player 1's shot input (PORT_D bit 4) while the rapid button is held.
  if (t.rapid_frames >= 0 && t.rapid_frames < 120 && mode_ == Mode::kGame) {
    const bool down = !(ports[1] & 0x10);
    t.rapid_presses += down && !t.rapid_last;
    t.rapid_down += down;
    t.rapid_last = down;
    ++t.rapid_frames;
  }
  if (opt_.selftest_phase == kGadgetSelftestPhase) gadget_after_frame(frame);
  if (opt_.selftest_phase == kPlayGadgetSelftestPhase) play_gadget_after_frame(frame);
  replay_screen_after_frame(frame);  // its own phases only
  if (opt_.selftest_phase != 1) return;
  constexpr size_t kPixels = static_cast<size_t>(ibara::Machine::kScreenWidth) * ibara::Machine::kScreenHeight;
  auto step = [&](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    t.log->steps.push_back({name, ok, shot, note});
  };

  if (frame == 1) {
    const auto &s = machine_->screen();
    t.blank_at_start = std::all_of(s.begin(), s.end(), [](uint32_t p) { return (p & 0xffffff) == 0; });
  }

  // Sound: silent until the coin (the attract sequence makes none: findings.md), then the coin's sound.
  for (const int16_t v : sound_) {
    if (frame < kCoinFrame) {
      t.loud_before_coin += v != 0;
    } else if (frame <= kSoundCheckFrame) {
      ++t.samples_after_coin;
      t.loud_after_coin += v != 0;
      t.peak_after_coin = std::max(t.peak_after_coin, std::abs(static_cast<int>(v)));
    }
  }

  if (!t.boot_shot && mode_ == Mode::kGame && frame >= kBootShotFrom && frame <= kBootShotTo) {
    t.boot_shot = true;
    const auto &s = machine_->screen();
    const size_t lit = static_cast<size_t>(std::count_if(s.begin(), s.end(), [](uint32_t p) {
      return (p & 0xffffff) != 0;
    }));
    const size_t colours = distinct_colours(s.data(), kPixels, 64);
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = read_canvas(rgb, w, h);
    size_t shown_colours = 0;
    if (read) {
      std::set<uint32_t> seen;
      for (int y = static_cast<int>(game_rect_.y); y < static_cast<int>(game_rect_.y + game_rect_.h); y += 3)
        for (int x = static_cast<int>(game_rect_.x); x < static_cast<int>(game_rect_.x + game_rect_.w); x += 3) {
          const uint8_t *p = &rgb[(static_cast<size_t>(y) * w + x) * 3];
          seen.insert((p[0] << 16) | (p[1] << 8) | p[2]);
        }
      shown_colours = seen.size();
    }
    const bool wrote = read && write_png(t.out / "boot-picture.png", rgb, w, h);
    step("boot-picture", t.blank_at_start && lit > 1000 && colours >= 16 && shown_colours >= 16 && wrote,
         "boot-picture.png",
         std::string(t.blank_at_start ? "blank at frame 1" : "NOT blank at frame 1") + "; frame " +
             std::to_string(frame) + " has " + std::to_string(lit) + " lit pixels in " + std::to_string(colours) +
             "+ colours, " + std::to_string(shown_colours) + " colours where the game is drawn on the " +
             std::to_string(w) + "x" + std::to_string(h) + " screen" + (wrote ? "" : "; the picture could not be written"));
  }

  if (frame == kSoundCheckFrame) {
    step("sound-plays",
         audio_.ok() && !t.push_failed && t.loud_before_coin == 0 && t.loud_after_coin >= 1000 &&
             t.peak_after_coin >= 256,
         "",
         std::string(audio_.ok() ? "SDL stream open (dummy driver)" : "NO SDL audio stream") +
             (t.push_failed ? ", SDL refused samples" : "") + "; " + std::to_string(t.loud_before_coin) +
             " non-zero samples before the coin; " + std::to_string(t.loud_after_coin) + " of " +
             std::to_string(t.samples_after_coin) + " non-zero in frames 1500-1800, peak " +
             std::to_string(t.peak_after_coin));
  }

  if (frame == kPlayShotFrame) {
    // Stage 1 is Port Town: the game shows its name while the player is in the stage.
    const HudText hud = read_hud(machine_->work_ram(), "PORTTOWN");
    // Upright: the picture drawn on the screen matches the board's picture turned to stand up, and not the same
    // turned the other way.
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = read_canvas(rgb, w, h);
    float err_up = 1e9f, err_flip = 0;
    if (read) {
      constexpr int BX = 24, BY = 32;
      const auto shown = blocks(rgb, w, static_cast<int>(game_rect_.x), static_cast<int>(game_rect_.y),
                                static_cast<int>(game_rect_.w), static_cast<int>(game_rect_.h), BX, BY);
      std::vector<uint8_t> want(static_cast<size_t>(kGameWidth) * kGameHeight * 3);
      for (size_t i = 0; i < upright_.size(); ++i) {
        want[i * 3 + 0] = static_cast<uint8_t>(upright_[i] >> 16);
        want[i * 3 + 1] = static_cast<uint8_t>(upright_[i] >> 8);
        want[i * 3 + 2] = static_cast<uint8_t>(upright_[i]);
      }
      const auto expect = blocks(want, kGameWidth, 0, 0, kGameWidth, kGameHeight, BX, BY);
      std::vector<float> turned(expect.size());
      for (size_t c = 0; c < expect.size() / 3; ++c)
        for (int k = 0; k < 3; ++k) turned[c * 3 + k] = expect[(expect.size() / 3 - 1 - c) * 3 + k];
      err_up = mean_abs_diff(shown, expect);
      err_flip = mean_abs_diff(shown, turned);
    }
    const bool upright = game_rect_.h > game_rect_.w && err_up < 6.0f && err_up * 3 < err_flip;
    const bool wrote = read && write_png(t.out / "coin-start-play.png", rgb, w, h);
    char errs[96];
    std::snprintf(errs, sizeof errs, "%.1f upright vs %.1f turned over", err_up, err_flip);
    step("coin-start-play", t.pad && hud.found && hud.score1 > 0 && hud.credit == 0 && upright && wrote,
         "coin-start-play.png",
         std::string(t.pad ? "" : "NO virtual pad; ") +
             (hud.found ? "the game shows stage 1's name PORTTOWN" : "PORTTOWN NOT on screen") + ", 1P score " +
             std::to_string(hud.score1) + ", credits " + std::to_string(hud.credit) + "; game drawn " +
             std::to_string(static_cast<int>(game_rect_.w)) + "x" + std::to_string(static_cast<int>(game_rect_.h)) +
             ", mean block difference " + errs + (wrote ? "" : "; the picture could not be written") + "; text: " +
             hud.around.substr(0, 56));
  }
}

void App::selftest_finish() {
  SelfTest &t = *st_;
  t.log->last_start_stopped = t.timed_out;
  if ((t.stage < t.script.size() || t.timed_out) && opt_.selftest_phase != 0) {
    const std::string limit = std::to_string(selftest::start_limit_seconds(renderer_));
    std::string why = "the start ended early";
    if (t.timed_out && t.stop == SelfTest::Stop::kSpent)
      why = "the start was stopped after " + limit + " s of its own (its main thread's CPU)";
    else if (t.timed_out && t.stop == SelfTest::Stop::kStill)
      why = "the start was stopped, standing still for " + limit + " s";
    else if (t.timed_out)
      why = "the start was stopped after " + std::to_string(3 * selftest::start_limit_seconds(renderer_)) + " s";
    t.log->steps.push_back({"selftest-phase-" + std::to_string(opt_.selftest_phase), false, "",
                            why + " at its script's stage " + std::to_string(t.stage) + " of " +
                                std::to_string(t.script.size())});
  }
  if (!t.settings_error.empty())
    t.log->steps.push_back({"settings-written", false, "", "settings.toml could not be written: " + t.settings_error});
  // The second start plays a credit (free-play-start), so the EEPROM the third start is given is the one it saved.
  if (opt_.selftest_phase == 2) t.log->saved_at_exit = t.saved_at_exit;
  if (opt_.selftest_phase != 1) return;
  t.log->saved_at_exit = t.saved_at_exit;
  if (!t.boot_shot) t.log->steps.push_back({"boot-picture", false, "", "the game was not on screen in frames 700-1150"});
  // The pictures of the message screens below are in English.
  set_language("en");

  // bad-romset-message: the same set with one byte of u24 changed gives the message screen naming u24.
  {
    SelftestLog::Step step{"bad-romset-message", false, "", ""};
    const std::filesystem::path bad = opt_.data / "selftest-bad-set";
    std::error_code ec;
    std::filesystem::remove_all(bad, ec);
    std::filesystem::create_directories(bad, ec);
    RomSetResult good = read_rom_set(*opt_.game);
    bool made = good.problems.empty();
    for (int i = 0; i < 4 && made; ++i) {
      std::vector<uint8_t> &d = good.files.data[i];
      if (i == 3) d[0x1234] ^= 0x01;
      std::ofstream out(bad / good.game->files[i].name, std::ios::binary);
      out.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
      made = static_cast<bool>(out);
    }
    good = RomSetResult{};
    machine_.reset();
    const bool started = made && open_rom_set(bad);
    std::filesystem::remove_all(bad, ec);
    const std::vector<const Message::File *> faults = message_.faults();
    const bool names_it = mode_ == Mode::kMessage && message_.files.size() == 4 && faults.size() == 1 &&
                          faults[0]->spec->name == std::string("u24") && faults[0]->mark == RomMark::kBad &&
                          faults[0]->notes.size() == 1;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool read = read_canvas(rgb, w, h);
    present();
    const std::string trouble = read ? board_problems(rgb, w, h, message_, false) : "no picture";
    count_rows("the damaged set (bad-romset-message.png)", rgb, w, h, message_, false);
    t.log->rows_damaged = true;
    const bool wrote = read && write_png(t.out / "bad-romset-message.png", rgb, w, h);
    step.ok = made && !started && names_it && text_.ok() && trouble.empty() && message_fit_ && wrote;
    step.note = std::string(made ? "" : "could not make the corrupted set; ") +
                (started ? "the corrupted set STARTED the game" : "the corrupted set was refused") + "; " +
                (names_it ? "the screen marks u24 bad (" + faults[0]->notes[0] + ") and the other three OK"
                          : "the screen does NOT mark u24 alone") +
                (trouble.empty() ? "" : "; " + trouble) + (text_.ok() ? "" : "; fonts missing") +
                (wrote ? " (bad-romset-message.png)" : "; the picture could not be written");
    t.log->steps.push_back(step);
  }

  // bad-romset-many-problems: the worst screen a wrong set gives, Black Label's file names (two rows that wrap)
  // and two files of the wrong size, in a folder with a very long path: everything stays whole and above the keys.
  {
    SelftestLog::Step step{"bad-romset-many-problems", false, "", ""};
    // Longer than a screen line whatever the data folder's own path is (a short one, /data, is padded with words).
    std::string deep = "a-rom-set-kept-somewhere-deep-inside-a-folder-whose-name-is-much-longer-than-any-screen-"
                       "line-can-hold-so-the-path-must-be-shortened";
    while (path_to_utf8(opt_.data / deep / "ibarablk").size() < 200) deep += "-and-longer-still";
    const std::filesystem::path other = opt_.data / deep / "ibarablk";
    std::error_code ec;
    std::filesystem::remove_all(other.parent_path(), ec);
    std::filesystem::create_directories(other, ec);
    bool made = !ec;
    for (const char *name : {"ibarablk_u4", "ibarablk_u2", "u23", "u24"}) {
      std::ofstream out(other / name, std::ios::binary);
      const std::vector<char> bytes(1000, '\x5a');
      out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      made = made && static_cast<bool>(out);
    }
    const bool started = made && open_rom_set(other);
    std::filesystem::remove_all(other.parent_path(), ec);
    const std::vector<const Message::File *> faults = message_.faults();
    auto notes = [&](size_t i, const char *what) {
      return i < faults.size() && faults[i]->notes.size() == 1 && faults[i]->notes[0].find(what) != std::string::npos;
    };
    const bool rows_ok = mode_ == Mode::kMessage && faults.size() == 4 && faults[0]->mark == RomMark::kMissing &&
                         notes(0, "ibarablk_u4") && faults[1]->mark == RomMark::kMissing && notes(1, "ibarablk_u2") &&
                         faults[2]->mark == RomMark::kBad && notes(2, "1,000") && faults[3]->mark == RomMark::kBad;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool fit = message_fit_;
    const bool read = read_canvas(rgb, w, h);
    present();
    const bool wrote = read && write_png(t.out / "bad-romset-many-problems.png", rgb, w, h);
    const std::string trouble = read ? board_problems(rgb, w, h, message_, false) : "no picture";
    count_rows("many problems (bad-romset-many-problems.png)", rgb, w, h, message_, false);
    t.log->rows_many = true;
    step.ok = made && !started && rows_ok && message_.context.size() > 160 && fit && trouble.empty() && wrote;
    step.note = std::string(made ? "" : "could not make the set; ") +
                (started ? "the set STARTED the game" : "the set was refused") + " with " +
                std::to_string(faults.size()) + " problems" + (rows_ok ? ", naming Black Label's files" : "") +
                "; a " + std::to_string(message_.context.size()) + "-character path; " +
                (fit ? "everything drawn whole above the keys" : "the screen does NOT fit") +
                (trouble.empty() ? "" : "; " + trouble) +
                (wrote ? " (bad-romset-many-problems.png)" : "; the picture could not be written");
    t.log->steps.push_back(step);
  }
}

int App::selftest_bad_set_exit() {
  // The set given cannot be played: picture the message screen, say so, and fail.
  SelftestLog::Step step{"rom-set", false, "", ""};
  render();
  std::vector<uint8_t> rgb;
  int w = 0, h = 0;
  if (read_canvas(rgb, w, h)) write_png(st_->out / "rom-set-message.png", rgb, w, h);
  present();
  for (const std::string &n : message_.set_notes) step.note += n + "; ";
  for (const Message::File *f : message_.faults())
    step.note += std::string(f->spec->name) + ": " + (f->mark == RomMark::kMissing ? tr(S::kMarkMissing) : tr(S::kMarkBad)) +
                 (f->notes.empty() ? "" : ", " + f->notes[0]) + "; ";
  st_->log->steps.push_back(step);
  return 2;
}

int run_selftest(const Options &options) {
  SelftestLog log;
  log.out = *options.selftest;
  std::error_code ec;
  std::filesystem::create_directories(log.out, ec);
  auto write_json = [&] {
    bool all = true;
    std::string json = "{\"steps\": [\n";
    for (size_t i = 0; i < log.steps.size(); ++i) {
      const SelftestLog::Step &s = log.steps[i];
      all = all && s.ok;
      json += "  {\"name\": " + json_text(s.name) + ", \"ok\": " + (s.ok ? "true" : "false") +
              ", \"shot\": " + (s.shot.empty() ? "null" : json_text(s.shot)) + ", \"note\": " + json_text(s.note) +
              "}" + (i + 1 < log.steps.size() ? ",\n" : "\n");
    }
    json += "]}\n";
    std::ofstream out(log.out / "selftest.json", std::ios::binary);
    out << json;
    out.close();
    return all && out;
  };
  // The exit code, from what the run would end with: a start that could not open its window, its renderer or anything
  // else it needs (App::init_sdl) ends the run non-zero and says why, so a run that tested nothing never looks well.
  auto finish = [&](int code) {
    if (log.start_error.empty()) return code;
    std::fprintf(stderr, "RoseGarden: the self-test could not start the program: %s (%zu steps reported)\n",
                 log.start_error.c_str(), log.steps.size());
    return code != 0 ? code : 3;
  };
  // Each start in a folder of its own inside --data, made fresh, so the run repeats whatever the data folder holds
  // (a saved EEPROM changes what the game does: findings.md) and never touches a player's files.
  auto fresh = [&](const char *name) {
    const std::filesystem::path d = options.data / name;
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(d, ec);
    return d;
  };
  auto start = [&](int phase, std::filesystem::path data, bool with_game) {
    Options o = options;
    o.selftest_phase = phase;
    o.log = &log;
    o.data = std::move(data);
    if (!with_game) o.game.reset();
    App app(std::move(o));
    return app.run();
  };

  if (!options.selftest_child.empty()) {  // one start the log's self-test made (log_selftest.cpp)
    const int code = log_selftest_child(log, options);
    return finish(write_json() && code == 0 ? 0 : 1);
  }
  if (selftest_release_child()) {  // one start, from the unpacked release (selftest_packaging.cpp)
    start(7, options.data, true);
    return finish(write_json() ? 0 : 1);
  }
  if (selftest_paths_child()) {  // one start, from another working folder (portable-paths, selftest_packaging.cpp)
    start(kPathsSelftestPhase, options.data, false);
    return finish(write_json() ? 0 : 1);
  }
  const char *only = SDL_getenv("ROSEGARDEN_SELFTEST_GROUP");
  const std::string group = only ? only : "";
  if (!options.game) {
    // With no ROM set: the start that asks for one, or the group `release`, which needs none (the CI workflow's).
    if (group == "release")
      release_selftests(log, options);
    else
      start(4, fresh("selftest-noset"), false);
    return finish(write_json() ? 0 : 1);
  }
  // The self-test in groups (app/selftest-groups.txt names each and the groups it needs before it), so the smoke gate
  // runs them side by side, each a process with an OUT of its own, all on one --data: a group makes its own folders
  // there and only reads those of the groups before it. ROSEGARDEN_SELFTEST_GROUP names the one to run; without it
  // every group runs, one after another.
  // Each group's file registers what the group runs (selftest_groups.h); this is what they are given.
  SelftestRun run{log, options};
  // `art`: the group `base`'s folder, where Ibara's art is cut once for every group after it (each copies it, so it is
  // not cut again). `first`: the first start's own (the group `first-starts`).
  run.art = options.data / "selftest-art";
  run.first = options.data / "selftest-run";
  run.one_set = options.data / "selftest-one-set.txt";
  run.guided.first_run_done = true;
  run.start = start;
  run.fresh = fresh;
  // A data folder of its own with the art cut in `from`.
  run.with_art_from = [&](const std::filesystem::path &from, const char *name) {
    const std::filesystem::path d = fresh(name);
    std::filesystem::create_directories(game_dir(d, "ibara") / "cache", ec);
    for (const auto &f : std::filesystem::directory_iterator(game_dir(from, "ibara") / "cache", ec))
      std::filesystem::copy_file(f.path(), game_dir(d, "ibara") / "cache" / f.path().filename(), ec);
    return d;
  };
  // A start with a factory-fresh EEPROM (as the scenarios' runs), the guide done, the art at hand.
  run.guided_start = [&](int phase, const char *name) {
    const std::filesystem::path d = run.with_art_from(run.art, name);
    save_settings(d, run.guided);
    start(phase, d, true);
  };
  // In an order that runs each after those it needs (by rank), for a run of them all in one process.
  std::vector<Group> groups = registered_groups();
  std::stable_sort(groups.begin(), groups.end(), [](const Group &a, const Group &b) { return a.rank < b.rank; });
  bool found = group.empty();
  for (const Group &g : groups) {
    if (!group.empty() && group != g.name) continue;
    found = true;
    g.run(run);
    if (run.failed_start != 0) {
      write_json();
      return finish(run.failed_start);
    }
  }
  if (!found) {
    std::fprintf(stderr, "RoseGarden: the self-test has no group %s\n", group.c_str());
    return 2;
  }
  return finish(write_json() ? 0 : 1);
}

}  // namespace rg
