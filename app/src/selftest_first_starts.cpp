// The first starts' script (the groups `base` and `first-starts`, app_selftest.cpp): each start's setup, the first
// start's guide and play, the second's and third's, and the start with no set given; then the steps other groups
// registered for the start's phase (selftest_groups.h).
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
using selftest::ink_problems;
using selftest::upper;

void App::selftest_begin() {
  st_ = std::make_unique<SelfTest>();
  SelfTest &t = *st_;
  t.log = opt_.log;
  t.out = *opt_.selftest;
  t.started_ns = t.moved_ns = t.stage_ns = SDL_GetTicksNS();
  t.started_cpu = thread_cpu_seconds();
  input_.virtual_pads_only();
  // The first two starts' pictures and measures of the screen beside the game are of the side panels alone; the
  // fifth start shows the gadgets.
  // Their credits follow scenarios/coin-start.toml frame by frame, as MAME's interpreter times it (the reference): what
  // the play screen shows at a given frame (the credit count or INSERT COIN, which the game alternates) depends on it.
  if (opt_.selftest_phase <= 2) {
    settings_.gadget_layout = GadgetLayout::kOff;
    settings_.cpu_cache_timing = false;
  }
  // A virtual gamepad walks the menus and presses fire, so the pad path is driven as well as the keyboard's.
  SDL_VirtualJoystickDesc desc;
  SDL_INIT_INTERFACE(&desc);
  desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
  desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
  desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
  desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
  desc.name = "Rose Garden self-test pad";
  t.pad_id = SDL_AttachVirtualJoystick(&desc);
  if (t.pad_id) t.pad = SDL_OpenJoystick(t.pad_id);

  auto &S_ = t.script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  // Building blocks: each returns true when its stage is done.
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto keys = [&](SDL_Scancode sc, int n) {
    for (int i = 0; i < n; ++i) {
      S_.push_back(key(sc));
      S_.push_back(wait(4));
    }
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
  // Up or Down on the keyboard until the list's selection is the entry wanted (one press every few loops).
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
  auto art_ready = [this] {
    // The menus' pictures need the art: the board waits with them (only here; a player's board starts at once).
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  };
  auto art_note = [this] {
    return std::to_string(st_->art_pieces) + " art pieces " + (st_->art_from_cache ? "from the cache" : "cut from video RAM") +
           (st_->art_problem.empty() ? "" : " (" + st_->art_problem + ")");
  };

  if (opt_.selftest_phase == 1) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      std::string note = art_note();
      const bool page_ok = ui_->page() == Page::kWelcome;
      const size_t all_pieces = game_ ? game_->art.pieces.size() : 0;
      const bool ok = page_ok && mode_ == Mode::kMenu && art_.ok() && all_pieces > 0 && st_->art_pieces == all_pieces;
      note = std::string(page_ok ? "the guide opens on Welcome" : "NOT on Welcome") + "; " + note;
      // The pieces as cut, for a person to look at (not checked by the gate).
      std::error_code ec;
      std::filesystem::create_directories(st_->out / "art", ec);
      for (const auto &[name, im] : st_->art_set.pieces) {
        std::vector<uint8_t> rgb(static_cast<size_t>(im.w) * im.h * 3);
        for (size_t i = 0; i < im.px.size(); ++i) {
          const uint32_t p = im.px[i];
          const bool on = p >> 24;
          const bool check = ((i % static_cast<size_t>(im.w)) / 8 + (i / static_cast<size_t>(im.w)) / 8) % 2;
          rgb[i * 3 + 0] = on ? static_cast<uint8_t>(p >> 16) : (check ? 70 : 40);
          rgb[i * 3 + 1] = on ? static_cast<uint8_t>(p >> 8) : (check ? 70 : 40);
          rgb[i * 3 + 2] = on ? static_cast<uint8_t>(p) : (check ? 90 : 60);
        }
        write_png(st_->out / "art" / (name + ".png"), rgb, im.w, im.h);
      }
      const bool wrote = shoot("first-run-welcome.png", note);
      step("first-run-welcome", ok && wrote, "first-run-welcome.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle));
    // Its set came on the command line, as the launcher gives one: the next page is the screen's, step 2 of 3.
    S_.push_back([=, this] {
      std::string note;
      st_->guide_pages = {Page::kWelcome, ui_->page()};
      st_->guide_steps = guide_header();
      st_->guide_shot = shoot("guide-skips-rom-page.png", note);
      return true;
    });
    S_.push_back(wait(10));
    S_.push_back(key(SDL_SCANCODE_RIGHT));  // turned right: the preview turns with it
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      std::string note;
      const Settings disk = settings_on_disk(opt_.data);
      const bool ok = ui_->page() == Page::kOrientation && settings_.rotation == 90 && disk.rotation == 90;
      note = std::string(ui_->page() == Page::kOrientation ? "on the screen page" : "NOT on the screen page") +
             "; Right chose " + std::to_string(settings_.rotation) + " degrees, settings.toml holds " +
             std::to_string(disk.rotation) + "; the preview shows " + (game_drawn_ ? "the game" : "the title art");
      const bool wrote = shoot("first-run-orientation.png", note);
      step("first-run-orientation", ok && wrote, "first-run-orientation.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_LEFT));  // back to upright for the game's own checks
    S_.push_back(wait(4));
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const std::string padname = input_.pad_name();
      const bool ok = ui_->page() == Page::kControlsIntro && settings_.rotation == 0 && !padname.empty();
      std::string note = std::string(ui_->page() == Page::kControlsIntro ? "on the controls page" : "NOT on it") +
                         "; the pad shown: " + (padname.empty() ? "NONE" : padname) + "; rotation back to " +
                         std::to_string(settings_.rotation);
      const bool wrote = shoot("first-run-controls.png", note);
      step("first-run-controls", ok && wrote, "first-run-controls.png", note);
      st_->guide_pages.push_back(ui_->page());
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));  // Finish
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const Settings disk = settings_on_disk(opt_.data);
      const bool ok = mode_ == Mode::kMenu && ui_->page() == Page::kTitle && disk.first_run_done && art_.ok() &&
                      ui_->selection(Page::kTitle) == 0;
      std::string note = std::string(ui_->page() == Page::kTitle ? "the guide ends on the title menu" : "NOT on the title") +
                         "; settings.toml " + (disk.first_run_done ? "records" : "does NOT record") +
                         " the guide as done; " + art_note();
      const bool wrote = shoot("title-menu.png", note);
      step("title-menu", ok && wrote, "title-menu.png", note);
      return true;
    });
    S_.push_back([=, this] {
      const std::vector<Page> want = {Page::kWelcome, Page::kOrientation, Page::kControlsIntro};
      const std::vector<std::string> steps = {"1", upper(tr(S::kStepWelcome)), "2", upper(tr(S::kStepScreen)),
                                              "3", upper(tr(S::kStepControls))};
      const bool pages = st_->guide_pages == want && ui_->page() == Page::kTitle;
      std::string head;
      for (const std::string &w : st_->guide_steps) head += (head.empty() ? "" : " ") + w;
      step("guide-skips-rom-page", pages && st_->guide_steps == steps && st_->guide_shot, "guide-skips-rom-page.png",
           std::string("the set given on the command line: the guide went ") +
               (pages ? "Welcome, Screen, Controls and on to the title menu" : "ANOTHER way than Welcome, Screen, Controls") +
               "; its steps read \"" + head + "\"" + (st_->guide_steps == steps ? "" : " (NOT those three)"));
      return true;
    });
    S_.push_back([=, this] {
      std::string note;
      const bool ok = type_specimen("type-game-glyphs.png", note);
      step("type-game-glyphs", ok, "type-game-glyphs.png", note);
      return true;
    });
    S_.push_back([=, this] {
      std::string note;
      const bool ok = type_descenders("type-descenders.png", note);
      step("type-descenders", ok, "type-descenders.png", note);
      return true;
    });
    S_.push_back([=, this] {
      std::string note;
      const bool ok = title_both_languages("type-title-menu.png", note);
      step("type-title-menu", ok, "type-title-menu.png", note);
      return true;
    });
    // menu-navigation: the pad moves down to Settings, enters it, and leaves it again.
    pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    S_.push_back([this] {
      st_->nav_selection = ui_->selection(Page::kTitle);
      return true;
    });
    pad(SDL_GAMEPAD_BUTTON_SOUTH);
    S_.push_back(wait(20));
    S_.push_back([this] {
      st_->entered_settings = ui_->page() == Page::kSettings;
      return true;
    });
    pad(SDL_GAMEPAD_BUTTON_EAST);
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const bool moved = st_->nav_selection == 4, entered = st_->entered_settings;
      const bool left = ui_->page() == Page::kTitle && ui_->selection(Page::kTitle) == 4;
      std::string note = "four d-pad presses moved the selection to " + std::to_string(st_->nav_selection) +
                         " (Settings is 4); A " + (entered ? "entered Settings" : "did NOT enter Settings") +
                         "; B " + (left ? "left it, back on the title with Settings selected" : "did NOT return") +
                         "; last device: " + (ui_->last_device() == Device::kPad ? "pad" : "NOT the pad");
      const bool wrote = shoot("menu-navigation.png", note);
      step("menu-navigation", moved && entered && left && ui_->last_device() == Device::kPad && wrote,
           "menu-navigation.png", note);
      return true;
    });
    // game-select: Back from the title goes up to the game-select level.
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const bool ok = ui_->page() == Page::kGameSelect && ui_->depth() == 1 && games().size() == 3 &&
                      &games()[static_cast<size_t>(ui_->selection(Page::kGameSelect))] == game_;
      std::string note = std::string(ui_->page() == Page::kGameSelect ? "Back on the title opened the game select"
                                                                      : "NOT on the game select") +
                         ", " + std::to_string(games().size()) + " cards, the selected one is " +
                         games()[static_cast<size_t>(ui_->selection(Page::kGameSelect))].title_en;
      const bool wrote = shoot("game-select.png", note);
      step("game-select", ok && wrote, "game-select.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));  // into Ibara's menu
    S_.push_back(wait(6));
    // Back to the games with one game's set alone, there and back (title-games-entry, selftest_select.cpp, reports it).
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(12));
    S_.push_back([this] {
      size_t sets = 0;
      for (const auto &[id, path] : settings_.rom_set) sets += !path.empty();
      st_->log->one_set_games = sets == 1 && ui_->page() == Page::kGameSelect && mode_ == Mode::kMenu && !quit_;
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(6));
    S_.push_back([this] {
      SelftestLog &log = *st_->log;
      const bool back = ui_->page() == Page::kTitle && game_ == &default_game();
      log.one_set_note = std::string("with Ibara's set alone Back ") +
                         (log.one_set_games ? "opened the game select" : "did NOT open the game select") +
                         (back ? " and Back again returned" : " and Back again did NOT return");
      log.one_set_games = log.one_set_games && back;
      return true;
    });
    // Replays before any credit was played: the empty page (replays-page, the second start, reports it).
    select_entry(2);
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle));
    S_.push_back([this] {
      std::string note;
      st_->log->replays_empty_shown =
          ui_->page() == Page::kReplays && replays_.empty() && shoot("replays-empty.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(6));
    select_entry(0);  // to Play
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(2));
    S_.push_back([this] { return mode_ == Mode::kGame; });
    // The game runs: the frames are counted by the machine from here (selftest_after_frame).
    S_.push_back([this] { return machine_ && machine_->frame() > kPlayShotFrame; });
    add_display_steps();
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // Escape opens the pause menu
    S_.push_back(wait(30));
    S_.push_back([this] {
      st_->paused_frame = machine_->frame();
      return true;
    });
    S_.push_back(wait(30));
    S_.push_back([=, this] {
      const bool frozen = machine_->frame() == st_->paused_frame;
      // The right side shows the stage and the score the game shows: found without knowing the stage, they must
      // equal what a search for stage 1's name finds.
      const HudText known = read_hud(machine_->work_ram(), "PORTTOWN");
      const bool hud_ok = known.found && hud_.found && hud_.stage == "PORTTOWN" && hud_.score1 == known.score1 &&
                          hud_.score1 > 0 && hud_.top == known.top;
      const bool ok = ui_->page() == Page::kPause && mode_ == Mode::kMenu && frozen && hud_ok;
      std::string note = std::string(ui_->page() == Page::kPause ? "Escape opened the pause menu" : "NO pause menu") +
                         "; the board " + (frozen ? "stays at frame " + std::to_string(st_->paused_frame)
                                                  : "KEPT RUNNING") +
                         " behind it; beside it the stage " + (hud_.stage.empty() ? "NOT FOUND" : hud_.stage) +
                         ", score " + std::to_string(hud_.score1) + ", top " + std::to_string(hud_.top) +
                         (hud_ok ? " (as the game's texts say)" : " (the game's texts say " + known.stage + " " +
                                                                     std::to_string(known.score1) + "; around: " +
                                                                     hud_.around.substr(0, 60) + ")");
      const bool wrote = shoot("pause-menu.png", note);
      step("pause-menu", ok && wrote, "pause-menu.png", note);
      return true;
    });
    add_controls_steps();
    add_states_steps();
    select_entry(4);  // to Settings
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(4));
    S_.push_back([this] {  // to the Sound page, whichever page it opened on
      if (ui_->page() != Page::kSettings) return false;
      if (ui_->tab() == 1) return true;
      push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, true);
      push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, false);
      return false;
    });
    keys(SDL_SCANCODE_LEFT, 3);  // master volume 80 -> 65
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const Settings disk = settings_on_disk(opt_.data);
      const std::string shown = ui_->row_value(S::kMasterVolume);
      const bool ok = ui_->page() == Page::kSettings && ui_->tab() == 1 && settings_.master_volume == 65 &&
                      disk.master_volume == 65 && shown == "65%";
      st_->log->volume_written = disk.master_volume;
      std::string note = std::string(ui_->page() == Page::kSettings && ui_->tab() == 1 ? "the Sound page"
                                                                                        : "NOT the Sound page") +
                         "; three presses of Left set the master volume to " + std::to_string(settings_.master_volume) +
                         " (shown " + shown + "), settings.toml holds " + std::to_string(disk.master_volume);
      const bool wrote = shoot("settings-sound.png", note);
      step("settings-sound", ok && wrote, "settings-sound.png", note);
      return true;
    });
    keys(SDL_SCANCODE_E, 3);   // System
    select_entry(5);  // About and licences
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle + 12));
    S_.push_back([=, this] {
      const std::string &legal = ui_->legal_text();
      const bool texts = legal.find("SDL") != std::string::npos && legal.find("zlib") != std::string::npos &&
                         legal.find("BSD 3-Clause License") != std::string::npos &&
                         legal.find("Noto") != std::string::npos && legal.find("miniz") != std::string::npos;
      const bool ok = ui_->page() == Page::kAbout && ui_->tab() == 4 && texts;
      std::string note = std::string(ui_->page() == Page::kAbout ? "System > About and licences" : "NOT on About") +
                         "; " + std::to_string(legal.size()) + " characters of THIRD_PARTY.md and LICENSE" +
                         (texts ? ", naming SDL (zlib), miniz, Noto and the BSD 3-Clause licence"
                                : ", NOT the expected licences");
      const bool wrote = shoot("settings-system-about.png", note);
      step("settings-system-about", ok && wrote, "settings-system-about.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // back to System
    S_.push_back(wait(4));
    select_entry(2);  // Check for updates now: its note, for the picture of the page
    S_.push_back(wait(kSettle));
    S_.push_back([this] {
      std::string note;
      shoot("settings-system.png", note);  // looked at, not a step of its own
      return true;
    });
    select_entry(0);  // Language
    S_.push_back([this] {  // Right, through Auto and the files found, to 日本語
      if (language() == "ja" && settings_.language == "ja") return true;
      if (st_->stage_frames > 40) return true;  // title-menu-japanese reports it
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, SDL_SCANCODE_RIGHT, true);
        push_key(window_, SDL_SCANCODE_RIGHT, false);
      }
      return false;
    });
    S_.push_back(wait(4));
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the pause menu
    S_.push_back(wait(4));
    select_entry(6);  // Quit to menu
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const Settings disk = settings_on_disk(opt_.data);
      // Every Japanese word the program has, in each face it may be set in.
      std::string missing;
      const std::string keep = language();
      set_language("ja");
      for (int i = 0; i < static_cast<int>(S::kCount); ++i)
        for (const Weight w : {Weight::kRegular, Weight::kBold, Weight::kDisplay})
          for (const char c : text_.missing_glyphs(tr(static_cast<S>(i)), w))
            if (missing.find(c) == std::string::npos) missing += c;
      set_language(keep);
      // The picture differs from the English one where the words are.
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      render();
      const bool read = read_canvas(rgb, w, h);
      present();
      float diff = 0;
      if (read && st_->title_w == w && st_->title_h == h && !st_->title_rgb.empty()) {
        const int x0 = 150, y0 = 400, bw = 700, bh = 520;
        diff = mean_abs_diff(blocks(rgb, w, x0, y0, bw, bh, 70, 52), blocks(st_->title_rgb, w, x0, y0, bw, bh, 70, 52));
      }
      const bool ok = ui_->page() == Page::kTitle && language() == "ja" && disk.language == "ja" &&
                      missing.empty() && diff > 1.0f && text_.ok();
      char d[32];
      std::snprintf(d, sizeof d, "%.1f", diff);
      std::string note = std::string(ui_->page() == Page::kTitle ? "Quit to menu reached the title" : "NOT on the title") +
                         " in " + (language() == "ja" ? "Japanese" : "NOT Japanese") + " (settings.toml: " +
                         (disk.language == "ja" ? "ja" : "en") + "); every Japanese string's glyphs " +
                         (missing.empty() ? "are in all three faces" : "MISSING: " + missing) +
                         "; the menu's words differ from the English picture by " + d + " on average";
      const bool wrote = read && write_png(st_->out / "title-menu-japanese.png", rgb, w, h);
      step("title-menu-japanese", ok && wrote, "title-menu-japanese.png", note);
      return true;
    });
    S_.push_back([this] {
      // For casual-flag and replay-exact (the second start): the credit just ended left a replay, marked casual by
      // its state load; the board behind the title begins plain.
      SelftestLog &log = *st_->log;
      log.casual_after_quit = rec_.casual;
      log.first_replay = last_replay_;
      Replay r;
      log.casual_replay_marked = !last_replay_.empty() && load_replay(last_replay_, r).empty() && r.casual;
      return true;
    });
    select_entry(5);  // Quit, from the menu: the program must end by itself from here
    S_.push_back(key(SDL_SCANCODE_RETURN));
  } else if (opt_.selftest_phase == 2) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const bool ok = ui_->page() == Page::kTitle && settings_.first_run_done;
      std::string note = std::string(ui_->page() == Page::kTitle ? "the second start opens on the title menu"
                                                                 : "the second start does NOT open on the title") +
                         ", not the guide; " + art_note();
      const bool wrote = shoot("first-run-once.png", note);
      step("first-run-once", ok && art_.ok() && st_->art_from_cache && wrote, "first-run-once.png", note);
      // eeprom-roundtrip: what the first start saved as it ended is what this one started from.
      const SelftestLog &log = *st_->log;
      const size_t written = log.saved_at_exit ? static_cast<size_t>(std::count_if(
                                                     log.saved_at_exit->begin(), log.saved_at_exit->end(),
                                                     [](uint16_t v) { return v != 0xffff; }))
                                               : 0;
      const bool same = log.saved_at_exit && st_->eeprom_at_start && *log.saved_at_exit == *st_->eeprom_at_start;
      step("eeprom-roundtrip", same && written > 0, "",
           std::string(log.saved_at_exit ? "ibara/saves/eeprom.nv written as the first start ended"
                                         : "NOTHING saved at the first start's end") +
               "; the second start's board started from " + (same ? "the same EEPROM" : "a DIFFERENT EEPROM") +
               "; the game wrote " + std::to_string(written) + " of 256 words");
      return true;
    });
    add_replay_steps();
    select_entry(4);  // Settings
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(4));
    S_.push_back([this] {
      if (ui_->page() != Page::kSettings) return false;
      if (ui_->tab() == 1) return true;
      push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, true);
      push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, false);
      return false;
    });
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const int want = st_->log->volume_written;
      const float gain = audio_.ui_gain(), expect = (want / 100.0f) * (want / 100.0f);
      const bool ok = want == 65 && settings_.master_volume == want && ui_->row_value(S::kMasterVolume) == "65%" &&
                      std::abs(gain - expect) < 1e-3f;
      char g[64];
      std::snprintf(g, sizeof g, "%.4f (want %.4f)", gain, expect);
      std::string note = "the first start wrote " + std::to_string(want) + "; this start read " +
                         std::to_string(settings_.master_volume) + " from settings.toml and set the sound's gain to " +
                         g;
      const bool wrote = shoot("setting-persists.png", note);
      step("setting-persists", ok && wrote, "setting-persists.png", note);
      // rebind-persists: the first start rebound player 1's Shot to K, saw K press the game's shot input and Z no
      // longer press it; this start read the binding back from settings.toml and gives it to the input.
      const SelftestLog &log = *st_->log;
      const Binding &shot = settings_.controls.bind[bind_index(0, Act::kA)];
      const bool read = shot.keys == std::vector<std::string>{"K"} && input_.controls() == settings_.controls;
      step("rebind-persists", log.rebind_drives_port && read, "",
           log.rebind_note + "; the second start read Shot's keys back as [" +
               (shot.keys.empty() ? std::string() : shot.keys[0]) + (shot.keys.size() > 1 ? ", ..." : "") + "]" +
               (input_.controls() == settings_.controls ? " and plays with them" : ", NOT given to the input"));
      return true;
    });
    add_free_play_steps();
    add_speed_steps();
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == 3) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      // Prepared by run_selftest: saves/eeprom.nv as the first versions kept it, holding the first start's EEPROM.
      const SelftestLog &log = *st_->log;
      const std::filesystem::path old = legacy_eeprom_path(opt_.data), now = eeprom_path(opt_.data, "ibara");
      std::error_code ec;
      const bool gone = !std::filesystem::exists(old, ec);
      const bool there = std::filesystem::is_regular_file(now, ec);
      const bool used = log.saved_at_exit && st_->eeprom_at_start && *st_->eeprom_at_start == *log.saved_at_exit;
      const bool ok = gone && there && used && log.first_start_per_game && ui_->page() == Page::kTitle;
      std::string note = std::string(gone ? "saves/eeprom.nv moved away" : "saves/eeprom.nv STILL there") + "; " +
                         (there ? "ibara/saves/eeprom.nv holds it" : "NO ibara/saves/eeprom.nv") + "; the board " +
                         (used ? "started from it" : "did NOT start from it") + "; the first start kept its EEPROM " +
                         (log.first_start_per_game ? "in ibara/saves alone" : "NOT in ibara/saves alone");
      const bool wrote = shoot("data-per-game.png", note);
      step("data-per-game", ok && wrote, "data-per-game.png", note + "; " + art_note());
      return true;
    });
    add_launcher_steps();
    // copy-fits: every page's words, in both languages, measured where they were drawn.
    S_.push_back([=, this] {
      std::string note;
      const bool ok = copy_fits("copy-fits.png", note);
      step("copy-fits", ok, "copy-fits.png", note);
      return true;
    });
    S_.push_back(wait(4));
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == kArtSelftestPhase) {
    // art-cache-kept (the group `base`, which every other waits for): Ibara's art cut from the board's video RAM, every
    // piece, and kept in the cache, where the next start reads back the same pixels. The other groups copy it from here.
    S_.push_back(art_ready);
    S_.push_back([=, this] {
      const std::filesystem::path cache = game_dir(opt_.data, "ibara") / "cache";
      const size_t all = game_ ? game_->art.pieces.size() : 0;
      ArtSet back;
      const bool read = game_ && read_art_cache(cache, *game_, back);
      size_t same = 0;
      for (const auto &[name, im] : st_->art_set.pieces) {
        const auto it = back.pieces.find(name);
        same += it != back.pieces.end() && it->second.w == im.w && it->second.h == im.h && it->second.px == im.px;
      }
      const bool ok = art_.ok() && !st_->art_from_cache && all > 0 && st_->art_pieces == all && read &&
                      back.pieces.size() == all && same == all;
      step("art-cache-kept", ok, "",
           art_note() + " (" + std::to_string(all) + " in the recipe); the cache " +
               (read ? "read back " + std::to_string(back.pieces.size()) + " pieces, " + std::to_string(same) +
                           " of them pixel for pixel as cut"
                     : std::string("could NOT be read back")));
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == kGadgetSelftestPhase) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    add_gadget_steps();
  } else if (opt_.selftest_phase == kPlayGadgetSelftestPhase) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    add_play_gadget_steps();
  } else if (opt_.selftest_phase == 4) {
    S_.push_back(wait(30));
    S_.push_back([=, this] {
      const bool ok = mode_ == Mode::kMessage && !machine_ && message_.title == tr(S::kNoSetTitle) && message_fit_ &&
                      text_.ok();
      std::string note = std::string(mode_ == Mode::kMessage ? "without --game the program shows: " + message_.title
                                                             : "NO message screen") +
                         (message_fit_ ? "; everything fits above the keys" : "; it does NOT fit");
      const bool wrote = shoot("no-romset-screen.png", note);
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      const std::string trouble = read_canvas(rgb, w, h) ? board_problems(rgb, w, h, message_, false) : "no picture";
      // The picture is named here, not as the step's: the gate takes one of so few colours for a blank.
      step("no-romset-screen", ok && wrote && trouble.empty(), "",
           note + (trouble.empty() ? "" : "; " + trouble) + " (no-romset-screen.png)");
      return true;
    });
    // Its keys: F opens the picker for a folder, Enter the one for a zip (the self-test lets each be).
    S_.push_back(key(SDL_SCANCODE_F));
    S_.push_back(wait(6));
    S_.push_back([this] {
      st_->first_pick_for = st_->picks == 1 ? st_->last_pick_for : -1;
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(6));
    S_.push_back([this] {
      const bool folder = st_->first_pick_for == static_cast<int>(PickFor::kRomFolder);
      const bool zip = st_->picks == 2 && st_->last_pick_for == static_cast<int>(PickFor::kRomZip);
      SelftestLog::Step &s = st_->log->steps.back();
      s.ok = s.ok && folder && zip && mode_ == Mode::kMessage;
      s.note += std::string("; F opened ") + (folder ? "the folder picker" : "NOT the folder picker") +
                ", Enter " + (zip ? "the zip picker" : "NOT the zip picker");
      return true;
    });
    add_before_rom_steps();  // selftest_before_rom.cpp
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // Esc on the message screen ends the program
  }
  // The other groups' starts: the steps their files registered for this phase (selftest_groups.h).
  add_registered_steps(*this, opt_.selftest_phase);
}

namespace {

// `base`: what the other groups read, alone: the art.
[[maybe_unused]] const bool kBase = selftest_group("base", 10, [](SelftestRun &r) {
  r.fresh("selftest-art");
  save_settings(r.art, r.guided);
  r.failed_start = r.start(kArtSelftestPhase, r.art, true);
});

// `first-starts`: the program's first four starts, one after another (each reads what the one before left).
[[maybe_unused]] const bool kFirstStarts = selftest_group("first-starts", 20, [](SelftestRun &r) {
  std::error_code ec;
  SelftestLog &log = r.log;
  const std::filesystem::path &first = r.first;
  r.fresh("selftest-run");
  if (r.failed_start = r.start(1, first, true); r.failed_start != 0) return;
  // What title-games-entry (the group `select`) needs of this start.
  std::ofstream(r.one_set, std::ios::binary) << (log.one_set_games ? "1" : "0") << log.one_set_note;
  r.start(2, first, true);
  {
    // A data folder as the first versions left it: the EEPROM in saves/, nothing else but what this start needs to
    // skip the guide, and the art.
    const std::filesystem::path legacy = r.with_art_from(first, "selftest-legacy");
    std::filesystem::create_directories(legacy / "saves", ec);
    std::filesystem::copy_file(eeprom_path(first, "ibara"), legacy_eeprom_path(legacy), ec);
    save_settings(legacy, r.guided);
    // The first start kept its EEPROM under ibara/saves, never in saves/.
    log.first_start_per_game = std::filesystem::is_regular_file(eeprom_path(first, "ibara")) &&
                               !std::filesystem::exists(legacy_eeprom_path(first));
    r.start(3, legacy, true);
  }
  // No set given, and Ibara's to choose on the screen that asks for one.
  const std::filesystem::path noset = r.with_art_from(first, "selftest-noset");
  log.pick_set = *r.options.game;
  r.start(4, noset, false);
  log.pick_set.clear();
});

}  // namespace

}  // namespace rg
