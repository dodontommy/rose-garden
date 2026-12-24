// The third start's launcher steps (app_selftest.cpp): the idle loop, the language files, the update offer, the game
// data panel.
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

void App::add_launcher_steps() {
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
  // Real time from here (the loop sleeps in the idle tests, so loops are not a clock).
  auto mark = [this] {
    return [this] {
      st_->wait_t0 = SDL_GetTicksNS();
      return true;
    };
  };
  auto until = [this](std::function<bool()> done, double seconds) {
    return [this, done, seconds] {
      return done() || SDL_GetTicksNS() - st_->wait_t0 > static_cast<uint64_t>(seconds * 1e9);
    };
  };
  auto read_bytes = [](const std::filesystem::path &p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<char>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  };
  auto eeprom_bytes = [](const Eeprom &e) {
    std::vector<char> b;
    for (const uint16_t w : e) {
      b.push_back(static_cast<char>(w & 0xff));
      b.push_back(static_cast<char>(w >> 8));
    }
    return b;
  };
  // The idle loop is on (as for a player) and nothing is left to settle: no input's redraws, no note fading, nothing
  // easing, and no work under way on a thread (the art, a check, a picker, the update, a card, a screenshot, a state),
  // whose result would wake the menu, rightly, on whatever turn a busy computer finishes it.
  auto settled = [this] {
    const uint64_t now = SDL_GetTicksNS();
    const bool threads_idle = !art_job_.running() && !check_job_.valid() && !pick_ && !update_.running() &&
                              !cards_.busy() && shot_jobs_.empty() && !save_job_.valid() && !offer_;
    return now > redraw_until_ns_ + 300'000'000ull && (note_.empty() || now - note_ns_ > 3'200'000'000ull) &&
           !ui_->animating(ui_now()) && threads_idle;
  };
  // What the idle seconds' pictures were drawn for, and the events that came, as said in a note; and whether every
  // picture was drawn for something from outside the self-test, which sends nothing in them: an event (a key, the
  // window, a pad), or a thread's result.
  auto wake_note = [this](bool &outside) {
    std::string s;
    bool any = false, all_outside = true;
    for (const auto &[why, n] : wake_counts_) {
      s += (s.empty() ? "" : ", ") + why + " " + std::to_string(n);
      if (why.rfind("event ", 0) == 0) continue;
      any = true;
      all_outside = all_outside && (why == "input" || why == "the art" || why == "a card's art" ||
                                    why == "a picker, a check or the update" || why == "the session note");
    }
    outside = any && all_outside;
    return s;
  };

  // idle-redraw: the title menu, the board at rest where it takes a coin. Over three seconds with nothing pressed the
  // program draws next to nothing and the loop sleeps; a key press draws again at once.
  S_.push_back([this] {
    return ui_->page() == Page::kTitle && machine_ && machine_->frame() >= boot_hold_frame();
  });
  if (const char *m = SDL_getenv("ROSEGARDEN_MEASURE_IDLE"); m && *m) {
    // The CPU the menu takes over ten idle seconds: the loop as it was (every loop drawn, the board running behind
    // the menu, paced to a 60 Hz display), then as it is (findings.md).
    S_.push_back([this] {
      legacy_loop_ = true;
      st_->idle_test = true;
      st_->cpu0 = process_cpu_seconds();
      st_->idle_draws0 = draws_;
      st_->wait_t0 = SDL_GetTicksNS();
      return true;
    });
    S_.push_back([this] { return SDL_GetTicksNS() - st_->wait_t0 >= 10'000'000'000ull; });
    S_.push_back([this] {
      st_->cpu_before = process_cpu_seconds() - st_->cpu0;
      st_->cpu_draws_before = draws_ - st_->idle_draws0;
      legacy_loop_ = false;
      return true;
    });
    S_.push_back(settled);
    S_.push_back([this] {
      st_->cpu0 = process_cpu_seconds();
      st_->idle_draws0 = draws_;
      st_->wait_t0 = SDL_GetTicksNS();
      return true;
    });
    S_.push_back([this] { return SDL_GetTicksNS() - st_->wait_t0 >= 10'000'000'000ull; });
    S_.push_back([this] {
      st_->cpu_after = process_cpu_seconds() - st_->cpu0;
      st_->cpu_draws_after = draws_ - st_->idle_draws0;
      char b[256];
      std::snprintf(b, sizeof b,
                    "title menu, 10 idle seconds: before %.2f s CPU, %llu frames drawn; after %.2f s CPU, %llu frames "
                    "drawn",
                    st_->cpu_before, static_cast<unsigned long long>(st_->cpu_draws_before), st_->cpu_after,
                    static_cast<unsigned long long>(st_->cpu_draws_after));
      st_->cpu_note = b;
      std::ofstream(st_->out / "idle-cpu.txt") << b << "\n";
      return true;
    });
  }
  S_.push_back([this] {
    st_->idle_test = true;
    return true;
  });
  // Three idle seconds, once settled. A window whose pictures were all drawn for something from outside (the PC sent
  // the hidden window an event, say: a busy one sends them at its own moments) is measured again, three windows at
  // most; a picture drawn for anything else (motion, a note, the game), or too many loops, fails at once.
  S_.push_back([=, this] {
    constexpr int kTries = 3;
    if (!st_->idle_watching) {
      if (!settled()) return false;
      st_->idle_watching = true;
      ++st_->idle_try;
      st_->idle_draws0 = draws_;
      st_->idle_frame0 = machine_->frame();
      st_->idle_loops0 = ui_frames_;
      st_->idle_quiet0 = quiet_loops_;
      st_->idle_t0 = SDL_GetTicksNS();
      wake_counts_.clear();
      return false;
    }
    if (SDL_GetTicksNS() - st_->idle_t0 < 3'000'000'000ull) return false;
    st_->idle_watching = false;
    st_->idle_draws = draws_ - st_->idle_draws0;
    st_->idle_frames = machine_->frame() - st_->idle_frame0;
    st_->idle_quiet = quiet_loops_ - st_->idle_quiet0;
    st_->idle_loops = ui_frames_ - st_->idle_loops0 - st_->idle_quiet;
    bool outside = false;
    st_->idle_why = wake_note(outside);
    const bool calm = st_->idle_draws <= 5 && st_->idle_frames == 0 && st_->idle_loops <= 30;
    if (!calm && outside && st_->idle_try < kTries) {
      st_->idle_tries += "try " + std::to_string(st_->idle_try) + ": " + std::to_string(st_->idle_draws) +
                         " frames drawn, " + std::to_string(st_->idle_loops) + " loops, drawn for, and events: " +
                         st_->idle_why + ", all from outside the self-test, so measured again; ";
      return false;
    }
    return true;
  });
  S_.push_back([this] {
    st_->idle_sel0 = ui_->selection(Page::kTitle);
    st_->idle_draws0 = draws_;
    st_->idle_loops0 = ui_frames_;
    push_key(window_, SDL_SCANCODE_DOWN, true);
    push_key(window_, SDL_SCANCODE_DOWN, false);
    return true;
  });
  // The loops after the press, this one with it: each draws (in loops, not time, which a busy computer stretches; a
  // loop that does not draw sleeps a quarter of a second, so ten of them come either way).
  S_.push_back([this] { return ui_frames_ - st_->idle_loops0 >= 10; });
  S_.push_back([=, this] {
    const uint64_t after = draws_ - st_->idle_draws0;
    const int n = ui_->entries(Page::kTitle);
    const bool moved = n > 0 && ui_->selection(Page::kTitle) == (st_->idle_sel0 + 1) % n;
    const bool ok = ui_->page() == Page::kTitle && st_->idle_draws <= 5 && st_->idle_frames == 0 &&
                    st_->idle_loops <= 30 && moved && after >= 8;
    std::string note = std::string(ui_->page() == Page::kTitle ? "the title menu" : "NOT the title menu") + ", " +
                       st_->idle_tries + "try " + std::to_string(st_->idle_try) +
                       " of at most 3, three idle seconds: " + std::to_string(st_->idle_draws) +
                       " frames drawn (at most 5" +
                       (st_->idle_why.empty() ? "" : "; drawn for, and events: " + st_->idle_why) + "), " +
                       std::to_string(st_->idle_loops) + " loops (at most 30: the loop sleeps; " +
                       std::to_string(st_->idle_quiet) +
                       " more were woken by events that show nothing, and not counted), the board ran " +
                       std::to_string(st_->idle_frames) + " frames (held at frame " +
                       std::to_string(machine_->frame()) + "); then Down " +
                       (moved ? "moved the selection" : "did NOT move the selection") + " and " +
                       std::to_string(after) + " frames were drawn in its 10 loops (at least 8)" +
                       (st_->cpu_note.empty() ? "" : "; " + st_->cpu_note);
    step("idle-redraw", ok, "", note);
    st_->idle_test = false;
    push_key(window_, SDL_SCANCODE_UP, true);
    push_key(window_, SDL_SCANCODE_UP, false);
    return true;
  });
  S_.push_back(wait(kSettle));

  // idle-stick-still: a pad's stick that never rests quite still, as a worn one does, sends motion all the time; short
  // of half its travel it moves nothing, and the idle title menu goes on sleeping through three seconds of it. Pushed
  // past half its travel, the stick moves the selection and the menu draws at once.
  S_.push_back([this] {
    st_->idle_test = true;
    return true;
  });
  // Three seconds of it, once settled. As in idle-redraw, a window whose pictures were all drawn for something from
  // outside the self-test (an event from the PC that shows something, a thread's result) is measured again, three
  // windows at most; a picture drawn for anything else, or too many loops, fails at once.
  S_.push_back([=, this] {
    constexpr int kTries = 3;
    const uint64_t now = SDL_GetTicksNS();
    if (!st_->idle_watching) {
      if (!settled()) return false;
      st_->idle_watching = true;
      ++st_->stick_try;
      st_->idle_draws0 = draws_;
      st_->idle_loops0 = ui_frames_;
      st_->idle_t0 = now;
      st_->stick_nudges = 0;
      st_->stick_quiet0 = quiet_loops_;
      wake_counts_.clear();
      return false;
    }
    // The left stick a little the other way (a tenth of its travel) whenever the loop comes round, at most every 50 ms
    // (a pad sends its motion at its own rate; each move wakes the loop).
    if (st_->pad && now - st_->stick_last_ns >= 50'000'000ull) {
      SDL_SetJoystickVirtualAxis(st_->pad, SDL_GAMEPAD_AXIS_LEFTX, st_->stick_nudges++ % 2 ? 3000 : -3000);
      st_->stick_last_ns = now;
    }
    if (now - st_->idle_t0 < 3'000'000'000ull) return false;
    st_->idle_watching = false;
    if (st_->pad) SDL_SetJoystickVirtualAxis(st_->pad, SDL_GAMEPAD_AXIS_LEFTX, 0);
    st_->stick_draws = draws_ - st_->idle_draws0;
    st_->stick_quiet = quiet_loops_ - st_->stick_quiet0;
    st_->stick_loops = ui_frames_ - st_->idle_loops0 - st_->stick_quiet;
    bool outside = false;
    st_->idle_why = wake_note(outside);
    const bool calm = st_->stick_draws <= 5 && st_->stick_loops <= 30;
    if (!calm && outside && st_->stick_try < kTries) {
      st_->stick_tries += "try " + std::to_string(st_->stick_try) + ": " + std::to_string(st_->stick_draws) +
                          " frames drawn, " + std::to_string(st_->stick_loops) + " loops, drawn for, and events: " +
                          st_->idle_why + ", all from outside the self-test, so measured again; ";
      return false;
    }
    return true;
  });
  S_.push_back([=, this] {
    st_->idle_sel0 = ui_->selection(Page::kTitle);
    st_->idle_draws0 = draws_;
    st_->idle_loops0 = ui_frames_;
    if (st_->pad) SDL_SetJoystickVirtualAxis(st_->pad, SDL_GAMEPAD_AXIS_LEFTY, 30000);  // down, past half
    return true;
  });
  S_.push_back([this] { return ui_frames_ - st_->idle_loops0 >= 10; });
  S_.push_back([=, this] {
    if (st_->pad) SDL_SetJoystickVirtualAxis(st_->pad, SDL_GAMEPAD_AXIS_LEFTY, 0);
    const uint64_t after = draws_ - st_->idle_draws0;
    const int n = ui_->entries(Page::kTitle);
    const bool moved = n > 0 && ui_->selection(Page::kTitle) == (st_->idle_sel0 + 1) % n;
    const bool ok = st_->pad && ui_->page() == Page::kTitle && st_->stick_nudges >= 4 && st_->stick_draws <= 5 &&
                    st_->stick_loops <= 30 && st_->stick_quiet >= 4 && moved && after >= 8;
    step("idle-stick-still", ok, "",
         std::string(st_->pad ? "" : "NO virtual pad; ") + "the title menu, " + st_->stick_tries + "try " +
             std::to_string(st_->stick_try) + " of at most 3, three seconds of the left stick moved " +
             std::to_string(st_->stick_nudges) + " times by a tenth of its travel (at least 4): " +
             std::to_string(st_->stick_draws) + " frames drawn (at most 5), " + std::to_string(st_->stick_loops) +
             " loops (at most 30) and " + std::to_string(st_->stick_quiet) +
             " more woken by the stick's motion alone, which shows nothing (at least 4: not counted)" + (st_->idle_why.empty() ? "" : " (drawn for, and events: " + st_->idle_why + ")") +
             "; then the stick pushed down past half its travel " +
             (moved ? "moved the selection" : "did NOT move the selection") + " and " + std::to_string(after) +
             " frames were drawn in its 10 loops (at least 8)");
    st_->idle_test = false;
    return true;
  });
  S_.push_back(wait(kSettle));
  press(SDL_SCANCODE_UP);
  S_.push_back(wait(kSettle));

  // language-files: the title menu in English and in Japanese, each from its file in lang/; a language file a person
  // adds is read, and a string it lacks is said in English.
  S_.push_back([=, this] {
    std::string note;
    const bool both = ui_->page() == Page::kTitle && title_both_languages("language-files.png", note);
    std::error_code ec;
    const std::filesystem::path planted = opt_.data / "selftest-lang";
    std::filesystem::remove_all(planted, ec);
    std::filesystem::create_directories(planted, ec);
    {
      std::ofstream f(planted / "xx.toml", std::ios::binary);
      f << "# a language a person added, with one string\nlanguage_name = \"Planted\"\nplay = \"Planted play\"\n";
    }
    const char *base = SDL_GetBasePath();
    const std::filesystem::path shipped = path_from_utf8(base ? base : "") / "lang";
    const std::string err = load_languages({shipped, planted});
    size_t en_keys = 0, ja_keys = 0;
    bool listed = false;
    for (const LanguageInfo &l : languages()) {
      if (l.code == "en") en_keys = l.keys;
      if (l.code == "ja") ja_keys = l.keys;
      if (l.code == "xx" && l.name == "Planted") listed = true;
    }
    set_language("xx");
    const std::string play = tr(S::kPlay), quit = tr(S::kQuit), quit_en = tr_en(S::kQuit),
                      quit_ja = tr_from("ja", S::kQuit);
    const bool from_file = play == "Planted play";
    const bool falls_back = quit == quit_en && !quit_en.empty() && quit_en != key_of(S::kQuit) && quit_ja != quit_en;
    load_languages({shipped, opt_.data / "lang"});
    set_language(settings_.language);
    std::filesystem::remove_all(planted, ec);
    const size_t all = static_cast<size_t>(S::kCount);
    const bool ok = both && en_keys >= all && ja_keys >= all && listed && from_file && falls_back && err.empty();
    note += "; lang/en.toml has " + std::to_string(en_keys) + " strings, lang/ja.toml " + std::to_string(ja_keys) +
            " (the program shows " + std::to_string(all) + "); a planted xx.toml " +
            (listed ? "was listed as Planted" : "was NOT listed") + ", its Play reads \"" + play + "\", its missing Quit " +
            (falls_back ? "falls back to English \"" + quit + "\"" : "reads \"" + quit + "\" (NOT English)") +
            (err.empty() ? "" : "; trouble: " + err);
    step("language-files", ok, "language-files.png", note);
    return true;
  });
  S_.push_back(wait(4));

  // update-dialog: the release check's answer (planted: the self-test asks nothing of the network) names a newer
  // version, offered in a dialog over the menu.
  const std::string newer = R"({"url": "x", "tag_name": "v99.0.0", "name": "Rose Garden 99", "draft": false})";
  S_.push_back([=, this] {
    update_answer(newer, false);
    return true;
  });
  // Offered by the loop itself, a loop or two on: a limit in loops, which a busy computer does not shorten.
  S_.push_back([this] { return ui_->page() == Page::kUpdate || st_->stage_frames > 120; });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const UiState s = ui_state();
    const bool ok = ui_->page() == Page::kUpdate && s.update.version == "99.0.0" &&
                    s.update.current == program_version() && ui_->entries(Page::kUpdate) == 3 && !update_.running();
    std::string note = std::string(ui_->page() == Page::kUpdate ? "a planted release v99.0.0 opened the update dialog"
                                                                : "NO update dialog for a planted v99.0.0") +
                       " over the title, against this program's " + program_version() +
                       "; it offers Open release page, Later and Skip this version; no request was made" +
                       (update_.running() ? " (one IS under way)" : "");
    const bool wrote = shoot("update-dialog.png", note);
    step("update-dialog", ok && wrote, "update-dialog.png", note);
    return true;
  });
  select_entry(2);  // Skip this version
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(6));
  // update-skipped: the same answer again offers nothing; a newer one still is offered.
  S_.push_back([=, this] {
    st_->upd_skipped_disk = settings_on_disk(opt_.data).skipped_version;
    update_answer(newer, false);
    return true;
  });
  S_.push_back(wait(20));
  // The newer release carries a file for each system, as the release workflow attaches them, each with its .sha256.
  static const std::vector<std::string> kFiles = {
      "RoseGarden-99.1.0-windows-x64.zip",     "RoseGarden-99.1.0-windows-x64.zip.sha256",
      "RoseGarden-99.1.0-linux-x86_64.tar.gz", "RoseGarden-99.1.0-linux-x86_64.tar.gz.sha256",
      "RoseGarden-99.1.0-linux-x86_64.AppImage", "RoseGarden-99.1.0-linux-x86_64.AppImage.sha256",
      "RoseGarden-99.1.0-macos-arm64.zip",     "RoseGarden-99.1.0-macos-arm64.zip.sha256",
      "RoseGarden-99.1.0-macos-x64.zip",       "RoseGarden-99.1.0-macos-x64.zip.sha256"};
  S_.push_back([this] {
    st_->upd_not_offered = ui_->page() == Page::kTitle && !offer_;
    std::string assets;
    for (const std::string &f : kFiles)
      assets += (assets.empty() ? "" : ", ") + std::string(R"({"name": ")") + f + R"(", "size": 1})";
    update_answer(R"({"tag_name": "v99.1.0", "assets": [)" + assets + "]}", false);
    return true;
  });
  S_.push_back(wait(20));
  S_.push_back([=, this] {
    const bool newer_offered = ui_->page() == Page::kUpdate && offered_ && offered_->version == "99.1.0";
    const bool ok = st_->upd_skipped_disk == "99.0.0" && st_->upd_not_offered && newer_offered;
    step("update-skipped", ok, "",
         std::string("Skip this version wrote skipped_version = \"") + st_->upd_skipped_disk +
             "\" to settings.toml; v99.0.0 answered again " +
             (st_->upd_not_offered ? "was not offered" : "WAS OFFERED AGAIN") + "; v99.1.0 " +
             (newer_offered ? "was offered" : "was NOT offered"));
    return true;
  });
  // update-file-for-system: the offer names the release's file for this system, and the dialog says it; the choice
  // itself for each system, from the same files and from releases that lack some.
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    InkLog &ink = ink_log();
    ink.boxes.clear();
    ink.regions.clear();
    ink.on = true;
    render();
    ink.on = false;
    const std::vector<InkBox> boxes = std::move(ink.boxes);
    ink.boxes.clear();
    present();
    const ReleaseSystem sys = this_release_system();
    const char *sys_name = sys == ReleaseSystem::kWindows        ? "Windows"
                           : sys == ReleaseSystem::kLinuxTarball  ? "Linux, not started from an AppImage"
                           : sys == ReleaseSystem::kLinuxAppImage ? "Linux, started from an AppImage"
                           : sys == ReleaseSystem::kMacArm64      ? "macOS on Apple Silicon"
                                                                  : "macOS on an Intel Mac";
    const std::string want = sys == ReleaseSystem::kWindows         ? kFiles[0]
                             : sys == ReleaseSystem::kLinuxTarball  ? kFiles[2]
                             : sys == ReleaseSystem::kLinuxAppImage ? kFiles[4]
                             : sys == ReleaseSystem::kMacArm64      ? kFiles[6]
                                                                    : kFiles[8];
    const std::string got = offered_ ? offered_->file : "";
    // The line in this system's words: "this PC" on Windows and Linux, "this Mac" on a Mac.
    const std::string line = format(tr(on_this_system(S::kUpdateFile, S::kUpdateFileMac)), {want});
    bool said = false;
    for (const InkBox &b : boxes)
      said = said || (b.text.find(line) != std::string::npos && b.region == "the dialog");
    // A Mac's own words in every language file, whatever system this is: the download for "this Mac", not a PC, and
    // its keys for a window (Option+Return, fn+F11), not Alt+Enter.
    std::vector<std::string> mac_words;
    for (const char *code : {"en", "ja"}) {
      const char *file = tr_from(code, S::kUpdateFileMac), *keys = tr_from(code, S::kWindowModeNoteMac);
      const std::string f = file ? file : "", k = keys ? keys : "";
      if (f.find("Mac") == std::string::npos || f.find("PC") != std::string::npos || f.find("{1}") == std::string::npos)
        mac_words.push_back(std::string(code) + ".toml's " + key_of(S::kUpdateFileMac) + " is \"" + f + "\"");
      if (k.find("Option+Return") == std::string::npos || k.find("fn+F11") == std::string::npos ||
          k.find("Alt") != std::string::npos)
        mac_words.push_back(std::string(code) + ".toml's " + key_of(S::kWindowModeNoteMac) + " is \"" + k + "\"");
    }
    // Every system's choice: from all ten files, from a release with the Windows zip alone, with one Linux file
    // missing, with the Linux files alone, with one Mac zip or none, with the Mac zips alone, and with nothing for any
    // system.
    const std::vector<std::string> windows_only = {kFiles[0], kFiles[1]}, tar_only = {kFiles[0], kFiles[2], kFiles[3]};
    const std::vector<std::string> appimage_only = {kFiles[0], kFiles[4]}, linux_only = {kFiles[2], kFiles[4]};
    const std::vector<std::string> none = {"RoseGarden-99.1.0-source.tar.gz"};
    const std::vector<std::string> no_mac(kFiles.begin(), kFiles.begin() + 6), mac_only = {kFiles[6], kFiles[8]};
    const std::vector<std::string> arm64_only = {kFiles[0], kFiles[6], kFiles[7]}, x64_only = {kFiles[2], kFiles[8]};
    struct Case {
      const char *what;
      const std::vector<std::string> *names;
      ReleaseSystem sys;
      std::string want;
    };
    const Case cases[] = {
        {"Windows, every file", &kFiles, ReleaseSystem::kWindows, kFiles[0]},
        {"Linux tarball, every file", &kFiles, ReleaseSystem::kLinuxTarball, kFiles[2]},
        {"Linux AppImage, every file", &kFiles, ReleaseSystem::kLinuxAppImage, kFiles[4]},
        {"Linux tarball, the Windows zip alone", &windows_only, ReleaseSystem::kLinuxTarball, ""},
        {"Linux AppImage, the Windows zip alone", &windows_only, ReleaseSystem::kLinuxAppImage, ""},
        {"Linux AppImage, no AppImage", &tar_only, ReleaseSystem::kLinuxAppImage, kFiles[2]},
        {"Linux tarball, no tarball", &appimage_only, ReleaseSystem::kLinuxTarball, kFiles[4]},
        {"Windows, the Linux files alone", &linux_only, ReleaseSystem::kWindows, ""},
        {"macOS on Apple Silicon, every file", &kFiles, ReleaseSystem::kMacArm64, kFiles[6]},
        {"macOS on an Intel Mac, every file", &kFiles, ReleaseSystem::kMacX64, kFiles[8]},
        {"macOS on Apple Silicon, no arm64 zip (Rosetta 2 runs the Intel one)", &x64_only, ReleaseSystem::kMacArm64,
         kFiles[8]},
        {"macOS on an Intel Mac, the arm64 zip alone", &arm64_only, ReleaseSystem::kMacX64, ""},
        {"macOS on Apple Silicon, no Mac file", &no_mac, ReleaseSystem::kMacArm64, ""},
        {"macOS on an Intel Mac, no Mac file", &no_mac, ReleaseSystem::kMacX64, ""},
        {"Windows, the Mac zips alone", &mac_only, ReleaseSystem::kWindows, ""},
        {"Linux tarball, the Mac zips alone", &mac_only, ReleaseSystem::kLinuxTarball, ""},
        {"Linux tarball, a source archive alone", &none, ReleaseSystem::kLinuxTarball, ""},
    };
    std::vector<std::string> wrong;
    for (const Case &c : cases)
      if (const std::string f = release_file_for(*c.names, c.sys); f != c.want)
        wrong.push_back(std::string(c.what) + ": \"" + f + "\", not \"" + c.want + "\"");
    const bool ok = ui_->page() == Page::kUpdate && !want.empty() && got == want && said && wrong.empty() &&
                    mac_words.empty();
    std::string note = std::string("on ") + sys_name + ", the offer of v99.1.0 (with a Windows zip, a Linux tarball, " +
                       "a Linux AppImage and the two Mac zips, each with its .sha256) names " +
                       (got.empty() ? "NO FILE" : got) + (got == want ? "" : " (NOT " + want + ")") +
                       "; the dialog " + (said ? "says \"" + line + "\"" : "does NOT say \"" + line + "\"") + "; " +
                       (mac_words.empty() ? std::string("in English and Japanese a Mac is told \"this Mac\" and its "
                                                        "keys, Option+Return or fn+F11")
                                          : "a Mac's words are WRONG: " + [&] {
                                              std::string w;
                                              for (const std::string &s : mac_words) w += (w.empty() ? "" : "; ") + s;
                                              return w;
                                            }()) +
                       "; " +
                       std::to_string(std::size(cases) - wrong.size()) + " of " + std::to_string(std::size(cases)) +
                       " choices right (on Linux the other Linux file when one is missing, never the Windows zip; " +
                       "on a Mac the zip for its processor, the Intel one on Apple Silicon when there is no other; " +
                       "nothing for a system with no file)" + (wrong.empty() ? "" : ": WRONG: " + [&] {
                         std::string w;
                         for (const std::string &s : wrong) w += (w.empty() ? "" : "; ") + s;
                         return w;
                       }());
    const bool wrote = shoot("update-file-for-system.png", note);
    step("update-file-for-system", ok && wrote, "update-file-for-system.png", note);
    return true;
  });
  select_entry(1);  // Later
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));

  // game-data-panel: Escape to the game select, Tab on Ibara's card opens its panel; Check ROM set reads the set
  // again and finds every file right.
  press(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(kSettle));
  press(SDL_SCANCODE_TAB);
  S_.push_back(wait(6));
  select_entry(0);  // Check ROM set
  S_.push_back([this] {
    st_->check_done = false;
    return true;
  });
  press(SDL_SCANCODE_RETURN);
  S_.push_back(mark());
  S_.push_back(until([this] { return st_->check_done; }, 60));
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const GameDataView v = game_data_view();
    const bool all_match = v.files.size() == std::size(game_->files) &&
                           std::all_of(v.files.begin(), v.files.end(), [](const auto &f) { return f.second.empty(); });
    const bool ok = ui_->page() == Page::kGameData && v.has_set && v.in_use && v.set_path == shown_path(*opt_.game) &&
                    !v.size.empty() && !v.scores.empty() && st_->check_done && v.checked && v.check_ok && all_match;
    std::string note = std::string(ui_->page() == Page::kGameData ? "Tab on the card opened the game data panel"
                                                                  : "NO game data panel") +
                       ": the set at " + v.set_path + " (" + v.size + "), " +
                       (v.scores.empty() ? "NO saved scores" : v.scores) + "; Check ROM set " +
                       (!st_->check_done ? "did NOT finish"
                        : v.check_ok      ? "found the " + std::to_string(v.files.size()) + " files right"
                                          : "found trouble");
    const bool wrote = shoot("game-data-panel.png", note);
    step("game-data-panel", ok && wrote, "game-data-panel.png", note);
    return true;
  });
  // For idle-redraw: the pad's d-pad held down on the panel, the idle loop on. Its repeats come with no event, yet
  // each is drawn: past the 1.3 s a press keeps drawing for, the picture still follows the selection. Watched from
  // 1.7 s after the press for 40 loops (the repeats come every 4.5 loops: the menus' clock is the loop under the
  // self-test), so a busy computer, which makes fewer loops in a second, does not make fewer repeats.
  S_.push_back([this] {
    st_->idle_test = true;
    st_->hold_t0 = SDL_GetTicksNS();
    st_->hold_moves = 0;
    st_->hold_last_sel = ui_->selection(Page::kGameData);
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
    return true;
  });
  auto count_moves = [this] {
    const int sel = ui_->selection(Page::kGameData);
    st_->hold_moves += sel != st_->hold_last_sel;
    st_->hold_last_sel = sel;
  };
  S_.push_back([=, this] {
    count_moves();
    if (SDL_GetTicksNS() - st_->hold_t0 < 1'700'000'000ull) return false;
    st_->hold_draws_a = draws_;
    st_->hold_moves_a = st_->hold_moves;
    st_->hold_loops_a = ui_frames_;
    return true;
  });
  S_.push_back([=, this] {
    count_moves();
    if (ui_frames_ - st_->hold_loops_a < 40) return false;
    st_->hold_draws_b = draws_;
    st_->hold_moves_b = st_->hold_moves;
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
    st_->idle_test = false;
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    const uint64_t drawn = st_->hold_draws_b - st_->hold_draws_a;
    const int moved = st_->hold_moves_b - st_->hold_moves_a;
    const bool ok = st_->pad && moved >= 3 && drawn >= 5;
    for (SelftestLog::Step &s : st_->log->steps)
      if (s.name == "idle-redraw") {
        s.ok = s.ok && ok;
        s.note += "; the d-pad held down on the game data panel, over 40 loops from 1.7 s after the press: the selection moved " +
                  std::to_string(moved) + " times (at least 3) and " + std::to_string(drawn) +
                  " frames were drawn (at least 5)" + (st_->pad ? "" : "; NO virtual pad");
      }
    return true;
  });
  // game-data-check-bad: Change location to a copy of the set with one byte of u24 changed: refused, the file named
  // in the per-file result, the game left on its set.
  S_.push_back([this] {
    const std::filesystem::path bad = opt_.data / "selftest-bad-set";
    std::error_code ec;
    std::filesystem::remove_all(bad, ec);
    std::filesystem::create_directories(bad, ec);
    RomSetResult good = read_rom_set(*opt_.game);
    bool made = good.problems.empty() && good.game;
    for (size_t i = 0; made && i < std::size(good.game->files); ++i) {
      std::vector<uint8_t> &d = good.files.data[i];
      if (std::string_view(good.game->files[i].name) == "u24" && d.size() > 0x1234) d[0x1234] ^= 0x01;
      std::ofstream out(bad / good.game->files[i].name, std::ios::binary);
      out.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
      made = static_cast<bool>(out);
    }
    if (made) st_->planted_pick = bad;
    st_->set_before = settings_.rom_set[game_->id];
    st_->check_done = false;
    return true;
  });
  select_entry(1);  // Change location
  press(SDL_SCANCODE_RETURN);
  S_.push_back(mark());
  S_.push_back(until([this] { return st_->check_done; }, 60));
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const GameDataView v = game_data_view();
    std::string named, others;
    for (const auto &[file, what] : v.files) {
      if (file == "u24") named = what;
      else if (!what.empty()) others += file + " ";
    }
    const bool kept = settings_.rom_set[game_->id] == st_->set_before && machine_ && v.in_use;
    const bool ok = ui_->page() == Page::kGameData && st_->check_done && v.checked && !v.check_ok &&
                    !v.verdict.empty() && !named.empty() && others.empty() && kept;
    std::string note = std::string(st_->check_done ? "the set with u24 changed was checked" : "the check did NOT finish") +
                       ": " + (v.check_ok ? "PASSED" : v.verdict) + "; u24: " + (named.empty() ? "NOT NAMED" : named) +
                       (others.empty() ? "; the other files match" : "; also named: " + others) + "; the game " +
                       (kept ? "stays on its set" : "did NOT stay on its set");
    const bool wrote = shoot("game-data-check-bad.png", note);
    step("game-data-check-bad", ok && wrote, "game-data-check-bad.png", note);
    std::error_code ec;
    std::filesystem::remove_all(opt_.data / "selftest-bad-set", ec);
    return true;
  });

  // mame-import-roundtrip: Export writes the board's EEPROM as MAME keeps it (nvram/ibara/eeprom); Import reads it
  // back, asking first as scores are kept, and keeps the replaced file beside as a backup; the game's EEPROM is the
  // same bytes. A file of the wrong size is refused with a message.
  S_.push_back([this] {
    st_->mame_dir = opt_.data / "selftest-mame";
    std::error_code ec;
    std::filesystem::remove_all(st_->mame_dir, ec);
    std::filesystem::create_directories(st_->mame_dir / "nvram" / "ibara", ec);
    st_->planted_pick = st_->mame_dir / "nvram" / "ibara";
    return true;
  });
  select_entry(4);  // Export MAME scores
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(6));
  S_.push_back([=, this] {
    st_->mame_exported = read_bytes(st_->mame_dir / "nvram" / "ibara" / "eeprom");
    st_->mame_nv_before = read_bytes(eeprom_path(opt_.data, game_->id));
    st_->mame_export_same = st_->mame_exported.size() == 512 && machine_ &&
                            st_->mame_exported == eeprom_bytes(machine_->eeprom()) &&
                            st_->mame_exported == st_->mame_nv_before;
    st_->mame_frame_before = machine_ ? machine_->frame() : 0;
    st_->planted_pick = st_->mame_dir;  // the folder above nvram/: the file is found inside
    return true;
  });
  select_entry(3);  // Import MAME scores
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    st_->mame_asked = ui_->asking() == 2 && ui_->page() == Page::kGameData;
    std::string note;
    shoot("mame-import-ask.png", note);
    return true;
  });
  select_entry(1);  // Replace
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(6));
  S_.push_back([=, this] {
    std::error_code ec;
    std::filesystem::path backup;
    for (const auto &f : std::filesystem::directory_iterator(eeprom_path(opt_.data, game_->id).parent_path(), ec))
      if (f.path().filename().string().starts_with("eeprom.nv.") && f.path().extension() == ".bak") backup = f.path();
    const std::vector<char> nv = read_bytes(eeprom_path(opt_.data, game_->id));
    const bool backed_up = !backup.empty() && read_bytes(backup) == st_->mame_nv_before;
    const bool restarted = machine_ && machine_->frame() < st_->mame_frame_before;
    const bool same = machine_ && eeprom_bytes(machine_->eeprom()) == st_->mame_exported && nv == st_->mame_exported;
    // Then a file of the wrong size.
    std::ofstream(st_->mame_dir / "eeprom", std::ios::binary) << std::string(1000, '\x5a');
    st_->planted_pick = st_->mame_dir / "eeprom";
    st_->log->steps.push_back({"mame-import-roundtrip", st_->mame_export_same && st_->mame_asked && backed_up &&
                                                            restarted && same,
                               "", ""});
    std::string &note = st_->log->steps.back().note;
    note = std::string(st_->mame_export_same ? "Export wrote nvram/ibara/eeprom, the board's 512 bytes"
                                             : "Export did NOT write the board's 512 bytes") +
           "; Import " + (st_->mame_asked ? "asked before replacing the kept scores" : "did NOT ask first") + ", " +
           (backed_up ? "kept the replaced file as " + path_to_utf8(backup.filename()) : "kept NO backup") +
           ", the board " + (restarted ? "started again from it" : "did NOT start again") + "; the game's EEPROM " +
           (same ? "is the exported bytes" : "DIFFERS from the exported bytes");
    return true;
  });
  select_entry(3);  // Import MAME scores
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const GameDataView v = game_data_view();
    const bool refused = v.message_bad && v.message.find("512") != std::string::npos && !ui_->asking() &&
                         read_bytes(eeprom_path(opt_.data, game_->id)) == st_->mame_exported;
    std::string note;
    const bool wrote = shoot("mame-import-refused.png", note);
    SelftestLog::Step *s = nullptr;
    for (SelftestLog::Step &x : st_->log->steps)
      if (x.name == "mame-import-roundtrip") s = &x;
    if (s) {
      s->ok = s->ok && refused && wrote;
      s->shot = "mame-import-refused.png";
      s->note += std::string("; a 1,000-byte file ") + (refused ? "was refused: " + v.message : "was NOT refused") + note;
    }
    std::error_code ec;
    std::filesystem::remove_all(st_->mame_dir, ec);
    return true;
  });
  press(SDL_SCANCODE_ESCAPE);  // the game select
  S_.push_back(wait(kSettle));
}

}  // namespace rg
