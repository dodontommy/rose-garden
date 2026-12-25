// The Practice screen's self-test (docs/plans/m5, `practice-screen`): the groups practice-screen (Ibara),
// practice-screen-blk and practice-screen-pink, one start each (phases 93 to 95; the other games' where
// ROSEGARDEN_SELFTEST_ROMS holds their sets, else their steps reported skipped).
//
// Each start makes a plain replay of its own first (a credit to stage 1, played on 300 frames), then plays the page as
// a player would: the title's Practice entry by keys; from a stage, a later stage chosen with a value and the rank
// moved, the Casual dialog once, Start; the board held against what the page showed; Start again by the key and by
// the pad, and after a life lost the moment's choice; the pause's Change the start by the pad; from your own run by
// the pad, the replay, its moments, Take over here, the board against the replay's own playback to there; Change the
// start from there (the page on the list of replays); the replay's pause's Take over here, the Casual dialog first when
// practice has never begun; the choice remembered and read back as a new start reads it; the pages in both languages,
// wide and upright, a replay's moments among them (copy-fits).
#include <algorithm>
#include <fstream>
#include <memory>

#include "app.h"
#include "clip.h"
#include "machine_engine.h"
#include "practice_state.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using selftest::hex32;
using selftest::push_key;

// The museum screen's are 80 to 83, the rank screen's 84 to 86, the bullets screen's 87, the paths' and logs' 90 to 92.
constexpr int kPhase = 93, kBlkPhase = 94, kPinkPhase = 95;
constexpr uint64_t kPremadeExtra = 300;  // frames the plain replay goes on after its first stage began

const char *game_of(int phase) { return phase == kBlkPhase ? "ibarablk" : phase == kPinkPhase ? "pinkswts" : "ibara"; }
std::string prefix(int phase) {
  return phase == kBlkPhase ? "practice-screen-blk-" : phase == kPinkPhase ? "practice-screen-pink-" : "practice-screen-";
}
const char *const kSteps[] = {"open",       "stage-start", "again",       "change",     "take-over",
                              "change-run", "told-replay", "replay-bar", "remembered", "pictures"};

// What the steps of a start leave for the next.
struct Probe {
  std::filesystem::path premade;
  Replay premade_replay;
  std::string premade_problem;
  PracticeSetup shown;  // what the page showed as Start was chosen
  int rows = 0, row_ship = -1, row_custom = -1, row_lives = -1, row_rank = -1;
  bool told_seen = false, told_shot = false, preparing_seen = false;
  std::string notes;
  uint64_t wait_from = 0;  // the wall clock a wait began at
  uint64_t take_frame = 0, paused_frame = 0;
  int moment_index = -1;
  uint64_t last_moment = 0;  // the replay's last moment (the one the remembered choice is set to)
  int last_moment_index = -1;
  bool told_over_pause = false, told_shot_pause = false, began_before_told = false;
  bool prompt_seen = false, prompt_shot = false;
};
Probe g;

bool same_setup(const PracticeSetup &a, const PracticeSetup &b) {
  return a.stage == b.stage && a.boss == b.boss && a.ship == b.ship && a.custom == b.custom && a.lives == b.lives &&
         a.bombs == b.bombs && a.pieces == b.pieces && a.power == b.power && a.medal == b.medal && a.shield == b.shield &&
         a.options == b.options && a.option_type == b.option_type && a.rank == b.rank;
}

std::string setup_text(const PracticeSetup &s) {
  std::string t = (s.boss ? "boss " : "stage ") + std::to_string(s.stage) + " ship " + std::to_string(s.ship) + "." +
                  std::to_string(s.custom);
  auto add = [&](const char *n, const std::optional<int> &v) {
    if (v) t += std::string(" ") + n + " " + std::to_string(*v);
  };
  add("lives", s.lives);
  add("bombs", s.bombs);
  add("power", s.power);
  add("options", s.options);
  add("type", s.option_type);
  add("medal", s.medal);
  add("shield", s.shield);
  if (s.rank) t += " rank " + hex32(*s.rank);
  return t;
}

uint64_t wall_s(uint64_t from) { return (SDL_GetTicksNS() - from) / 1000000000ull; }

}  // namespace

namespace {
struct PracticeScreenSteps;
}  // namespace

template <>
void App::group_steps<PracticeScreenSteps>() {
  auto &S_ = st_->script;
  const int phase = opt_.selftest_phase;
  const std::string pre = prefix(phase);
  const std::string id = game_of(phase);
  auto step = [this, pre](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({pre + name, ok, shot.empty() ? "" : shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(4));
  };
  // A pad button: held for 3 loops (the menus poll the d-pad), then let go and given 5 loops.
  auto pad = [&](SDL_GamepadButton b) {
    S_.push_back([this, b] {
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, b, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, false);
      return true;
    });
    S_.push_back(wait(5));
  };
  // Start again's first pad input as bound, pressed or let go: a button, or a trigger (its axis from rest to full).
  auto press_again_pad = [this](bool on) {
    if (!st_->pad) return;
    const Binding &b = settings_.controls.bind[bind_index(Sys::kPracticeAgain)];
    if (b.pad.empty()) return;
    const SDL_GamepadButton btn = SDL_GetGamepadButtonFromString(b.pad[0].c_str());
    if (btn != SDL_GAMEPAD_BUTTON_INVALID) {
      SDL_SetJoystickVirtualButton(st_->pad, btn, on);
      return;
    }
    const SDL_GamepadAxis ax = SDL_GetGamepadAxisFromString(b.pad[0].c_str());
    if (ax == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || ax == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
      SDL_SetJoystickVirtualAxis(st_->pad, ax, static_cast<Sint16>(on ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN));
  };
  // Up or Down on the keyboard until the page's selection is `want()`.
  auto key_to = [&](std::function<int()> want) {
    S_.push_back([this, want] {
      const int w = want(), at = ui_->selection(ui_->page());
      if (w < 0 || at == w || st_->stage_frames > 400) return true;
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, at > w ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > w ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // The same by the pad's d-pad.
  auto pad_to = [&](std::function<int()> want) {
    S_.push_back([this, want] {
      const int w = want(), at = ui_->selection(ui_->page());
      if (w < 0 || at == w || st_->stage_frames > 400) {
        if (st_->pad) {
          SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
          SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_UP, false);
        }
        return st_->stage_frames % 8 == 7;  // let go, and a moment for the menus to see it
      }
      const int phase8 = static_cast<int>(st_->stage_frames % 8);
      if (st_->pad) {
        const SDL_GamepadButton b = at > w ? SDL_GAMEPAD_BUTTON_DPAD_UP : SDL_GAMEPAD_BUTTON_DPAD_DOWN;
        SDL_SetJoystickVirtualButton(st_->pad, b, phase8 < 3);
      }
      return false;
    });
  };
  // Waits until `done`, at most `seconds` on the wall clock (then on, the step saying so).
  auto until = [&](std::function<bool()> done, uint64_t seconds, std::string what) {
    S_.push_back([this] {
      g.wait_from = SDL_GetTicksNS();
      return true;
    });
    S_.push_back([this, done, seconds, what] {
      if (done()) return true;
      if (wall_s(g.wait_from) < seconds) return false;
      g.notes += "gave up waiting for " + what + " after " + std::to_string(seconds) + " s; ";
      return true;
    });
  };

  g = Probe{};
  // The art (cut by the group before), so the title's own pictures are there.
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  // A plain replay of the player's own: a credit to stage 1 (the engine's start, nothing set), played on with the shot
  // held now and then, kept as a replay in the data folder.
  S_.push_back([this, id] {
    if (!machine_) return false;
    PracticeBoard b;
    b.roms = machine_->roms();
    b.clock = {2026, 12, 18, 6, 12, 0, 0};
    b.timing = ibara::Machine::CpuTiming::cache;
    b.engine = [](ibara::Machine &m) { ibara::recomp::use_recompiler(m); };
    PracticeSetup s;
    PracticeCredit c;
    if (std::string e = practice_start(b, id, s, c); !e.empty()) {
      g.premade_problem = "the plain credit could not be made: " + e;
      return true;
    }
    ibara::Machine &m = *c.machine;
    Replay &r = c.recording;
    for (uint64_t i = 0; i < kPremadeExtra; ++i) {
      m.set_button(ibara::Button::p1_b1, (i / 8) % 2 == 0);
      r.note(m);
      m.run_frame();
    }
    if (!r.pokes.empty()) g.premade_problem = "the plain credit holds " + std::to_string(r.pokes.size()) + " writes";
    r.practice.clear();
    r.casual = false;
    r.recorded = "2026-12-20T10:00:00";
    r.end_ram = m.ram_crc();
    r.end_picture = m.picture_crc();
    std::vector<uint32_t> pic;
    upright_picture(m.screen(), pic);
    if (std::string e = save_replay(replays_dir(opt_.data, id), r, pic, g.premade); !e.empty())
      g.premade_problem = "the plain replay could not be written: " + e;
    g.premade_replay = r;
    jit_run_here();  // a board made beside the one behind the menus, on its thread
    return true;
  });
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame() && ui_->page() == Page::kTitle; });
  S_.push_back(wait(20));

  // practice-screen-open: the title's Practice entry, by keys.
  key_to([] { return 1; });
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->page() == Page::kPractice && practice_ && practice_->page; }, 20, "the Practice page");
  until(
      [this] {
        if (!practice_ || practice_->entries.empty()) return false;
        return practice_->entries[0].picture && !practice_->ranks_job.valid();
      },
      150, "stage 1's picture and the replays' ranks");
  S_.push_back(wait(40));
  S_.push_back([this, step, id] {
    const PracticeView v = practice_view();
    const PracticeGame *pg = practice_game(id);
    std::string note;
    const bool shot = shoot(prefix(opt_.selftest_phase) + "open.png", note);
    const PracticeEntryView *e = v.entries.empty() ? nullptr : &v.entries[0];
    const bool page = ui_->page() == Page::kPractice && v.known && pg && v.stages == pg->stages &&
                      static_cast<int>(v.entries.size()) == 2 * pg->stages;
    const bool picture = e && e->picture;
    const bool own = e && e->offer.known && e->offer.from_replays && e->offer.replays >= 1;
    const bool usual = e && ui_->practice_choice().rank == std::min(e->offer.usual, v.rank_top);
    const int pictures = v.pictures_made;
    note = std::string(page ? "the title's Practice entry opened the page, " : "the page did NOT open as it should, ") +
           std::to_string(v.entries.size()) + " stages and bosses; stage 1's picture " +
           (picture ? "made" : "NOT made") + " (" + std::to_string(pictures) + " made so far); its rank offer " +
           (own ? "from " + std::to_string(e->offer.replays) + " of the player's replays (usual " +
                      hex32(e->offer.usual) + ")"
                : "NOT from the player's replay") +
           (usual ? ", the gauge on the usual" : ", the gauge NOT on the usual") + "; " +
           (g.premade_problem.empty() ? "" : g.premade_problem + "; ") + g.notes;
    g.notes.clear();
    step("open", page && picture && own && usual && shot && g.premade_problem.empty(),
         prefix(opt_.selftest_phase) + "open.png", note);
    // The rows this game has.
    const int extra = (v.ships > 1 ? 1 : 0) + (v.customs > 0 ? 1 : 0);
    g.rows = ui_->practice_row_count();
    g.row_ship = v.ships > 1 ? 1 : -1;
    g.row_custom = v.customs > 0 ? 1 + (v.ships > 1 ? 1 : 0) : -1;
    g.row_lives = 1 + extra;
    g.row_rank = g.rows - 2;
    return true;
  });

  // practice-screen-stage-start: stage 2 by keys, the ship and its type where the game has them, a life more, the rank
  // a step harder; Start; the Casual dialog; the board.
  key_to([] { return 0; });
  key(SDL_SCANCODE_RIGHT);
  key(SDL_SCANCODE_RIGHT);
  key_to([] { return g.row_ship; });
  S_.push_back([this] {
    if (g.row_ship >= 0) {
      push_key(window_, SDL_SCANCODE_RIGHT, true);
      push_key(window_, SDL_SCANCODE_RIGHT, false);
    }
    return true;
  });
  S_.push_back(wait(4));
  key_to([] { return g.row_custom; });
  S_.push_back([this] {
    if (g.row_custom >= 0) {
      push_key(window_, SDL_SCANCODE_RIGHT, true);
      push_key(window_, SDL_SCANCODE_RIGHT, false);
    }
    return true;
  });
  S_.push_back(wait(4));
  key_to([] { return g.row_lives; });
  key(SDL_SCANCODE_RIGHT);
  key_to([] { return g.row_rank; });
  key(SDL_SCANCODE_RIGHT);
  S_.push_back(wait(30));
  S_.push_back([this] {
    std::string note;
    shoot(prefix(opt_.selftest_phase) + "chosen.png", note);
    g.shown = ui_->practice_setup();
    return true;
  });
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->practice_telling(); }, 10, "the Casual dialog");
  S_.push_back(wait(30));
  S_.push_back([this] {
    std::string note;
    g.told_seen = ui_->practice_telling();
    g.told_shot = g.told_seen && shoot(prefix(opt_.selftest_phase) + "told.png", note);
    return true;
  });
  key(SDL_SCANCODE_RETURN);
  until(
      [this] {
        const PracticeView v = practice_view();
        if (v.preparing && !g.preparing_seen) {
          g.preparing_seen = true;
          std::string note;
          shoot(prefix(opt_.selftest_phase) + "preparing.png", note);
        }
        return practising() && mode_ == Mode::kGame;
      },
      200, "the start");
  S_.push_back([this, step, id] {
    const PracticeGame *pg = practice_game(id);
    PracticeState *p = practice_.get();
    std::string wrong;
    auto add = [&](const std::string &w) { wrong += (wrong.empty() ? "" : "; ") + w; };
    if (!practising() || !p || !p->credit || !pg) {
      step("stage-start", false, "", "practice did NOT begin: " + (p ? p->problem : std::string()) + "; " + g.notes);
      g.notes.clear();
      return true;
    }
    if (!p->last_setup || !same_setup(*p->last_setup, g.shown))
      add("the start was made with " + (p->last_setup ? setup_text(*p->last_setup) : std::string("nothing")) +
          ", not what the page showed");
    if (g.shown.stage != 2 || g.shown.boss) add("the page did not show stage 2's start");
    // The board as the player took it over: the start kept for Start again, read on a board of its own.
    ibara::Machine board(machine_->roms(), rec_.clock);
    try {
      board.load_own_state(p->credit->start_state());
    } catch (const ibara::StateError &e) {
      add(std::string("its start would not load: ") + e.what());
    }
    const PracticeValues v = practice_read(board, *pg);
    auto check = [&](const char *name, const std::optional<int> &want, int got) {
      if (want && got != *want) add(std::string(name) + " " + std::to_string(got) + ", not " + std::to_string(*want));
    };
    check("lives", g.shown.lives, v.lives);
    if (pg->has(PracticeValue::kBombs)) check("bombs", g.shown.bombs, v.bombs);
    if (pg->has(PracticeValue::kPower)) check("power", g.shown.power, v.power);
    if (pg->has(PracticeValue::kOptions)) check("options", g.shown.options, v.options);
    if (pg->has(PracticeValue::kOptionType) && g.shown.options.value_or(0) > 0)
      check("option type", g.shown.option_type, v.option_type);
    if (pg->has(PracticeValue::kMedal)) check("medal", g.shown.medal, v.medal);
    if (pg->has(PracticeValue::kShield)) check("shield", g.shown.shield, v.shield);
    if (pg->ship_step && v.ship != g.shown.ship) add("ship " + std::to_string(v.ship) + ", not " + std::to_string(g.shown.ship));
    if (pg->customs && v.custom != g.shown.custom)
      add("custom " + std::to_string(v.custom) + ", not " + std::to_string(g.shown.custom));
    // The rank: as chosen, never easier than the ceiling the game holds (practice_set_values).
    uint32_t ceiling = 0xFFFFFF;
    if (pg->rank_ceiling) {
      const std::vector<uint8_t> &ram = board.work_ram();
      const uint32_t a = pg->rank_ceiling - ibara::Machine::kWorkRamBase;
      ceiling = static_cast<uint32_t>(ram[a]) << 24 | static_cast<uint32_t>(ram[a + 1]) << 16 |
                static_cast<uint32_t>(ram[a + 2]) << 8 | ram[a + 3];
    }
    const uint32_t rank_want = std::min({g.shown.rank.value_or(0xFFFFFF), ceiling, 0xFFFFFFu});
    if (v.rank != rank_want) add("rank " + hex32(v.rank) + ", not " + hex32(rank_want));
    const int counter_want = (pg->counter_first + g.shown.stage - 1) & 0xFF;
    if (v.stage_counter != counter_want)
      add("stage counter " + std::to_string(v.stage_counter) + ", not " + std::to_string(counter_want));
    if (!rec_.casual || rec_.practice.empty()) add("the credit is NOT Casual and practice");
    if (!settings_.practice_told) add("the dialog's having been said was NOT kept");
    if (!g.told_seen || !g.told_shot) add("the Casual dialog was NOT shown before the first start");
    const std::string note = "Start made " + setup_text(g.shown) + " in " + std::to_string(p->last_seconds).substr(0, 4) +
                             " s; the board at its start " + (wrong.empty() ? "holds every value shown" : "WRONG: " + wrong) +
                             (g.preparing_seen ? "; the panel showed while it was made" : "") + "; " + g.notes;
    g.notes.clear();
    step("stage-start", wrong.empty(), prefix(opt_.selftest_phase) + "chosen.png", note);
    return true;
  });

  // practice-screen-again: the plate in play, Start again by its key and by the pad, the moment's choice after a life.
  S_.push_back([this] { return !practising() || (machine_->frame() >= practice_->credit->start_frame + 90); });
  S_.push_back([this] {
    std::string note;
    shoot(prefix(opt_.selftest_phase) + "play.png", note);
    return true;
  });
  S_.push_back([this] {
    if (!practising()) return true;
    g.paused_frame = static_cast<uint64_t>(practice_->tries);
    const Binding &b = settings_.controls.bind[bind_index(Sys::kPracticeAgain)];
    const SDL_Scancode sc = b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str());
    push_key(window_, sc, true);
    push_key(window_, sc, false);
    return true;
  });
  S_.push_back(wait(2));
  S_.push_back([this] {
    if (!practising()) return true;
    const uint64_t start = practice_->credit->start_frame, now = machine_->frame();
    const bool ok = practice_->tries == static_cast<int>(g.paused_frame) + 1 && now >= start && now <= start + 4;
    g.notes += std::string("the key ") + (ok ? "started again" : "did NOT start again") + " (try " +
               std::to_string(practice_->tries) + ", frame " + std::to_string(now) + ", the start " +
               std::to_string(start) + "); ";
    if (!ok) g.notes += "KEY FAILED; ";
    return true;
  });
  S_.push_back([this] { return !practising() || machine_->frame() >= practice_->credit->start_frame + 60; });
  S_.push_back([this, press_again_pad] {
    if (!practising()) return true;
    g.paused_frame = static_cast<uint64_t>(practice_->tries);
    // Its pad input as bound (LT by default: LB is the rank story's), a button or a trigger.
    press_again_pad(true);
    return true;
  });
  S_.push_back(wait(2));
  S_.push_back([this, press_again_pad] {
    press_again_pad(false);
    if (!practising()) return true;
    const uint64_t start = practice_->credit->start_frame, now = machine_->frame();
    const bool ok = practice_->tries == static_cast<int>(g.paused_frame) + 1 && now >= start && now <= start + 4;
    g.notes += std::string("the pad ") + (ok ? "started again" : "did NOT start again") + " (try " +
               std::to_string(practice_->tries) + ", frame " + std::to_string(now) + "); ";
    if (!ok) g.notes += "PAD FAILED; ";
    return true;
  });
  // A life lost: the ship's state set to the game's own hit (0xE0) once it is in play; the game takes the life.
  S_.push_back([this, id] { return !practising() || machine_->frame() >= practice_->credit->start_frame + 120; });
  S_.push_back([this, id] {
    const PracticeGame *pg = practice_game(id);
    if (practising() && pg) machine_->poke_work_ram(pg->player, 0xE0);
    return true;
  });
  until(
      [this] {
        if (!practising()) return true;
        const PracticeView v = practice_view();
        if (v.prompt > 0 && !g.prompt_seen) {
          g.prompt_seen = true;
          return false;
        }
        if (g.prompt_seen && !g.prompt_shot) {
          std::string note;
          g.prompt_shot = shoot(prefix(opt_.selftest_phase) + "prompt.png", note);
        }
        return g.prompt_shot;
      },
      20, "the moment's choice after a life lost");
  S_.push_back([this, step] {
    const bool keys_ok = g.notes.find("FAILED") == std::string::npos && g.notes.find("the key started") != std::string::npos &&
                         g.notes.find("the pad started") != std::string::npos;
    const PracticeView v = practice_view();
    const bool plate = v.active && !v.again_key.empty() && v.tries >= 3;
    const std::string note = g.notes + (g.prompt_seen ? "after the life lost the choice to start again showed" :
                                                        "after the life lost NO choice showed") +
                             "; the plate says try " + std::to_string(v.tries) + ", " + v.again_key + " Start again";
    g.notes.clear();
    step("again", keys_ok && g.prompt_seen && g.prompt_shot && plate, prefix(opt_.selftest_phase) + "prompt.png", note);
    return true;
  });

  // practice-screen-change: the pause offers practice's own entries; Change the start, by the pad.
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(30));
  S_.push_back([this] {
    std::string note;
    g.notes = ui_->page() == Page::kPause && ui_->entries(Page::kPause) == 7 && practice_view().active
                  ? "the pause menu offers Start again and Change the start; "
                  : "the pause menu does NOT offer practice's entries; ";
    if (!shoot(prefix(opt_.selftest_phase) + "pause.png", note)) g.notes += "NO picture; ";
    return true;
  });
  pad_to([] { return 2; });
  pad(SDL_GAMEPAD_BUTTON_SOUTH);
  until([this] { return ui_->page() == Page::kPractice && mode_ == Mode::kMenu && !practising(); }, 20, "the page again");
  S_.push_back([this, step] {
    const bool ok = ui_->page() == Page::kPractice && !practising() && practice_ && practice_->page &&
                    g.notes.find("NOT") == std::string::npos;
    step("change", ok, prefix(opt_.selftest_phase) + "pause.png",
         g.notes + (ok ? "Change the start went back to the page" : "Change the start did NOT go back to the page"));
    g.notes.clear();
    return true;
  });

  // practice-screen-take-over: from your own run, by the pad.
  pad(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  S_.push_back(wait(20));
  S_.push_back([this] {
    const PracticeView v = practice_view();
    g.notes += "the run tab lists " + std::to_string(v.replays.size()) + " replay" + (v.replays.size() == 1 ? "" : "s") +
               (v.replays.size() == 1 ? " (the practice tries are not among them)" : " (NOT the one plain replay)") + "; ";
    return true;
  });
  pad(SDL_GAMEPAD_BUTTON_SOUTH);
  until(
      [this] {
        // All of them (the last is the one the remembered choice is set to, later), the credit's start taken over.
        if (!practice_) return true;
        if (!practice_->seek || !practice_->seek->moments_complete() || practice_->moments.empty()) return false;
        for (size_t i = 0; i < practice_->moments.size(); ++i)
          if (practice_->moments[i].kind == MomentKind::kCredit) {
            g.moment_index = static_cast<int>(i);
            g.take_frame = practice_->moments[i].frame;
            g.last_moment_index = static_cast<int>(practice_->moments.size()) - 1;
            g.last_moment = practice_->moments.back().frame;
            return true;
          }
        return false;
      },
      120, "the replay's moments");
  pad_to([] { return g.moment_index; });
  until([this] { return practice_ && g.take_frame && practice_->moment_tex_for == g.take_frame; }, 60, "the moment's picture");
  S_.push_back(wait(30));
  S_.push_back([this] {
    std::string note;
    shoot(prefix(opt_.selftest_phase) + "run.png", note);
    return true;
  });
  pad(SDL_GAMEPAD_BUTTON_SOUTH);
  until([this] { return practising() && mode_ == Mode::kGame; }, 30, "the take over");
  S_.push_back([this, step] {
    std::string wrong;
    auto add = [&](const std::string &w) { wrong += (wrong.empty() ? "" : "; ") + w; };
    PracticeState *p = practice_.get();
    if (!practising() || !p || !p->credit) {
      step("take-over", false, prefix(opt_.selftest_phase) + "run.png", g.notes + "practice did NOT begin");
      g.notes.clear();
      return true;
    }
    if (g.take_frame == 0) add("no credit moment was found");
    if (p->last_take_over != g.take_frame || p->credit->start_frame != g.take_frame)
      add("taken over at " + std::to_string(p->credit->start_frame) + ", not the moment's " + std::to_string(g.take_frame));
    if (p->moment_sum != p->taken_sum) add("the board's picture is NOT the one the page showed");
    if (rec_.practice.rfind("take over at " + std::to_string(g.take_frame), 0) != 0 || !rec_.casual)
      add("the recording says \"" + rec_.practice + "\"");
    // The board against the replay's own playback to the frame, on a board of its own.
    const Replay &r = g.premade_replay;
    ibara::Machine play(machine_->roms(), r.clock);
    play.set_cpu_timing(r.cpu_timing);
    ibara::recomp::use_recompiler(play);
    play.set_eeprom(r.eeprom);
    ReplayPlayer player(r);
    while (play.frame() < g.take_frame) {
      player.apply(play);
      play.run_frame();
    }
    jit_run_here();  // a board made beside the player's, on its thread
    ibara::Machine taken(machine_->roms(), r.clock);
    try {
      taken.load_own_state(p->credit->start_state());
    } catch (const ibara::StateError &e) {
      add(std::string("its start would not load: ") + e.what());
    }
    if (taken.ram_crc() != play.ram_crc())
      add("the board's memory " + hex32(taken.ram_crc()) + " is NOT the replay's at that frame " + hex32(play.ram_crc()));
    if (g.notes.find("NOT the one plain replay") != std::string::npos) add("the run tab's list is wrong");
    const std::string note = g.notes + "took over at frame " + std::to_string(g.take_frame) +
                             " (the credit's start): " + (wrong.empty() ? "the board is the replay's own there and its "
                                                                          "picture the one the page showed"
                                                                        : "WRONG: " + wrong);
    g.notes.clear();
    step("take-over", wrong.empty(), prefix(opt_.selftest_phase) + "run.png", note);
    return true;
  });

  // practice-screen-change-run: in practice from a replay's moment, the pause's Change the start (by keys): the page
  // again on the list of replays, the replay taken over from selected and its picture shown, not a moments list of a
  // replay no longer open.
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(30));
  key_to([] { return 2; });  // Change the start
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->page() == Page::kPractice && mode_ == Mode::kMenu && !practising(); }, 20, "the page again");
  until([this] { return practice_view().replay_picture != nullptr; }, 10, "the replay's picture");
  S_.push_back(wait(30));
  S_.push_back([this, step] {
    std::string note;
    const bool shot = shoot(prefix(opt_.selftest_phase) + "change-run.png", note);
    const PracticeView v = practice_view();
    int premade = -1;
    for (size_t i = 0; i < v.replays.size(); ++i)
      if (v.replays[i].name == path_to_utf8(g.premade.filename())) premade = static_cast<int>(i);
    std::string wrong;
    auto add = [&](const std::string &w) { wrong += (wrong.empty() ? "" : "; ") + w; };
    if (ui_->page() != Page::kPractice || practising()) add("the page did NOT open again");
    if (ui_->practice_tab() != 1) add("NOT on From your run");
    if (ui_->practice_moments_open()) add("on a moments list (of a replay no longer open)");
    if (premade < 0 || ui_->practice_replay() != premade) add("the replay taken over from is NOT the one selected");
    if (!v.replay_picture) add("NO picture of the replay");
    step("change-run", wrong.empty() && shot, prefix(opt_.selftest_phase) + "change-run.png",
         wrong.empty() ? "after a take-over from a moment, Change the start opened the page on the list of replays, the "
                         "replay taken over from selected (" + std::to_string(premade + 1) + " of " +
                             std::to_string(v.replays.size()) + ") with its picture"
                       : "WRONG: " + wrong);
    return true;
  });
  key(SDL_SCANCODE_ESCAPE);  // the title menu
  until([this] { return ui_->page() == Page::kTitle && mode_ == Mode::kMenu && !practising(); }, 20, "the title menu");

  // practice-screen-told-replay and -replay-bar: a replay watched, paused, Take over here; the dialog said once is
  // said first when practice has never begun (as for a player whose first practice is from a replay).
  S_.push_back(wait(10));
  key_to([] { return 2; });  // Replays
  key(SDL_SCANCODE_RETURN);
  S_.push_back(wait(20));
  key_to([this] {
    for (size_t i = 0; i < replays_.size(); ++i)
      if (replays_[i].file == g.premade) return static_cast<int>(i);
    return -1;
  });
  key(SDL_SCANCODE_RETURN);
  until([this] { return player_.has_value() && mode_ == Mode::kGame; }, 20, "the replay");
  S_.push_back([this] {
    st_->fast_frames = 40;
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), true);
    return true;
  });
  S_.push_back([this] {
    const uint64_t want = std::min<uint64_t>(2000, g.premade_replay.frames > 200 ? g.premade_replay.frames - 200 : 1);
    return !player_ || machine_->frame() >= want;
  });
  S_.push_back([this] {
    st_->fast_frames = 0;
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), false);
    return true;
  });
  S_.push_back(wait(4));
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(20));
  S_.push_back([this] {
    g.paused_frame = machine_ ? machine_->frame() : 0;
    std::string note;
    shoot(prefix(opt_.selftest_phase) + "replay-pause.png", note);
    return true;
  });
  key_to([] { return 1; });  // Take over here
  S_.push_back([this] {
    settings_.practice_told = false;  // as for a player who has never begun practice
    return true;
  });
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->practice_telling() || practising(); }, 10, "the dialog over the pause");
  S_.push_back(wait(30));
  S_.push_back([this] {
    std::string note;
    g.told_over_pause = ui_->practice_telling() && ui_->page() == Page::kPause;
    g.began_before_told = practising();
    g.told_shot_pause = g.told_over_pause && shoot(prefix(opt_.selftest_phase) + "replay-told.png", note);
    return true;
  });
  key(SDL_SCANCODE_RETURN);  // Start practice
  until([this] { return practising() && mode_ == Mode::kGame; }, 20, "the take over");
  S_.push_back([this, step] {
    const bool ok = g.told_over_pause && g.told_shot_pause && !g.began_before_told && practising() &&
                    settings_.practice_told && rec_.casual;
    step("told-replay", ok, prefix(opt_.selftest_phase) + "replay-told.png",
         std::string(g.told_over_pause ? "with practice never begun, the replay's Take over here first said the credit "
                                         "is Casual, over its pause"
                                       : "with practice never begun, Take over here did NOT say the credit is Casual") +
             (g.began_before_told ? "; practice BEGAN before it was said" : "") + "; answered Start practice: " +
             (practising() ? "practice began" : "practice did NOT begin") +
             (settings_.practice_told ? ", the dialog's having been said kept" : ", NOT kept"));
    return true;
  });
  S_.push_back([this, step] {
    PracticeState *p = practice_.get();
    const bool ok = practising() && p && p->credit && p->credit->start_frame == g.paused_frame &&
                    p->last_take_over == g.paused_frame &&
                    rec_.practice.rfind("take over at " + std::to_string(g.paused_frame), 0) == 0 && rec_.casual;
    const std::string note =
        g.notes + "the replay paused at frame " + std::to_string(g.paused_frame) + "; Take over here " +
        (ok ? "began practice there, Casual" : "did NOT begin practice there") +
        (p && p->credit ? " (its start " + std::to_string(p->credit->start_frame) + ", \"" + rec_.practice + "\")" : "");
    g.notes.clear();
    step("replay-bar", ok, prefix(opt_.selftest_phase) + "replay-pause.png", note);
    return true;
  });

  // practice-screen-remembered: practice.txt holds what was chosen last; then read back as a new start of the program
  // reads it (the page given nothing first), with the moment set to the replay's last one: the page opens on From your
  // run, the replay selected, and its moments, once found, on that moment.
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(20));
  key_to([this] { return ui_->entries(Page::kPause) - 1; });  // Quit to menu, the last
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->page() == Page::kTitle && mode_ == Mode::kMenu && !practising(); }, 20, "the title menu");
  S_.push_back([this, id] {
    const std::filesystem::path file = game_dir(opt_.data, id) / "practice.txt";
    std::string text;
    {
      std::ifstream in(file, std::ios::binary);
      text.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    auto has = [&](const std::string &line) { return text.find("\n" + line + "\n") != std::string::npos; };
    std::string wrong;
    for (const std::string &want : {std::string("tab=1"), std::string("entry=2"),
                                    "lives=" + std::to_string(g.shown.lives.value_or(-1)),
                                    "replay=" + path_to_utf8(g.premade.filename()),
                                    "moment=" + std::to_string(g.take_frame), std::string("set=1")})
      if (!has(want)) wrong += (wrong.empty() ? "" : ", ") + want;
    g.notes = text.empty() ? "NO practice.txt; "
              : wrong.empty()
                  ? "practice.txt holds the last choice (from your run, stage 2's start, the lives chosen, the replay and "
                    "moment taken over); "
                  : "practice.txt does NOT hold " + wrong + "; ";
    // The moment remembered moved to the replay's last, so that its being found again is seen.
    const std::string from = "\nmoment=" + std::to_string(g.take_frame) + "\n";
    if (const size_t at = text.find(from); at != std::string::npos && g.last_moment) {
      text.replace(at, from.size(), "\nmoment=" + std::to_string(g.last_moment) + "\n");
      std::ofstream out(file, std::ios::binary | std::ios::trunc);
      out << text;
    }
    if (practice_) practice_->choice_loaded = false;
    ui_->set_practice_choice(PracticeChoice{});
    return true;
  });
  key_to([] { return 1; });  // Practice
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->page() == Page::kPractice && practice_ && practice_->page; }, 20, "the Practice page");
  S_.push_back(wait(20));
  S_.push_back([this] {
    const PracticeChoice &c = ui_->practice_choice();
    int premade = -1;
    if (practice_)
      for (size_t i = 0; i < practice_->replays.size(); ++i)
        if (practice_->replays[i].file.filename() == g.premade.filename()) premade = static_cast<int>(i);
    const bool ok = c.tab == 1 && c.entry == 2 && c.replay == path_to_utf8(g.premade.filename()) &&
                    c.moment == g.last_moment && premade >= 0 && ui_->practice_replay() == premade &&
                    !ui_->practice_moments_open();
    g.notes += ok ? "read back: the page opened on From your run, its replay selected; "
                  : "read back WRONG: tab " + std::to_string(c.tab) + ", entry " + std::to_string(c.entry) +
                        ", replay \"" + c.replay + "\", moment " + std::to_string(c.moment) + ", replay selected " +
                        std::to_string(ui_->practice_replay()) + " (want " + std::to_string(premade) + "); ";
    return true;
  });
  key(SDL_SCANCODE_RETURN);  // its moments
  until(
      [this] {
        if (!practice_ || !ui_->practice_moments_open()) return false;
        const int m = ui_->practice_moment();
        return m >= 0 && m < static_cast<int>(practice_->moments.size()) &&
               practice_->moments[static_cast<size_t>(m)].frame == g.last_moment;
      },
      60, "the moment remembered selected");
  S_.push_back(wait(20));
  S_.push_back([this, step] {
    std::string note;
    const bool shot = shoot(prefix(opt_.selftest_phase) + "remembered.png", note);
    const int m = ui_->practice_moment();
    const bool on = practice_ && ui_->practice_moments_open() && m >= 0 &&
                    m < static_cast<int>(practice_->moments.size()) &&
                    practice_->moments[static_cast<size_t>(m)].frame == g.last_moment;
    g.notes += on ? "its moments found, the one remembered selected (" + std::to_string(m + 1) + " of " +
                        std::to_string(practice_->moments.size()) + ", frame " + std::to_string(g.last_moment) + ")"
                  : "the moment remembered (frame " + std::to_string(g.last_moment) + ") was NOT selected";
    const bool ok = on && shot && g.notes.find("NOT") == std::string::npos && g.notes.find("WRONG") == std::string::npos &&
                    g.notes.find("NO ") == std::string::npos;
    step("remembered", ok, prefix(opt_.selftest_phase) + "remembered.png", g.notes);
    g.notes.clear();
    return true;
  });
  key(SDL_SCANCODE_ESCAPE);  // the list
  key(SDL_SCANCODE_ESCAPE);  // the title menu
  until([this] { return ui_->page() == Page::kTitle && mode_ == Mode::kMenu; }, 20, "the title menu");

  // practice-screen-pictures: the pages in both languages measured, wide and upright, and the page upright.
  S_.push_back([this, step] {
    const std::string pre = prefix(opt_.selftest_phase);
    const std::string base = pre.substr(0, pre.size() - 1);
    std::string wide, tall;
    // With a replay's moments, and the Controls page's system tab, which holds Start again's binding.
    const std::vector<std::string> pages = {"practice-stage", "practice-run", "practice-moments", "practice-told",
                                            "controls-system"};
    st_->practice_moments_shown = 0;
    st_->practice_moments_missing.clear();
    const bool wide_ok = copy_fits(pre + "copy-fits.png", wide, "copy-fits-" + base, pages);
    test_canvas_ = {1080, 1920};
    const bool tall_ok = copy_fits(pre + "copy-fits-tall.png", tall, "copy-fits-" + base + "-tall", pages);
    // The page upright as the player sees it.
    ui_->open(Page::kTitle);
    ui_->push(Page::kPractice);
    practice_open();
    PracticeChoice c = ui_->practice_choice();
    c.tab = 0;
    ui_->set_practice_choice(c);
    for (int i = 0; i < 8; ++i) {
      ui_frames_ += 600;
      render();
    }
    std::string note;
    const bool shot = shoot(pre + "stage-tall.png", note);
    practice_leave();
    test_canvas_ = {1920, 1080};
    ui_->open(Page::kTitle);
    // The moments page with its moments and picture, in each language, wide and upright.
    const bool moments = st_->practice_moments_shown == 4 && st_->practice_moments_missing.empty();
    std::string missing;
    for (const std::string &e : st_->practice_moments_missing) missing += (missing.empty() ? "" : "; ") + e;
    step("pictures", wide_ok && tall_ok && shot && moments, pre + "copy-fits.png",
         "wide: " + wide + " | upright: " + tall + (shot ? "" : " | NO upright picture of the page") +
             " | a replay's moments with the first one's picture drawn " + std::to_string(st_->practice_moments_shown) +
             " of 4 times" + (moments ? "" : " (NOT ALL: " + missing + ")"));
    return true;
  });
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

namespace {

void practice_screen_start(SelftestRun &run, int phase) {
  SelftestLog &log = run.log;
  const Options &options = run.options;
  std::error_code ec;
  const char *id = game_of(phase);
  const std::string pre = prefix(phase);
  Options o = options;
  if (phase != kPhase) {
    const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
    const std::filesystem::path zip =
        roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(id)->mame_set) + ".zip") : std::filesystem::path();
    if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
      for (const char *s : kSteps)
        log.steps.push_back({pre + s, true, "",
                             zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                                         : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms});
      return;
    }
    o.game.reset();
    o.play = id;
    o.roms = {{id, zip}};
  } else if (!options.game) {
    for (const char *s : kSteps) log.steps.push_back({pre + s, false, "", "no ROM set given"});
    return;
  }
  // A folder of its own with the game's art (cut by the group before it), the guide done.
  const std::filesystem::path d = options.data / ("selftest-" + pre.substr(0, pre.size() - 1));
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(game_dir(d, id) / "cache", ec);
  const std::filesystem::path from =
      phase == kPhase ? run.art : options.data / (phase == kBlkPhase ? "selftest-blk" : "selftest-pink");
  for (const auto &f : std::filesystem::directory_iterator(game_dir(from, id) / "cache", ec))
    if (path_to_utf8(f.path().filename()).rfind("practice-", 0) != 0)  // the practice pictures are made afresh
      std::filesystem::copy_file(f.path(), game_dir(d, id) / "cache" / f.path().filename(), ec);
  Settings set;
  set.first_run_done = true;
  save_settings(d, set);
  o.selftest_phase = phase;
  o.log = &log;
  o.data = d;
  const size_t before = log.steps.size();
  {
    App app(std::move(o));
    app.run();
  }
  for (const char *s : kSteps) {
    bool seen = false;
    for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == pre + s;
    if (!seen) log.steps.push_back({pre + s, false, "", "its start ended before this step"});
  }
}

[[maybe_unused]] const bool kGroupSteps = selftest_steps([](int p) { return p >= kPhase && p <= kPinkPhase; },
                                                        &App::group_steps<PracticeScreenSteps>);
[[maybe_unused]] const bool kGroup =
    selftest_group("practice-screen", 340, [](SelftestRun &r) { practice_screen_start(r, kPhase); });
[[maybe_unused]] const bool kBlkGroup =
    selftest_group("practice-screen-blk", 350, [](SelftestRun &r) { practice_screen_start(r, kBlkPhase); });
[[maybe_unused]] const bool kPinkGroup =
    selftest_group("practice-screen-pink", 360, [](SelftestRun &r) { practice_screen_start(r, kPinkPhase); });

}  // namespace

}  // namespace rg
