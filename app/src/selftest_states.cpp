// Save states (the first start), replays and play speed (the second start) (app_selftest.cpp).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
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
using selftest::ink_problems;
using selftest::upper;

namespace {

std::string hex32(uint32_t v) {
  char b[16];
  std::snprintf(b, sizeof b, "%08x", v);
  return b;
}

// Pixels of an upright picture that are not black.
size_t lit_pixels(const std::vector<uint32_t> &px) {
  return static_cast<size_t>(std::count_if(px.begin(), px.end(), [](uint32_t p) { return (p & 0xffffff) != 0; }));
}

}  // namespace

void App::add_states_steps() {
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
  auto press = [&](SDL_Scancode sc) {
    S_.push_back(key(sc));
    S_.push_back(wait(4));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // A slot on the States page, by Left and Right.
  auto select_slot = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(Page::kStates);
      if (ui_->page() != Page::kStates || at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, true);
        push_key(window_, at > want ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  static constexpr uint64_t kWindow = 300;
  // The RAM and the picture kWindow frames after the save, the first time (0) and after the load (1).
  auto note_window = [this](int run) {
    return [this, run] {
      const uint64_t at = st_->state_saved_at + kWindow;
      if (mode_ == Mode::kGame && machine_->frame() < at && st_->stage_frames < 3000) return false;
      st_->state_noted[run] = machine_->frame() == at;
      st_->state_ram[run] = machine_->ram_crc();
      st_->state_pic[run] = machine_->picture_crc();
      return true;
    };
  };

  // state-exact: fire held by the program through both runs (the same inputs whatever the pads do); slot 1 saved
  // from the pause menu, the board run 300 frames, then slot 1 loaded and the same 300 frames run again.
  S_.push_back([this] {
    input_.press(ibara::Button::p1_b1, true);
    return true;
  });
  select_entry(1);  // Save state
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    std::string note;
    st_->state_page_shot = ui_->page() == Page::kStates && ui_->states_saving() && shoot("state-save-page.png", note);
    return true;
  });
  select_slot(0);
  S_.push_back(key(SDL_SCANCODE_RETURN));
  // Back in play once the menu acts on the key, however long a busy computer makes that (3000 loops only against never).
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 3000; });
  S_.push_back([this] {
    // The frame the slot says it was saved at (play has gone on a loop since).
    st_->state_saved_at = mode_ == Mode::kGame && slot_heads_[0].used ? slot_heads_[0].frame : 0;
    st_->state_hud = read_hud(machine_->work_ram(), "PORTTOWN");
    st_->log->casual_before_load = rec_.casual;
    return true;
  });
  S_.push_back(note_window(0));
  S_.push_back([this] {
    // As if scores had been written since the save: a word the game leaves unused set on the board, and saved to
    // saves/. The state's older EEPROM must not be written over it after the load.
    Eeprom e = machine_->eeprom();
    for (size_t i = e.size(); i-- > 0;)
      if (e[i] == 0xffff) {
        e[i] = 0x5a5a;
        machine_->set_eeprom(e);
        save_eeprom_now();
        st_->eeprom_since = e;
        break;
      }
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // the pause menu
  S_.push_back(wait(16));
  select_entry(2);  // Load state
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  // The write runs beside the game, as long as the disk and a busy machine make it: wait for the loop to collect it
  // (not a count of frames), but no more than a minute of the clock, so a save that never ends still fails the step.
  S_.push_back([this, since = std::make_shared<std::optional<std::chrono::steady_clock::time_point>>()] {
    if (!*since) *since = std::chrono::steady_clock::now();
    const bool done = !save_job_.valid() && !ui_state().saving && !ui_->states_saving();
    return done || std::chrono::steady_clock::now() - **since > std::chrono::seconds(60);
  });
  S_.push_back(wait(4));  // the page drawn once more without the saving mark
  S_.push_back([=, this] {
    // state-slots: the Load page shows slot 1 with the picture saved; the file holds the same picture and frame. The
    // write was collected by the loop: the page is not still saving.
    std::error_code ec;
    const std::filesystem::path file = state_file(opt_.data, game_id(), 0);
    const StateHead disk = read_state_head(file);
    const StateHead &shown = slot_heads_[0];
    const size_t lit = lit_pixels(disk.picture);
    const bool collected = !save_job_.valid() && !ui_state().saving;
    const bool page = ui_->page() == Page::kStates && !ui_->states_saving() && ui_->selection(Page::kStates) == 0 &&
                      collected;
    const bool thumb = slot_tex_[0] != nullptr && disk.used && disk.picture == shown.picture && lit > 5000;
    const bool same = disk.problem.empty() && disk.frame == st_->state_saved_at && disk.game == game_id() &&
                      disk.stage == "PORTTOWN" && !disk.saved.empty();
    std::string note = std::string(page ? "Load state opened the slots, slot 1 selected, the write done"
                                        : collected ? "NOT on the Load page" : "the page STILL SAYS SAVING") +
                       "; slot 1 " + (disk.used ? "holds a state" : "is EMPTY") + " (" +
                       std::to_string(std::filesystem::file_size(file, ec)) + " bytes on disk, the machine's " +
                       std::to_string(st_->state_bytes) + " uncompressed) from frame " + std::to_string(disk.frame) +
                       " in " + (disk.stage.empty() ? "NO stage" : disk.stage) + ", saved " + disk.saved +
                       "; its thumbnail " + (thumb ? "is the picture saved (" + std::to_string(lit) + " lit pixels)"
                                                   : "is MISSING or differs") +
                       (disk.problem.empty() ? "" : "; trouble: " + disk.problem) +
                       (st_->state_error.empty() ? "" : "; error: " + st_->state_error) +
                       (st_->state_page_shot ? "" : "; NO picture of the Save page");
    const bool wrote = shoot("state-slots.png", note);
    step("state-slots", page && thumb && same && st_->state_error.empty() && st_->state_page_shot && wrote,
         "state-slots.png", note);
    return true;
  });
  select_slot(0);
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this] {
    // Loaded at the end of a loop (which let go of the program's buttons): fire held again before a frame. The load
    // waited for, however long the menu takes to act on the key, or a failure to load; 3000 loops only against never.
    if (mode_ != Mode::kGame && st_->state_error.empty() && st_->stage_frames < 3000) return false;
    input_.press(ibara::Button::p1_b1, true);
    st_->state_loaded_at = mode_ == Mode::kGame ? machine_->frame() : 0;
    st_->log->casual_after_load = rec_.casual;
    return true;
  });
  S_.push_back(note_window(1));
  S_.push_back([=, this] {
    SelfTest &t = *st_;
    const bool loaded = t.state_loaded_at != 0 && t.state_loaded_at == t.state_saved_at;
    const bool equal = t.state_ram[0] == t.state_ram[1] && t.state_pic[0] == t.state_pic[1];
    // The scores kept since the save are still in saves/, though the board went back to the state's EEPROM.
    const std::optional<Eeprom> disk = startup_eeprom();
    const bool kept = t.eeprom_since && disk && *disk == *t.eeprom_since && machine_->eeprom() != *t.eeprom_since;
    const bool ok = t.state_saved_at > 0 && t.state_hud.found && loaded && t.state_noted[0] && t.state_noted[1] &&
                    equal && kept && t.state_error.empty();
    std::string note = "saved at frame " + std::to_string(t.state_saved_at) + " in " +
                       (t.state_hud.found ? t.state_hud.stage : std::string("NO stage")) + ", fire held; frame " +
                       std::to_string(t.state_saved_at + kWindow) + ": RAM " + hex32(t.state_ram[0]) + " picture " +
                       hex32(t.state_pic[0]) + (t.state_noted[0] ? "" : " (NOT at that frame)") + "; loaded back " +
                       (loaded ? "to the same frame" : "to frame " + std::to_string(t.state_loaded_at)) +
                       ", 300 frames later: RAM " + hex32(t.state_ram[1]) + " picture " + hex32(t.state_pic[1]) +
                       (t.state_noted[1] ? "" : " (NOT at that frame)") + (equal ? ": the same" : ": DIFFERENT") +
                       (kept ? "; saves/eeprom.nv still holds what was written after the save (the board's older "
                               "EEPROM from the state was not written over it)"
                             : "; saves/eeprom.nv did NOT keep what was written after the save") +
                       (t.state_error.empty() ? "" : "; error: " + t.state_error);
    step("state-exact", ok, "", note);
    // The casual mark the loaded credit shows over play, for casual-flag (the second start).
    std::string shot_note;
    const bool wrote = mode_ == Mode::kGame && shoot("casual-mark.png", shot_note);
    st_->log->casual_note = std::string(wrote ? "the loaded credit's play shows its mark (casual-mark.png)"
                                              : "NO picture of the play after the load") +
                            shot_note;
    input_.press(ibara::Button::p1_b1, false);
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // the pause menu again, now saying the credit is casual
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    std::string note;
    shoot("pause-casual.png", note);  // for a person to look at
    return true;
  });
}

void App::add_replay_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto press = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(4));
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };

  // replays-page: Replays on the title lists the first start's credit, with its last picture.
  select_entry(2);  // Replays
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    st_->replay_index = -1;
    for (size_t i = 0; i < replays_.size(); ++i)
      if (!st_->log->first_replay.empty() && replays_[i].file == st_->log->first_replay)
        st_->replay_index = static_cast<int>(i);
    return true;
  });
  S_.push_back([this] {
    const int want = st_->replay_index, at = ui_->selection(Page::kReplays);
    if (want < 0 || at == want || ui_->page() != Page::kReplays) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
      push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
    }
    return false;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const int i = st_->replay_index;
    const ReplayEntry *e = i >= 0 ? &replays_[static_cast<size_t>(i)] : nullptr;
    const bool page = ui_->page() == Page::kReplays;
    const bool listed = e && e->problem.empty() && e->head.credit && e->head.frames > kPlayShotFrame &&
                        e->head.stage == "PORTTOWN" && e->head.casual;
    const bool picture = replay_tex_ != nullptr && replay_tex_for_ == i;
    std::string note = std::string(page ? "Replays on the title menu" : "NOT on the Replays page") + " lists " +
                       std::to_string(replays_.size()) + " replay(s); the first start's credit " +
                       (e ? "is there: " + std::to_string(e->head.frames) + " frames (" + shown_length(e->head.seconds()) +
                                "), " + (e->head.stage.empty() ? "NO stage" : e->head.stage) + ", score " +
                                std::to_string(e->head.score) + (e->head.casual ? ", marked casual" : ", NOT casual") +
                                (e->problem.empty() ? "" : ", trouble: " + e->problem)
                          : "is NOT there (" + path_to_utf8(st_->log->first_replay) + ")") +
                       "; its last picture " + (picture ? "is shown" : "is NOT shown") +
                       (st_->log->replays_empty_shown ? "; before it, the first start showed the page empty"
                                                      : "; the first start did NOT show the page empty");
    // In English for the gate's picture, in Japanese (as this start is set) beside it.
    const std::string keep = language();
    set_language("en");
    const bool wrote = shoot("replays-page.png", note);
    set_language("ja");
    std::string ja_note;
    shoot("replays-page-japanese.png", ja_note);
    set_language(keep);
    step("replays-page", page && listed && picture && st_->log->replays_empty_shown && wrote, "replays-page.png", note);
    return true;
  });
  // replay-exact: Enter plays it on a board of its own, fast-forwarded (Insert held) to the end.
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
  S_.push_back([this] { return (mode_ == Mode::kGame && player_) || st_->stage_frames > 30; });
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_INSERT, true);
    return true;
  });
  S_.push_back([this] {
    // 30 loops with fast-forward held: three of the board's frames a loop.
    if (st_->stage_frames == 0) st_->replay_ff_from = machine_->frame();
    st_->replay_fast_seen = st_->replay_fast_seen || fast_;
    if (st_->stage_frames < 30 && player_ && !replay_done_) return false;
    st_->replay_ff_ran = machine_->frame() - st_->replay_ff_from;
    return true;
  });
  S_.push_back([this] {
    // A picture of it playing once the stage is on screen.
    if (player_ && !replay_done_ && machine_->frame() < kPlayShotFrame) return false;
    std::string note;
    st_->replay_play_shot = mode_ == Mode::kGame && shoot("replay-playing.png", note);
    push_key(window_, SDL_SCANCODE_INSERT, false);
    return true;
  });
  // Escape pauses the replay (its own pause menu); Resume, and fast-forward again to the end.
  press(SDL_SCANCODE_ESCAPE);
  S_.push_back([this] {
    st_->paused_frame = machine_->frame();
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    std::string note;
    st_->replay_paused = ui_->page() == Page::kPause && machine_->frame() == st_->paused_frame &&
                         ui_->selection(Page::kPause) == 0 && shoot("replay-pause.png", note);
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_INSERT, true);
    return true;
  });
  S_.push_back([this] { return replay_done_ || !player_; });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    push_key(window_, SDL_SCANCODE_INSERT, false);
    Replay file;
    const std::string err = st_->log->first_replay.empty() ? "no replay" : load_replay(st_->log->first_replay, file);
    const bool ended = replay_done_ && ui_->page() == Page::kReplayEnd;
    const bool same = err.empty() && st_->replay_end_frame == file.frames && st_->replay_end_ram == file.end_ram &&
                      st_->replay_end_picture == file.end_picture;
    const bool fast = st_->replay_fast_seen && st_->replay_ff_ran == 90;
    std::string note = std::string(ended ? "the replay played to its end" : "the replay did NOT end") + " at frame " +
                       std::to_string(st_->replay_end_frame) + " of " + std::to_string(file.frames) + ": RAM " +
                       hex32(st_->replay_end_ram) + " picture " + hex32(st_->replay_end_picture) + ", the first start's run ended with " +
                       hex32(file.end_ram) + " " + hex32(file.end_picture) + (same ? " (the same)" : " (DIFFERENT)") +
                       "; it holds " + std::to_string(file.inputs.size()) + " inputs and a state load; Insert ran " +
                       std::to_string(st_->replay_ff_ran) + " frames in 30 loops (want 90)" +
                       (replay_exact_ ? "; the end page says it matched" : "; the end page says it DIFFERS") +
                       (err.empty() ? "" : "; " + err) + (st_->replay_play_shot ? "" : "; NO picture of it playing") +
                       (st_->replay_paused ? "; Escape paused it on its own menu and Resume went on"
                                           : "; Escape did NOT pause it");
    const bool wrote = shoot("replay-end.png", note);
    step("replay-exact", ended && same && replay_exact_ && fast && st_->replay_play_shot && st_->replay_paused && wrote,
         "replay-end.png", note);
    return true;
  });
  select_entry(2);  // Back to replays (after The rank's story)
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([this] { return !player_ || st_->stage_frames > 10; });
  press(SDL_SCANCODE_ESCAPE);  // the title menu
  S_.push_back(wait(10));
}

void App::add_speed_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto press = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(4));
  };
  // Frames run over `loops` loops, into `out`.
  auto count_frames = [&](int loops, uint64_t SelfTest::*out) {
    S_.push_back([this, loops, out] {
      if (st_->stage_frames == 0) st_->speed_from = machine_->frame();
      if (st_->stage_frames < static_cast<uint64_t>(loops)) return false;
      (*st_).*out = machine_->frame() - st_->speed_from;
      return true;
    });
  };

  // casual-flag: the first start's credit was marked casual by its state load (and the mark shown, the replay it
  // left marked); the credit after Quit to menu, and this start's fresh credit, are plain.
  S_.push_back([=, this] {
    const SelftestLog &log = *st_->log;
    const bool fresh = mode_ == Mode::kGame && rec_.credit && !rec_.casual;
    const bool ok = !log.casual_before_load && log.casual_after_load && log.casual_replay_marked &&
                    !log.casual_after_quit && fresh && log.casual_note.find("NO picture") == std::string::npos;
    step("casual-flag", ok, "casual-mark.png",
         std::string("the first start's credit was ") + (log.casual_before_load ? "ALREADY casual" : "plain") +
             " before its state load, " + (log.casual_after_load ? "casual" : "NOT casual") + " after it; " +
             log.casual_note + "; its replay " + (log.casual_replay_marked ? "is marked casual" : "is NOT marked casual") +
             "; after Quit to menu the next credit " + (log.casual_after_quit ? "WAS STILL casual" : "was plain") +
             "; this start's fresh credit " + (fresh ? "is plain" : "is NOT plain (or none began)"));
    st_->casual_before_slow = rec_.casual;
    return true;
  });
  // slow-motion: Delete halves the board's rate (a frame every other loop here) and marks the credit casual; again,
  // the rate is back.
  press(SDL_SCANCODE_DELETE);
  S_.push_back([this] {
    st_->slow_on = slow_;
    st_->casual_after_slow = rec_.casual;
    return true;
  });
  count_frames(40, &SelfTest::slow_ran);
  S_.push_back([this] {
    std::string note;
    st_->slow_shot = slow_ && shoot("slow-motion.png", note);
    return true;
  });
  press(SDL_SCANCODE_DELETE);
  S_.push_back([this] {
    st_->slow_off = !slow_;
    return true;
  });
  count_frames(20, &SelfTest::normal_ran);
  S_.push_back([=, this] {
    const SelfTest &t = *st_;
    const bool ok = t.slow_on && t.slow_ran == 20 && t.slow_off && t.normal_ran == 20 && !t.casual_before_slow &&
                    t.casual_after_slow && t.slow_shot;
    step("slow-motion", ok, "slow-motion.png",
         std::string("Delete ") + (t.slow_on ? "turned slow motion on" : "did NOT turn slow motion on") + ": " +
             std::to_string(t.slow_ran) + " frames in 40 loops (want 20); the credit " +
             (t.casual_after_slow && !t.casual_before_slow ? "became casual" : "did NOT become casual") +
             "; Delete again " + (t.slow_off ? "turned it off" : "did NOT turn it off") + ": " +
             std::to_string(t.normal_ran) + " frames in 20 loops (want 20)" + (t.slow_shot ? "" : "; NO picture"));
    // The credit made plain again, as a fresh one is, so that frame advance's own marking is seen.
    rec_.casual = false;
    return true;
  });
  // frame-advance: End stops the board; each press after runs one frame; Delete carries on in slow motion, and
  // Delete again at the board's rate.
  press(SDL_SCANCODE_END);
  S_.push_back([this] {
    st_->step_on = stepping_;
    st_->casual_after_step = rec_.casual;
    return true;
  });
  count_frames(20, &SelfTest::step_still);
  S_.push_back([this] {
    st_->speed_from = machine_->frame();
    return true;
  });
  press(SDL_SCANCODE_END);
  press(SDL_SCANCODE_END);
  press(SDL_SCANCODE_END);
  S_.push_back([this] {
    st_->step_ran = machine_->frame() - st_->speed_from;
    std::string note;
    st_->step_shot = stepping_ && shoot("frame-advance.png", note);
    return true;
  });
  // From the pause menu: End runs one frame and keeps the board stopped.
  press(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(10));
  S_.push_back([this] {
    st_->speed_from = mode_ == Mode::kMenu && ui_->page() == Page::kPause ? machine_->frame() : 0;
    return true;
  });
  press(SDL_SCANCODE_END);
  S_.push_back([this] {
    st_->step_from_pause = st_->speed_from && mode_ == Mode::kGame && stepping_ && machine_->frame() == st_->speed_from + 1;
    return true;
  });
  press(SDL_SCANCODE_DELETE);  // slow motion, from frame advance
  press(SDL_SCANCODE_DELETE);  // and the board's rate
  count_frames(20, &SelfTest::normal_ran);
  S_.push_back([=, this] {
    const SelfTest &t = *st_;
    const bool resumed = !stepping_ && !slow_ && t.normal_ran == 20;
    const bool ok = t.step_on && t.step_still == 0 && t.step_ran == 3 && t.casual_after_step && t.step_from_pause &&
                    resumed && t.step_shot;
    step("frame-advance", ok, "frame-advance.png",
         std::string("End ") + (t.step_on ? "stopped the board" : "did NOT stop the board") + ": " +
             std::to_string(t.step_still) + " frames in 20 loops (want 0); three presses ran " +
             std::to_string(t.step_ran) + " frames (want 3); the credit " +
             (t.casual_after_step ? "became casual" : "did NOT become casual") + "; on the pause menu End " +
             (t.step_from_pause ? "ran one frame and kept the board stopped" : "did NOT run exactly one frame") +
             "; Delete twice " +
             (resumed ? "brought back the board's rate (20 frames in 20 loops)"
                      : "did NOT bring back the board's rate (" + std::to_string(t.normal_ran) + " frames in 20 loops)") +
             (t.step_shot ? "" : "; NO picture"));
    return true;
  });
}

}  // namespace rg
