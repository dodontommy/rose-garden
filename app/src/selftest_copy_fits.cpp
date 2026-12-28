// copy-fits (app_selftest.cpp): every page, dialog, message screen and first-run step drawn in English and in
// Japanese, every line of words measured (selftest::ink_problems).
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
#include "practice_state.h"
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

// `s` cut to `n` code points or so, for a note.
std::string short_text(const std::string &s, size_t n = 36) {
  size_t i = 0, count = 0;
  while (i < s.size() && count < n) {
    next_code_point(s, i);
    ++count;
  }
  return i < s.size() ? s.substr(0, i) + "…" : s;
}

bool contains(const SDL_FRect &outer, const SDL_FRect &r, float tol) {
  return r.x >= outer.x - tol && r.y >= outer.y - tol && r.x + r.w <= outer.x + outer.w + tol &&
         r.y + r.h <= outer.y + outer.h + tol;
}

}  // namespace

// What is wrong with the words drawn on one picture (`w` x `h`): each problem in words (selftest_util.h).
std::vector<std::string> selftest::ink_problems(const std::vector<InkBox> &boxes, int w, int h) {
  std::vector<std::string> out;
  const SDL_FRect screen{0, 0, static_cast<float>(w), static_cast<float>(h)};
  std::vector<SDL_FRect> seen(boxes.size());
  std::vector<bool> shown(boxes.size(), true);
  for (size_t i = 0; i < boxes.size(); ++i) {
    const InkBox &b = boxes[i];
    SDL_FRect v = b.ink;
    if (b.clip) {
      SDL_FRect cut{};
      if (!SDL_GetRectIntersectionFloat(&b.ink, &b.clip_rect, &cut)) {
        shown[i] = false;  // scrolled out of its list: not on screen
        continue;
      }
      // Every clip is a scrolling list's window: a line partly above or below it is scrolled, as a list is; one cut
      // at its side does not fit.
      const float l = b.clip_rect.x, r = b.clip_rect.x + b.clip_rect.w;
      if (b.ink.x < l - 1 || b.ink.x + b.ink.w > r + 1)
        out.push_back("\"" + short_text(b.text) + "\" is cut by its list's side");
      v = cut;
    }
    seen[i] = v;
    if (!contains(screen, v, 0)) out.push_back("\"" + short_text(b.text) + "\" runs off the screen");
    else if (!b.region.empty() && !contains(b.region_rect, v, 1))
      out.push_back("\"" + short_text(b.text) + "\" runs out of " + b.region);
  }
  for (size_t i = 0; i < boxes.size(); ++i) {
    for (size_t j = i + 1; j < boxes.size(); ++j) {
      if (!shown[i] || !shown[j]) continue;
      const SDL_FRect &a = seen[i], &c = seen[j];
      // The same words a few pixels apart: a line and its shadow.
      if (boxes[i].text == boxes[j].text && std::abs(a.x - c.x) <= 4 && std::abs(a.y - c.y) <= 4) continue;
      SDL_FRect both{};
      if (SDL_GetRectIntersectionFloat(&a, &c, &both) && both.w > 1 && both.h > 1)
        out.push_back("\"" + short_text(boxes[i].text) + "\" overlaps \"" + short_text(boxes[j].text) + "\"");
    }
  }
  return out;
}

using selftest::ink_problems;

// A key of the keyboard named in `text` as a whole word, or empty (selftest_util.h).
std::string selftest::key_named(const std::string &text) {
  static const char *kKeys[] = {"Enter", "Esc", "Escape", "Tab", "Backspace", "PgUp", "PgDn", "Page Up", "Page Down",
                                "Ctrl", "Cmd", "Shift", "Space", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9",
                                "F10", "F11", "F12", "Del", "Insert", "Alt"};
  if (text == tr(S::kSharedEnterCode)) return {};  // the code's tab, "Enter a code": a verb
  auto word = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
  for (const char *k : kKeys) {
    const std::string key = k;
    for (size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + 1)) {
      const bool before = at == 0 || !word(text[at - 1]);
      const bool after = at + key.size() >= text.size() || !word(text[at + key.size()]);
      if (before && after) return key;
    }
  }
  return {};
}

bool App::copy_fits(const std::string &file, std::string &note, const std::string &dir,
                    const std::vector<std::string> &only) {
  // What the pages need that this start may not have: two replays (one plain, one casual) and a used save-state
  // slot, an update offered. Put back at the end.
  const std::vector<ReplayEntry> keep_replays = replays_;
  const auto keep_heads = slot_heads_;
  const std::optional<Release> keep_offered = offered_;
  const std::string keep_lang = language();
  const int keep_tab = ui_->tab(), keep_ctl_tab = ui_->controls_tab();
  const bool keep_saving = ui_->states_saving();
  const Mode keep_mode = mode_;
  const int keep_game = ui_->selection(Page::kGameSelect);
  std::vector<ReplayEntry> fake(2);
  for (size_t i = 0; i < fake.size(); ++i) {
    Replay &r = fake[i].head;
    r.game = game_ ? game_->id : "ibara";
    r.recorded = i == 0 ? "2026-12-19T21:47:05" : "2026-12-18T09:03:41";
    r.frames = i == 0 ? 3073 : 41870;
    r.stage = "PORTTOWN";
    r.score = i == 0 ? 10240 : 4837150;
    r.casual = i == 1;
    r.credit = true;
  }
  slot_heads_[0].used = true;
  slot_heads_[0].saved = "2026-12-19T21:44:12";
  slot_heads_[0].stage = "PORTTOWN";
  slot_heads_[0].score = 2600;
  slot_heads_[0].casual = false;
  offered_ = Release{"99.1.0", "x"};
  const GameData keep_gd = gd_;
  // The panel keeps its words from when it opened: made again in the language drawn, with the refusal of a file of
  // the wrong size as its last outcome.
  auto gd_words = [this] {
    refresh_game_data(0);
    gd_.message = format(tr(S::kGdImportWrongSize), {"eeprom", "1,000", "512"});
    gd_.message_bad = true;
  };

  struct Shot {
    std::string name;
    std::function<void()> setup;
    Page list = Page::kTitle;  // its entries are each selected in turn (and measured)
    bool every = false;
    std::function<void()> after;  // undoes what the setup left that the next page must not see
  };
  auto ui = [this](Page p) { return [this, p] { ui_->open(p); }; };
  auto over_pause = [this](Page p) {
    return [this, p] {
      ui_->open(Page::kPause);
      ui_->push(p);
    };
  };
  std::vector<Shot> shots = {
      {"first-run-welcome", ui(Page::kWelcome)},
      {"first-run-romset", ui(Page::kRomCheck)},
      {"first-run-screen", ui(Page::kOrientation), Page::kOrientation, true},
      {"first-run-controls", ui(Page::kControlsIntro)},
      {"game-select", ui(Page::kGameSelect), Page::kGameSelect, true},
      {"title", ui(Page::kTitle), Page::kTitle, true},
      {"pause", ui(Page::kPause), Page::kPause, true},
  };
  const char *tabs[6] = {"display", "sound", "controls", "game", "system", "gadgets"};
  for (int t = 0; t < 6; ++t)
    shots.push_back({std::string("settings-") + tabs[t],
                     [this, t, over_pause] {
                       over_pause(Page::kSettings)();
                       ui_->set_tab(t);
                     },
                     Page::kSettings, true});
  for (const int t : {0, 3, 5})  // the rows behind More
    shots.push_back({std::string("settings-") + tabs[t] + "-more",
                     [this, t, over_pause] {
                       over_pause(Page::kSettings)();
                       ui_->set_tab(t);
                       ui_->set_more(true);
                     },
                     Page::kSettings, true, [this] { ui_->set_more(false); }});
  shots.push_back({"about", [this, over_pause] {
                     over_pause(Page::kSettings)();
                     ui_->set_tab(4);
                     ui_->push(Page::kAbout);
                   }});
  const char *ctl[3] = {"player1", "player2", "system"};
  for (int t = 0; t < 3; ++t)
    shots.push_back({std::string("controls-") + ctl[t],
                     [this, t, over_pause] {
                       over_pause(Page::kControls)();
                       ui_->set_controls_tab(t);
                     },
                     Page::kControls, true});
  shots.push_back({"states-save", [this, over_pause] {
                     over_pause(Page::kStates)();
                     ui_->set_states_saving(true);
                   },
                   Page::kStates, true});
  shots.push_back({"states-load", [this, over_pause] {
                     over_pause(Page::kStates)();
                     ui_->set_states_saving(false);
                   },
                   Page::kStates, true});
  shots.push_back({"replays", [this, fake] {
                     replays_ = fake;
                     ui_->open(Page::kTitle);
                     ui_->push(Page::kReplays);
                   },
                   Page::kReplays, true});
  shots.push_back({"replays-empty", [this] {
                     replays_.clear();
                     ui_->open(Page::kTitle);
                     ui_->push(Page::kReplays);
                   }});
  shots.push_back({"records", [this] {
                     ui_->open(Page::kTitle);
                     ui_->push(Page::kRecords);
                   },
                   Page::kRecords, true});
  if (game_ && practice_game(game_->id)) {
    // The Practice page: from a stage (each row), from your own run (the replays, or the panel with none), and the
    // dialog said before the first start.
    auto practice_page = [this](int tab) {
      return [this, tab] {
        ui_->open(Page::kTitle);
        ui_->push(Page::kPractice);
        if (!practice_ || !practice_->page) practice_open();
        PracticeChoice c = ui_->practice_choice();
        c.tab = tab;
        ui_->set_practice_choice(c);
        if (tab == 1) practice_replay_picture(ui_->practice_replay());  // as practice_tick shows it
      };
    };
    shots.push_back({"practice-stage", practice_page(0), Page::kPractice, true});
    shots.push_back({"practice-run", practice_page(1), Page::kPractice, true});
    // A replay's moments, found, the first one's picture made (each moment selected in turn). Only where asked for by
    // name (the practice-screen groups): it plays the replay through to find them.
    if (std::find(only.begin(), only.end(), "practice-moments") != only.end())
      shots.push_back({"practice-moments",
                     [this, practice_page] {
                       practice_page(1)();
                       if (const std::string e = practice_moments_now(0, 60); e.empty())
                         ++st_->practice_moments_shown;
                       else
                         st_->practice_moments_missing.push_back(e);
                     },
                     Page::kPractice, true, [this] { practice_leave(); }});
    shots.push_back({"practice-told",
                     [this, practice_page] {
                       practice_page(0)();
                       ui_->show_practice_told(true);
                     },
                     Page::kTitle, false, [this] {
                       ui_->show_practice_told(false);
                       practice_leave();
                     }});
    // Challenges, only where asked for by name (the challenges groups, which have some in the folder): the tab (each
    // challenge's card, and the file's row), the page that makes one (each row's note), and the end of a try while
    // one has just ended (it is drawn from the try's own state).
    auto asked = [&only, this](const char *name) {
      return (st_ && st_->every_page) || std::find(only.begin(), only.end(), name) != only.end();
    };
    if (asked("practice-challenges"))
      shots.push_back({"practice-challenges", practice_page(2), Page::kPractice, true, [this] { practice_leave(); }});
    if (asked("challenge-make"))
      shots.push_back({"challenge-make",
                       [this, practice_page] {
                         practice_page(0)();
                         render();  // the page as the menus are told it, before the one that makes a challenge opens
                         ui_->open_challenge_make();
                       },
                       Page::kChallengeMake, true, [this] { practice_leave(); }});
    if (asked("challenge-end") && practice_ && practice_->challenge_ended)
      shots.push_back({"challenge-end", ui(Page::kChallengeEnd), Page::kChallengeEnd, true});
  }
  // The replay board's pages and Share, made up (nothing asked of the board): only where asked for by name, or every
  // page asked for (the handheld group).
  auto asked_page = [&only, this](const char *name) {
    return (st_ && st_->every_page) || std::find(only.begin(), only.end(), name) != only.end();
  };
  if (asked_page("board-list")) {
    auto board_rows = [this](bool run) {
      BoardView v;
      const char *names[] = {"MMMMMMMMMMMMMMMMMMMMMMMM", "rose", "Sakura_2005", "WWWWWWWWWWWWWWWW", "kuro", "ibara-fan"};
      for (int i = 0; i < 20; ++i) {
        BoardRowView r;
        r.code = "HJKM5" + std::to_string(100 + i);
        r.name = names[i % 6];
        r.state = i % 7 == 3 ? "waiting" : "checked";
        r.listed = r.state == "checked";
        r.score = r.listed ? 98765430 - 1234567LL * i : -1;
        r.stage = r.listed ? 5 - i % 5 : -1;
        r.continues = r.listed ? i % 3 : -1;
        r.frames = 150000 - 3000 * static_cast<uint64_t>(i);
        r.day = "2026-12-23";
        v.rows.push_back(r);
      }
      v.more = true;
      if (run) {
        v.run_in = true;
        v.run = v.rows[0];
        v.run_length = shown_length(150.4);
      }
      board_view_ = v;
    };
    shots.push_back({"board-list", [this, board_rows] {
                       board_rows(false);
                       ui_->open(Page::kTitle);
                       ui_->set_board_tab(0);
                       ui_->push(Page::kBoard);
                       ui_->set_board_row(1);
                     },
                     Page::kTitle, false, [this] { board_view_ = BoardView{}; }});
    shots.push_back({"board-run", [this, board_rows] {
                       board_rows(true);
                       ui_->open(Page::kTitle);
                       ui_->set_board_tab(0);
                       ui_->push(Page::kBoard);
                       ui_->push(Page::kBoardRun);
                     },
                     Page::kTitle, false, [this] { board_view_ = BoardView{}; }});
    shots.push_back({"board-code", [this] {
                       board_view_ = BoardView{};
                       ui_->open(Page::kTitle);
                       ui_->push(Page::kBoard);
                       ui_->set_board_tab(2);
                       ui_->set_board_typed_code("HJKM5");
                     },
                     Page::kTitle, false, [this] { ui_->set_board_tab(0); }});
    // The list of what can be done with a replay, and the same as it asks before a deletion.
    for (const bool asks : {false, true})
      shots.push_back({asks ? "replay-list-delete" : "replay-list", [this, fake, asks] {
                         replays_ = fake;
                         ui_->open(Page::kTitle);
                         ui_->push(Page::kReplays);
                         ui_->set_selection(Page::kReplays, 0);
                         render();
                         ui_->nav(Nav::kAlt, ui_->last_device());
                         if (!asks) return;
                         ui_->nav(Nav::kUp, ui_->last_device());
                         ui_->nav(Nav::kConfirm, ui_->last_device());
                       },
                       Page::kTitle, false, [this] { ui_->open(Page::kTitle); }});
    // Share over the replays page: what sharing means (said once), then the name asked for.
    for (const bool told : {false, true})
      shots.push_back({told ? "share-name" : "share-tell", [this, fake, told] {
                         replays_ = fake;
                         board_view_ = BoardView{};
                         settings_.share_told = told;
                         ui_->open(Page::kTitle);
                         ui_->push(Page::kReplays);
                         ui_->set_selection(Page::kReplays, 0);
                         render();  // the page told of the replays before Share is asked of it
                         ui_->nav(Nav::kAlt, ui_->last_device());
                         ui_->nav(Nav::kConfirm, ui_->last_device());
                       },
                       Page::kTitle, false, [this] { ui_->open(Page::kTitle); }});
  }
  shots.push_back({"replay-end", ui(Page::kReplayEnd), Page::kReplayEnd, true});
  shots.push_back({"restarting", ui(Page::kRestarting)});
  shots.push_back({"game-data", [this, gd_words] {
                     ui_->open(Page::kGameSelect);
                     ui_->set_selection(Page::kGameSelect, 0);
                     ui_->push(Page::kGameData);
                     gd_words();
                   },
                   Page::kGameData, true});
  // Sets given at start that are not right: the cards of a game that has a good one and of a game with none, and the
  // panel that says what is wrong.
  auto given_bad = [this] {
    const RomProblem crc{"u24", RomProblem::Kind::kBadCrc, 0x1fdb1005, 0xee5e585d};
    refused_sets_["ibara"] = {"C:\\Games\\Arcade\\roms\\old\\ibara.zip", {crc}};
    refused_sets_["ibarablk"] = {"C:\\Games\\Arcade\\roms\\ibarablk (1).zip",
                                 {{"ibarablk_u4", RomProblem::Kind::kMissing}, crc}};
  };
  auto none_bad = [this] { refused_sets_.clear(); };
  shots.push_back({"game-select-bad-set", [this, given_bad] {
                     given_bad();
                     ui_->open(Page::kGameSelect);
                     ui_->set_selection(Page::kGameSelect, 1);
                   },
                   Page::kGameSelect, true, none_bad});
  shots.push_back({"game-data-bad-set", [this, given_bad] {
                     given_bad();
                     ui_->open(Page::kGameSelect);
                     ui_->set_selection(Page::kGameSelect, 1);
                     ui_->push(Page::kGameData);
                     gd_ = GameData{};
                     refresh_game_data(1);
                     show_refused_set(1);
                   },
                   Page::kGameData, true, none_bad});
  shots.push_back({"game-data-ask", [this, gd_words] {
                     ui_->open(Page::kGameSelect);
                     ui_->set_selection(Page::kGameSelect, 0);
                     ui_->push(Page::kGameData);
                     gd_words();
                     ui_->ask_import(format(tr(S::kGdImportAskBody), {"C:\\MAME\\nvram\\ibara\\eeprom",
                                                                      "eeprom.nv.20261219-214412.bak"}));
                   },
                   Page::kGameData, true, [this] { ui_->back(); }});  // the question let be
  shots.push_back({"update", [this] {
                     ui_->open(Page::kTitle);
                     ui_->offer_update();
                   },
                   Page::kUpdate, true});
  const std::string set_path = opt_.game ? shown_path(*opt_.game) : std::string("C:\\Games\\roms\\ibara.zip");
  shots.push_back({"message-no-set", [this] {
                     mode_ = Mode::kMessage;
                     message_ = no_rom_set_message();
                     if (ui_->pad_in_use()) use_pad_keys(message_);  // as App::show_message makes it
                   }});
  shots.push_back({"message-bad-set", [this, set_path] {
                     mode_ = Mode::kMessage;
                     RomProblem other{"ibara_u4", RomProblem::Kind::kMissingOther};
                     other.other = "ibarablk_u4";
                     // Named as the set check names another game: its title and its MAME set, which ends in a
                     // bracket of its own.
                     other.game_en = "Ibara Kuro Black Label (MAME ibarablk)";
                     other.game_ja = "鋳薔薇 黒 ブラックレーベル（MAME ibarablk）";
                     RomProblem size{"u2", RomProblem::Kind::kWrongSize, 1000, 138412032};
                     RomProblem crc{"u23", RomProblem::Kind::kBadCrc, 0x1fdb1005, 0xee5e585d};
                     RomProblem gone{"u24", RomProblem::Kind::kMissing};
                     message_ = bad_rom_set_message(set_path, {other, size, crc, gone});
                     if (ui_->pad_in_use()) use_pad_keys(message_);
                   }});
  shots.push_back({"message-reading", [this, set_path] {
                     mode_ = Mode::kMessage;
                     message_ = reading_message(set_path, &default_game(),
                                                {RomMark::kOk, RomMark::kReading, RomMark::kUnread, RomMark::kUnread});
                     if (ui_->pad_in_use()) use_pad_keys(message_);
                   }});

  if (!only.empty() && !(st_ && st_->every_page))
    shots.erase(std::remove_if(shots.begin(), shots.end(),
                               [&](const Shot &s) { return std::find(only.begin(), only.end(), s.name) == only.end(); }),
                shots.end());
  std::error_code ec;
  std::filesystem::create_directories(st_->out / dir, ec);
  InkLog &log = ink_log();
  std::vector<std::string> problems;
  size_t pictures = 0, measured = 0, lines = 0, thin = 0, written = 0;
  float least_cap = 1e9f;  // the smallest capitals drawn
  std::string thin_pages;
  // A contact sheet: each page's two pictures at a quarter size, two pages a row.
  const int cw = canvas_w_ / 4, ch = canvas_h_ / 4, per_row = 2;
  const int sheet_rows = static_cast<int>((shots.size() + per_row - 1) / per_row);
  std::vector<uint8_t> sheet(static_cast<size_t>(cw * 2 * per_row) * ch * sheet_rows * 3, 20);
  const int sheet_w = cw * 2 * per_row;
  for (size_t si = 0; si < shots.size(); ++si) {
    const Shot &shot = shots[si];
    std::vector<uint8_t> pics[2];
    int pw = 0, ph = 0;
    for (int li = 0; li < 2; ++li) {
      const char *lang = li == 0 ? "en" : "ja";
      set_language(lang);
      mode_ = Mode::kMenu;
      ui_->set_time(ui_now());
      shot.setup();
      const int n = shot.every ? std::max(1, ui_->entries(shot.list)) : 1;
      const int first = shot.every ? ui_->selection(shot.list) : 0;
      // Each entry selected in turn (its note shown), the one the page opened on last, for the picture.
      for (int k = 0; k <= n; ++k) {
        if (shot.every && k < n) ui_->set_selection(shot.list, k);
        if (shot.every && k == n) ui_->set_selection(shot.list, first);
        if (!shot.every && k < n) continue;
        // Seconds on, drawn a few times: every entrance has ended and every glide (eased by the frame's time, at
        // most a tenth of a second a frame) has arrived.
        for (int settle = 0; settle < 8; ++settle) {
          ui_frames_ += 600;
          render();
        }
        log.boxes.clear();
        log.regions.clear();
        log.on = true;
        render();
        log.on = false;
        ++measured;
        lines += log.boxes.size();
        std::vector<std::string> found = ink_problems(log.boxes, canvas_w_, canvas_h_);
        // On a small screen (the handheld group): no words smaller than the capitals asked for, and while a pad is in
        // use no help line that names a key of the keyboard.
        for (const InkBox &b : log.boxes) {
          if (st_ && st_->least_cap > 0 && b.cap > 0 && b.cap < st_->least_cap - 0.25f) {
            char c[96];
            std::snprintf(c, sizeof c, "\" its capitals %.1f px high", b.cap);
            found.push_back("\"" + short_text(b.text) + c);
          }
          least_cap = b.cap > 0 ? std::min(least_cap, b.cap) : least_cap;
          if (st_ && st_->pad_words && shot.name.rfind("controls-", 0) != 0)
            if (const std::string k = selftest::key_named(b.text); !k.empty())
              found.push_back("\"" + short_text(b.text) + "\" names the key " + k + " with a pad in use");
        }
        for (const std::string &p : found) {
          const std::string where = shot.name + " (" + lang + (shot.every && k < n ? ", entry " + std::to_string(k + 1) : "") + ")";
          const std::string line = where + ": " + p;
          if (std::find(problems.begin(), problems.end(), line) == problems.end()) problems.push_back(line);
        }
        if (k == n) {
          // A page with next to no words measured is a page the measure did not see.
          if (log.boxes.size() < 2) {
            ++thin;
            thin_pages += " " + shot.name + "/" + lang;
          }
          if (read_canvas(pics[li], pw, ph)) ++pictures;
        }
      }
      if (shot.after) shot.after();
    }
    if (pics[0].empty() || pics[1].empty()) continue;
    std::vector<uint8_t> both(static_cast<size_t>(pw) * 2 * ph * 3);
    for (int y = 0; y < ph; ++y)
      for (int li = 0; li < 2; ++li)
        std::copy_n(&pics[li][static_cast<size_t>(y) * pw * 3], static_cast<size_t>(pw) * 3,
                    &both[(static_cast<size_t>(y) * pw * 2 + static_cast<size_t>(li) * pw) * 3]);
    written += write_png(st_->out / dir / (shot.name + ".png"), both, pw * 2, ph);
    // Into the sheet: each picture averaged down by 4.
    const int ox = static_cast<int>(si % per_row) * cw * 2, oy = static_cast<int>(si / per_row) * ch;
    for (int li = 0; li < 2; ++li)
      for (int y = 0; y < ch && y * 4 + 3 < ph; ++y)
        for (int x = 0; x < cw && x * 4 + 3 < pw; ++x)
          for (int c = 0; c < 3; ++c) {
            int sum = 0;
            for (int dy = 0; dy < 4; ++dy)
              for (int dx = 0; dx < 4; ++dx)
                sum += pics[li][(static_cast<size_t>(y * 4 + dy) * pw + static_cast<size_t>(x * 4 + dx)) * 3 + c];
            sheet[(static_cast<size_t>(oy + y) * sheet_w + static_cast<size_t>(ox + li * cw + x)) * 3 + c] =
                static_cast<uint8_t>(sum / 16);
          }
  }
  const bool sheet_ok = write_png(st_->out / file, sheet, sheet_w, ch * sheet_rows);
  {
    std::ofstream list(st_->out / dir / "problems.txt", std::ios::binary);
    for (const std::string &p : problems) list << p << "\n";
  }
  present();

  // As it was: the language, the tabs, the records, the game select.
  set_language(keep_lang);
  replays_ = keep_replays;
  slot_heads_ = keep_heads;
  gd_ = keep_gd;
  offered_ = keep_offered;
  mode_ = keep_mode;
  ui_->set_tab(keep_tab);
  ui_->set_controls_tab(keep_ctl_tab);
  ui_->set_states_saving(keep_saving);
  ui_->set_time(ui_now());
  ui_->open(Page::kGameSelect);
  ui_->set_selection(Page::kGameSelect, keep_game);

  const size_t want = shots.size() * 2;
  note = std::to_string(shots.size()) + " pages, dialogs, message screens and first-run steps in English and Japanese (" +
         std::to_string(pictures) + " of " + std::to_string(want) + " pictured, " + std::to_string(written) +
         " side-by-side pictures in " + dir + "/); " + std::to_string(measured) + " drawings with each entry selected, " +
         std::to_string(lines) + " lines of text measured; ";
  if (st_ && st_->least_cap > 0 && least_cap < 1e8f) {
    char c[96];
    std::snprintf(c, sizeof c, "the smallest capitals %.1f px high (%.0f at the least); ", least_cap, st_->least_cap);
    note += c;
  }
  if (problems.empty()) {
    note += "none runs off the screen, out of its list or panel, or into another";
  } else {
    note += std::to_string(problems.size()) + " PROBLEMS: ";
    for (size_t i = 0; i < problems.size() && i < 12; ++i) note += (i ? "; " : "") + problems[i];
    if (problems.size() > 12) note += "; ...";
  }
  if (thin) note += "; pages with next to no words measured:" + thin_pages;
  if (!sheet_ok) note += "; the contact sheet could not be written";
  return problems.empty() && thin == 0 && pictures == want && written == shots.size() && sheet_ok;
}

}  // namespace rg
