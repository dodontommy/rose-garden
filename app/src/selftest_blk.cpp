// Ibara Kuro Black Label's self-test. After the other starts, when ROSEGARDEN_SELFTEST_ROMS (set by the smoke gate)
// holds ibarablk.zip; otherwise each of its steps is reported skipped, saying why. Two starts in a fresh data folder:
//   8. --play ibarablk with a --rom for it and one for Ibara, as Black Label's tile in RecompLauncher starts the
//      program, and the first set this folder is given is Black Label's: the guide checks its set, then its title
//      menu with its own art (blk-title-menu); the game select, each card with its own game's card art, Ibara's
//      (never run in this folder) cut from its set while the cards are shown (blk-card-ready); a credit past the
//      ship select into the stage, points scored (blk-play); a state saved and loaded back
//      (blk-state-exact); Quit to menu, and the credit's replay played back (blk-replay-exact);
//   9. no game named: the game select, Black Label (played last) behind it; Ibara's set offered to Black Label's card
//      (blk-wrong-set); Ibara's card chosen, so the program goes over to Ibara, and a short credit of Ibara's; then
//      every file in the folder checked for the game it belongs to (blk-data-separate).
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>

#include "app.h"
#include "ink_log.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr int kSettle = 48;  // loops for a page's motion to settle before its picture
constexpr const char *kSteps[] = {"blk-card-ready",  "blk-title-menu",   "blk-play",     "blk-state-exact",
                                  "blk-replay-exact", "blk-data-separate", "blk-wrong-set"};

void push_key(SDL_Window *window, SDL_Scancode sc, bool down) {
  SDL_Event e{};
  e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  e.key.timestamp = SDL_GetTicksNS();
  e.key.windowID = SDL_GetWindowID(window);
  e.key.scancode = sc;
  e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
  e.key.down = down;
  SDL_PushEvent(&e);
}

std::string hex32(uint32_t v) {
  char b[16];
  std::snprintf(b, sizeof b, "%08x", v);
  return b;
}

// Every file under `dir`: its path from `dir`, its size and its last change.
using Listing = std::map<std::string, std::pair<uintmax_t, long long>>;
Listing listing(const std::filesystem::path &dir) {
  Listing out;
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) return out;
  for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::end(it);
       it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    const auto t = std::filesystem::last_write_time(it->path(), ec).time_since_epoch().count();
    out[path_to_utf8(std::filesystem::relative(it->path(), dir, ec))] = {it->file_size(ec), static_cast<long long>(t)};
  }
  return out;
}

// What changed between two listings, named: "+ replays/x.toml", "~ saves/eeprom.nv", "- ...".
std::vector<std::string> changes(const Listing &before, const Listing &after) {
  std::vector<std::string> out;
  for (const auto &[p, v] : after) {
    const auto it = before.find(p);
    if (it == before.end())
      out.push_back("+ " + p);
    else if (it->second != v)
      out.push_back("~ " + p);
  }
  for (const auto &[p, v] : before)
    if (!after.count(p)) out.push_back("- " + p);
  return out;
}

std::string listed(const std::vector<std::string> &v, size_t most = 6) {
  std::string out;
  for (size_t i = 0; i < v.size() && i < most; ++i) out += (i ? ", " : "") + v[i];
  if (v.size() > most) out += " and " + std::to_string(v.size() - most) + " more";
  return out.empty() ? "nothing" : out;
}

// Where a piece of art is drawn whole on the canvas `rgb` (w x h), at a whole-number scale from `kmin` to `kmax`:
// every sampled opaque pixel of the piece found, at the centre of its block, in the colour it has (within 6 a
// channel). The share of the samples that matched at the best place. With `rows`, only the piece's first rows are
// sampled (a card's foot fades under a title that rises into it).
struct Found {
  int k = 0, x = 0, y = 0;
  float match = 0;
};
Found find_piece(const std::vector<uint8_t> &rgb, int w, int h, const ArtImage &im, int kmin, int kmax, int rows = -1) {
  Found best;
  std::vector<std::pair<int, int>> opaque;
  for (int y = 0; y < (rows < 0 ? im.h : std::min(rows, im.h)); ++y)
    for (int x = 0; x < im.w; ++x)
      if ((im.px[static_cast<size_t>(y) * im.w + x] >> 24) == 0xff) opaque.emplace_back(x, y);
  if (opaque.size() < 50 || rgb.size() < static_cast<size_t>(w) * h * 3) return best;
  // The samples: 400 opaque pixels spread over the piece; the anchor, the first of them.
  std::vector<std::pair<int, int>> samples;
  const size_t step = std::max<size_t>(1, opaque.size() / 400);
  for (size_t i = 0; i < opaque.size(); i += step) samples.push_back(opaque[i]);
  auto colour = [&](int x, int y) { return im.px[static_cast<size_t>(y) * im.w + x]; };
  auto near = [&](int cx, int cy, uint32_t c) {
    if (cx < 0 || cy < 0 || cx >= w || cy >= h) return false;
    const uint8_t *p = &rgb[(static_cast<size_t>(cy) * w + cx) * 3];
    return std::abs(p[0] - static_cast<int>((c >> 16) & 0xff)) <= 6 &&
           std::abs(p[1] - static_cast<int>((c >> 8) & 0xff)) <= 6 && std::abs(p[2] - static_cast<int>(c & 0xff)) <= 6;
  };
  const auto [ax, ay] = samples[0];
  const uint32_t ac = colour(ax, ay);
  for (int k = kmin; k <= kmax; ++k) {
    if (im.w * k > w || im.h * k > h) break;
    for (int py = 0; py < h; ++py)
      for (int px = 0; px < w; ++px) {
        // (px, py) as the top-left of the anchor's block.
        if (!near(px, py, ac)) continue;
        const int ox = px - ax * k, oy = py - ay * k;
        auto at = [&](const std::pair<int, int> &s) {
          return near(ox + s.first * k + k / 2, oy + s.second * k + k / 2, colour(s.first, s.second));
        };
        int quick = 0;
        for (size_t i = 0; i < 24 && i < samples.size(); ++i) quick += at(samples[i * samples.size() / 24]);
        if (quick < 20) continue;
        int hit = 0;
        for (const auto &s : samples) hit += at(s);
        const float m = static_cast<float>(hit) / static_cast<float>(samples.size());
        if (m > best.match) best = {k, ox, oy, m};
      }
  }
  return best;
}

std::string found_note(const char *what, const Found &f) {
  char b[160];
  if (f.match <= 0)
    std::snprintf(b, sizeof b, "%s NOT found on screen", what);
  else
    std::snprintf(b, sizeof b, "%s found at %d,%d at %dx (%.0f%% of its sampled pixels exact)", what, f.x, f.y, f.k,
                  f.match * 100);
  return b;
}

// What the Black Label starts share (they run one after the other in this process).
struct Shared {
  std::filesystem::path ibara_set, blk_set;
  Listing ibara_before, ibara_after_blk;  // ibara/ before start 8 and after it
  Listing blk_mid;                        // ibarablk/ once start 9 went over to Ibara
  std::filesystem::path blk_shot_native, blk_shot_shown;
  bool welcome_blk = false, romcheck_blk = false;
  std::string switch_note;
  bool switched = false;
};
Shared g_blk;

const GameDesc &black_label() { return *game_by_id("ibarablk"); }
int index_of(const GameDesc &g) { return static_cast<int>(&g - games().data()); }

}  // namespace

void blk_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::error_code ec;
  const std::filesystem::path zip =
      roms && *roms ? path_from_utf8(roms) / (std::string(black_label().mame_set) + ".zip") : std::filesystem::path();
  if (zip.empty() || !std::filesystem::is_regular_file(zip, ec) || !options.game) {
    const std::string why =
        !roms || !*roms ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no Ibara Kuro Black Label set is known"
                        : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms +
                              " (the Black Label steps run where that set is)";
    for (const char *s : kSteps) log.steps.push_back({s, true, "", why});
    return;
  }
  g_blk = Shared{};
  g_blk.ibara_set = *options.game;
  g_blk.blk_set = zip;
  const size_t steps_before = log.steps.size();
  // A fresh folder, nothing in it: the first game it is given is Black Label. Ibara's card art is cut there from
  // Ibara's set while the game select is shown (it has never run in this folder).
  (void)first;
  const std::filesystem::path data = options.data / "selftest-blk";
  std::filesystem::remove_all(data, ec);
  g_blk.ibara_before = listing(game_dir(data, "ibara"));
  Options o = options;
  o.game.reset();
  o.play = black_label().id;
  o.roms = {{black_label().id, zip}, {"ibara", *options.game}};
  o.log = &log;
  o.data = data;
  o.selftest_phase = 8;
  {
    App app(o);
    app.run();
  }
  g_blk.ibara_after_blk = listing(game_dir(data, "ibara"));
  o.play.reset();
  o.roms.clear();
  o.selftest_phase = 9;
  {
    App app(o);
    app.run();
  }
  // A step a start never reached is reported failed.
  for (const char *s : kSteps) {
    bool seen = false;
    for (size_t i = steps_before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == s;
    if (!seen) log.steps.push_back({s, false, "", "the Black Label starts ended before this step"});
  }
}

void App::add_blk_steps() {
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
      if (at == want || st_->stage_frames > 120) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  auto select_lr = [&](Page p, int want) {
    S_.push_back([this, p, want] {
      const int at = ui_->selection(p);
      if (ui_->page() != p || at == want || st_->stage_frames > 120) return true;
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, true);
        push_key(window_, at > want ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT, false);
      }
      return false;
    });
    S_.push_back(wait(4));
  };
  auto art_ready = [this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  };
  // The canvas as drawn now (written to OUT/file when a name is given).
  struct Canvas {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    bool wrote = false;
  };
  auto picture = [this](const std::string &file) {
    Canvas c;
    render();
    if (screen_.art_pending()) {
      screen_.finish_art(renderer_);
      render();
    }
    const bool read = read_canvas(c.rgb, c.w, c.h);
    present();
    c.wrote = read && (file.empty() || write_png(st_->out / file, c.rgb, c.w, c.h));
    return c;
  };
  // The words the next picture draws, where they are drawn.
  auto words = [this] {
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    std::vector<InkBox> boxes = std::move(log.boxes);
    log.boxes.clear();
    present();
    return boxes;
  };
  // A game's art as its cache keeps it in this data folder.
  auto kept_art = [this](const GameDesc &g) {
    ArtSet set;
    read_art_cache(game_dir(opt_.data, g.id) / "cache", g, set);
    return set;
  };
  // A credit: coin, Start, the ship and its type confirmed, then fire held into the stage, by the program's own
  // presses (the replay records them as the player's). Timed from the frame play begins at; `until` frames after
  // the coin it is done.
  struct Credit {
    uint64_t coin = 0;
  };
  auto credit = [&](uint64_t until) {
    auto c = std::make_shared<Credit>();
    S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 120; });
    S_.push_back([this, c, until] {
      if (mode_ != Mode::kGame || !machine_ || !game_) return true;
      const uint64_t f = machine_->frame() + 1;
      if (!c->coin) c->coin = std::max<uint64_t>(f + 5, game_->coin_ready_frame);
      auto in = [&](uint64_t at, uint64_t n) { return f >= c->coin + at && f < c->coin + at + n; };
      input_.press(ibara::Button::coin1, in(0, 6));
      input_.press(ibara::Button::start1, in(60, 6));
      input_.press(ibara::Button::p1_b1, in(200, 6) || in(300, 6) || in(400, until));
      return f >= c->coin + until;
    });
    return c;
  };
  const GameDesc &blk = black_label();
  const int blk_index = index_of(blk);

  if (opt_.selftest_phase == 8) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    // The guide: Black Label is the first game this folder was given, so its set's check is the guide's second step.
    S_.push_back([this, &blk] {
      g_blk.welcome_blk = mode_ == Mode::kMenu && ui_->page() == Page::kWelcome && game_ == &blk;
      return true;
    });
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    S_.push_back([this, &blk, picture] {
      g_blk.romcheck_blk = ui_->page() == Page::kRomCheck && game_ == &blk && set_shown_ == shown_path(g_blk.blk_set);
      picture("blk-first-run.png");  // for a person to look at; checked in blk-title-menu
      return true;
    });
    press(SDL_SCANCODE_TAB);  // skip the rest of the guide
    S_.push_back(wait(70));
    S_.push_back([=, this, &blk] {
      const Canvas c = picture("blk-title-menu.png");
      const ArtSet set = kept_art(blk);
      const auto logo = set.pieces.find("logo");
      const Found f = logo == set.pieces.end() ? Found{} : find_piece(c.rgb, c.w, c.h, logo->second, 2, 6);
      // The logo is Black Label's own: Ibara's (from its cache) is not what is drawn.
      const ArtSet ibara = kept_art(*game_by_id("ibara"));
      const auto ilogo = ibara.pieces.find("logo");
      const Found fi = ilogo == ibara.pieces.end() ? Found{} : find_piece(c.rgb, c.w, c.h, ilogo->second, 2, 6);
      const Settings disk = [this] {
        std::string w;
        return load_settings(opt_.data, w);
      }();
      const bool guide = g_blk.welcome_blk && g_blk.romcheck_blk && disk.first_run_done;
      const bool all = !set.pieces.empty() && set.pieces.size() == blk.art.pieces.size() && art_.ok();
      const bool ok = mode_ == Mode::kMenu && ui_->page() == Page::kTitle && game_ == &blk && machine_ && guide &&
                      all && f.match >= 0.9f && fi.match < 0.5f && c.wrote;
      std::string note =
          std::string("started with --play ibarablk in a fresh folder: the guide ") +
          (g_blk.welcome_blk ? "opened for Black Label" : "did NOT open for Black Label") + ", its second step " +
          (g_blk.romcheck_blk ? "showed Black Label's set checked (blk-first-run.png)" : "did NOT show its set") +
          ", skipped to " + (ui_->page() == Page::kTitle ? "the title menu" : "SOMETHING ELSE") + " of " +
          (game_ ? game_->title_en : "NO GAME") + (disk.first_run_done ? "" : "; settings.toml does NOT record the guide") +
          "; " + std::to_string(set.pieces.size()) + " of " + std::to_string(blk.art.pieces.size()) +
          " art pieces cut from its own set into ibarablk/cache" + (art_job_.problem().empty() ? "" : " (" + art_job_.problem() + ")") +
          "; " + found_note("its logo 鋳薔薇黒", f) + "; Ibara's logo " + (fi.match < 0.5f ? "is not drawn" : "IS DRAWN");
      step("blk-title-menu", ok, "blk-title-menu.png", note);
      return true;
    });
    // blk-card-ready: up to the game select, each card with its own game's card art and Ready. Ibara's has none kept
    // in this folder: it is cut from Ibara's set while the cards are shown.
    struct Cut {
      bool kept_before = true, began = false, ended = false;
      uint64_t t0 = 0;
      double seconds = 0;
    };
    auto cut = std::make_shared<Cut>();
    S_.push_back([=, this] {
      cut->kept_before = !kept_art(*game_by_id("ibara")).pieces.empty();
      return true;
    });
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back([this, cut] {
      cut->began = cut->began || cards_.busy();
      if (!cut->began && st_->stage_frames < 60) return false;
      cut->t0 = SDL_GetTicksNS();
      return true;
    });
    S_.push_back([this, cut] {
      const uint64_t now = SDL_GetTicksNS();
      if (cards_.busy() && now - cut->t0 < 120'000'000'000ull) return false;
      cut->ended = !cards_.busy();
      cut->seconds = static_cast<double>(now - cut->t0) / 1e9;
      return true;
    });
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &blk] {
      const std::vector<InkBox> boxes = words();
      const Canvas c = picture("blk-card-ready.png");
      const ArtSet own = kept_art(blk), ibara = kept_art(*game_by_id("ibara"));
      const auto bc = own.pieces.find("card"), ic = ibara.pieces.find("card");
      // Each picture's upper two thirds: under a title of two lines its foot fades into the card.
      const Found fb = bc == own.pieces.end() ? Found{} : find_piece(c.rgb, c.w, c.h, bc->second, 1, 3, bc->second.h * 2 / 3);
      const Found fi = ic == ibara.pieces.end() ? Found{} : find_piece(c.rgb, c.w, c.h, ic->second, 1, 3, ic->second.h * 2 / 3);
      int ready = 0;
      // The chip is set in the game's small face, in capitals.
      auto upper = [](std::string t) {
        for (char &ch : t) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return t;
      };
      for (const InkBox &b : boxes) ready += upper(b.text) == upper(tr(S::kCardReady)) && b.region == "its card";
      // Black Label's card is the selected one, right of Ibara's.
      const bool order = fb.match > 0 && fi.match > 0 && fb.x > fi.x;
      const bool cut_ok = !cut->kept_before && cut->began && cut->ended && ic != ibara.pieces.end();
      const bool ok = ui_->page() == Page::kGameSelect && ui_->selection(Page::kGameSelect) == blk_index &&
                      fb.match >= 0.9f && fi.match >= 0.9f && order && ready == 2 && cut_ok && c.wrote;
      char secs[32];
      std::snprintf(secs, sizeof secs, "%.1f s", cut->seconds);
      std::string note = std::string(ui_->page() == Page::kGameSelect ? "the game select" : "NOT the game select") +
                         ", Black Label's card " +
                         (ui_->selection(Page::kGameSelect) == blk_index ? "selected" : "NOT selected") + "; " +
                         found_note("Black Label's own card art (its upper two thirds)", fb) + "; " +
                         found_note("Ibara's card art", fi) + "; Ibara's art " +
                         (cut->kept_before ? "WAS ALREADY KEPT (nothing to cut)"
                          : !cut->began    ? "was NOT cut while the cards were shown"
                          : !cut->ended    ? "was still being cut after " + std::string(secs)
                                           : "was cut from Ibara's set while the cards were shown (" + std::string(secs) +
                                                 "), kept in ibara/cache") +
                         (cards_.problem().empty() ? "" : " (" + cards_.problem() + ")") + "; " + std::to_string(ready) +
                         " cards say Ready (want 2: both sets given)";
      step("blk-card-ready", ok, "blk-card-ready.png", note);
      return true;
    });
    // blk-play: Enter on its card opens its title menu; Play, and a credit into the stage.
    select_lr(Page::kGameSelect, blk_index);
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    select_entry(0);
    press(SDL_SCANCODE_RETURN);
    auto c = credit(1300);
    S_.push_back([=, this, &blk] {
      // In play: the game's own score line shows points scored (only shots in a stage score), beside its high score.
      const HudText hud = find_hud(machine_->work_ram());
      const auto &scr = machine_->screen();
      const size_t lit = static_cast<size_t>(std::count_if(scr.begin(), scr.end(), [](uint32_t p) { return (p & 0xffffff) != 0; }));
      const Canvas pic = picture("blk-play.png");
      const bool scored = hud.found && hud.score1 > 0 && hud.top > 0;
      // The speed gadget reads Black Label's own frame counter (gadgets.cpp, kMemory): a full window of frames, the
      // counter as work RAM holds it, behind the board's frame count and going up.
      const uint64_t board = machine_ ? machine_->frame() : 0;
      const uint32_t counter = machine_ ? read_frame_counter(*machine_, gadget_memory("ibarablk")) : 0;
      const SpeedMeter &sm = gadgets_.speed();
      const bool speed_ok = gadgets_.reads_memory() && gadgets_.counter() == counter && counter > 0 && counter < board &&
                            sm.frames() == SpeedMeter::kWindow && sm.advances() > 0;
      const bool ok =
          mode_ == Mode::kGame && game_ == &blk && c->coin && scored && lit > 20000 && pic.wrote && speed_ok;
      std::string note = std::string(mode_ == Mode::kGame ? "in play" : "NOT in play") + " at frame " +
                         std::to_string(machine_ ? machine_->frame() : 0) + ", coin at " + std::to_string(c->coin) +
                         ", ship and type chosen at +200 and +300, fire held from +400; " + std::to_string(lit) +
                         " lit pixels; the game's score line: " +
                         (hud.found ? "1P " + std::to_string(hud.score1) + ", high " + std::to_string(hud.top) +
                                          (hud.score1 > 0 ? " (points scored)" : " (NOTHING SCORED)") + "; text: " +
                                          hud.around.substr(0, 90)
                                    : "NOT FOUND") +
                         "; the speed gadget " +
                         (gadgets_.reads_memory() ? "reads the game's frame counter" : "does NOT read a frame counter") +
                         ": " + std::to_string(gadgets_.counter()) + " (work RAM holds " + std::to_string(counter) +
                         "), the game's frames done in " + std::to_string(sm.advances()) + " of the last " +
                         std::to_string(sm.frames()) + " board frames, " + std::to_string(sm.percent()) + "%";
      step("blk-play", ok, "blk-play.png", note);
      st_->shot_native.clear();
      shot_wanted_ = true;  // a screenshot of Black Label's, for blk-data-separate
      return true;
    });
    // Its PNGs are written on a worker thread: wait for them (or two seconds) before going on.
    S_.push_back([this] {
      if (st_->shot_native.empty() && st_->stage_frames < 120) return false;
      g_blk.blk_shot_native = st_->shot_native;
      g_blk.blk_shot_shown = st_->shot_shown;
      return true;
    });
    // blk-state-exact: slot 1 saved from the pause menu, 300 frames run, loaded back, the same 300 frames again.
    static constexpr uint64_t kWindow = 300;
    struct Run {
      uint64_t saved = 0, loaded = 0;
      uint32_t ram[2]{}, pic[2]{};
      bool at[2]{};
      std::string file_game;
    };
    auto run = std::make_shared<Run>();
    auto window = [this, run](int i) {
      return [this, run, i] {
        const uint64_t at = run->saved + kWindow;
        if (mode_ == Mode::kGame && machine_->frame() < at && st_->stage_frames < 3000) return false;
        run->at[i] = machine_->frame() == at;
        run->ram[i] = machine_->ram_crc();
        run->pic[i] = machine_->picture_crc();
        return true;
      };
    };
    S_.push_back([this] {
      input_.press(ibara::Button::p1_b1, true);
      return true;
    });
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back(wait(16));
    auto paused = std::make_shared<UiState>();
    S_.push_back([this, paused, picture] {
      *paused = ui_state();  // what the pause menu shows beside the game: its score and top
      picture("blk-pause.png");
      return true;
    });
    select_entry(1);  // Save state
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    select_lr(Page::kStates, 0);
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 30; });
    S_.push_back([this, run] {
      run->saved = mode_ == Mode::kGame && slot_heads_[0].used ? slot_heads_[0].frame : 0;
      return true;
    });
    S_.push_back(window(0));
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back(wait(16));
    select_entry(2);  // Load state
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    select_lr(Page::kStates, 0);
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this, run] {
      input_.press(ibara::Button::p1_b1, true);
      run->loaded = mode_ == Mode::kGame ? machine_->frame() : 0;
      return true;
    });
    S_.push_back(window(1));
    S_.push_back([=, this, &blk] {
      collect_save_job(true);
      const std::filesystem::path file = state_file(opt_.data, blk.id, 0);
      const StateHead head = read_state_head(file);
      const bool equal = run->ram[0] == run->ram[1] && run->pic[0] == run->pic[1];
      const bool scored = paused->score > 0 && paused->top > 0 && head.score > 0;
      const bool ok = run->saved > 0 && run->loaded == run->saved && run->at[0] && run->at[1] && equal &&
                      head.used && head.game == blk.id && head.frame == run->saved && scored && st_->state_error.empty();
      std::string note = "saved to slot 1 at frame " + std::to_string(run->saved) + ", fire held; 300 frames later RAM " +
                         hex32(run->ram[0]) + " picture " + hex32(run->pic[0]) + (run->at[0] ? "" : " (NOT at that frame)") +
                         "; loaded back " + (run->loaded == run->saved ? "to the same frame" : "to frame " + std::to_string(run->loaded)) +
                         ", 300 frames later RAM " + hex32(run->ram[1]) + " picture " + hex32(run->pic[1]) +
                         (run->at[1] ? "" : " (NOT at that frame)") + (equal ? ": the same" : ": DIFFERENT") + "; the file " +
                         path_to_utf8(std::filesystem::relative(file, opt_.data)) + " is " +
                         (head.used ? "Black Label's (game " + head.game + ")" : "NOT THERE") +
                         "; the pause menu showed score " + std::to_string(paused->score) + " and top " +
                         std::to_string(paused->top) + " (blk-pause.png), the slot holds score " +
                         std::to_string(head.score) + (scored ? "" : " (a score is MISSING)") +
                         (st_->state_error.empty() ? "" : "; error: " + st_->state_error);
      step("blk-state-exact", ok, "", note);
      input_.press(ibara::Button::p1_b1, false);
      return true;
    });
    // blk-replay-exact: Quit to menu keeps the credit as a replay; played back from Replays, fast-forwarded.
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back(wait(16));
    select_entry(6);  // Quit to menu
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    select_entry(2);  // Replays
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    struct Watch {
      std::filesystem::path file;
      bool page = false;
    };
    auto watch = std::make_shared<Watch>();
    S_.push_back([this, watch] {
      watch->page = ui_->page() == Page::kReplays && !replays_.empty() && ui_->selection(Page::kReplays) == 0;
      if (!replays_.empty()) watch->file = replays_[0].file;
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back([this] { return (mode_ == Mode::kGame && player_) || st_->stage_frames > 30; });
    S_.push_back([this] {
      push_key(window_, SDL_SCANCODE_INSERT, true);
      return true;
    });
    S_.push_back([this] { return replay_done_ || !player_ || st_->stage_frames > 6000; });
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &blk] {
      push_key(window_, SDL_SCANCODE_INSERT, false);
      Replay file;
      const std::string err = watch->file.empty() ? "no replay listed" : load_replay(watch->file, file);
      const bool under = !watch->file.empty() && watch->file.parent_path() == replays_dir(opt_.data, blk.id);
      const bool ended = replay_done_ && ui_->page() == Page::kReplayEnd;
      const bool same = err.empty() && st_->replay_end_frame == file.frames && st_->replay_end_ram == file.end_ram &&
                        st_->replay_end_picture == file.end_picture;
      const Canvas pic = picture("blk-replay-end.png");
      const bool ok = watch->page && under && file.game == blk.id && file.credit && ended && same && replay_exact_ &&
                      file.score > 0 && pic.wrote;
      std::string note = std::string(watch->page ? "Replays listed the credit first" : "the credit was NOT listed first") +
                         " (" + (watch->file.empty() ? "no file" : path_to_utf8(std::filesystem::relative(watch->file, opt_.data))) +
                         ", game " + file.game + ", score " + std::to_string(file.score) +
                         (file.score > 0 ? "" : " (NO SCORE KEPT)") + ", " + std::to_string(file.frames) + " frames, " +
                         std::to_string(file.inputs.size()) + " inputs and a state load); " +
                         (ended ? "played back to its end" : "did NOT play to its end") + " at frame " +
                         std::to_string(st_->replay_end_frame) + ": RAM " + hex32(st_->replay_end_ram) + " picture " +
                         hex32(st_->replay_end_picture) + ", the credit ended with " + hex32(file.end_ram) + " " +
                         hex32(file.end_picture) + (same ? " (the same)" : " (DIFFERENT)") +
                         (replay_exact_ ? "; the end page says it matched" : "; the end page says it DIFFERS") +
                         (err.empty() ? "" : "; " + err);
      step("blk-replay-exact", ok, "blk-replay-end.png", note);
      return true;
    });
    select_entry(1);  // Back to replays
    press(SDL_SCANCODE_RETURN);
    S_.push_back([this] { return !player_ || st_->stage_frames > 10; });
    S_.push_back(wait(8));
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == 9) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    // blk-wrong-set: Ibara's set offered to Black Label's card (its game data panel, Change location).
    struct Wrong {
      bool opened = false, panel = false;
      std::string set_before;
    };
    auto wrong = std::make_shared<Wrong>();
    S_.push_back([this, wrong, &blk, blk_index] {
      wrong->opened = mode_ == Mode::kMenu && ui_->page() == Page::kGameSelect && game_ == &blk && machine_ &&
                      ui_->selection(Page::kGameSelect) == blk_index;
      wrong->set_before = settings_.rom_set[blk.id];
      return true;
    });
    press(SDL_SCANCODE_TAB);  // its card's Game data
    S_.push_back(wait(kSettle));
    select_entry(1);  // Change location
    S_.push_back([this, wrong, blk_index] {
      wrong->panel = ui_->page() == Page::kGameData && gd_.game == blk_index;
      st_->planted_pick = g_blk.ibara_set;
      st_->check_done = false;
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back([this] { return st_->check_done || st_->stage_frames > 1200; });
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &blk] {
      const GameDataView v = game_data_view();
      const Canvas pic = picture("blk-wrong-set.png");
      const std::string ibara_name = game_by_id("ibara")->title_en;
      const bool named = v.verdict.find(ibara_name) != std::string::npos && v.verdict.find(blk.title_en) != std::string::npos;
      bool each = v.files.size() == std::size(blk.files);
      for (size_t i = 0; each && i < v.files.size(); ++i)
        each = v.files[i].first == blk.files[i].name && !v.files[i].second.empty();
      const bool u4 = !v.files.empty() && v.files[0].second.find("ibara_u4") != std::string::npos;
      const bool kept = settings_.rom_set[blk.id] == wrong->set_before && game_ == &blk && machine_ != nullptr;
      // A set of Black Label's that has gone (moved, as from its tile's --rom): the screen that refuses it is about
      // Black Label, naming its MAME set.
      const std::filesystem::path gone = opt_.data / "moved-away" / "ibarablk.zip";
      const RomSetResult moved = read_rom_set(gone, &blk);
      std::vector<std::pair<std::string, std::string>> moved_rows;
      for (const RomProblem &p : moved.problems) moved_rows.emplace_back(p.file, describe(p));
      const Message mm = bad_rom_set_message(shown_path(gone), moved_rows, moved.game);
      const std::string lead = mm.paragraphs.empty() ? "" : mm.paragraphs[0];
      const bool moved_ok = moved.game == &blk && !moved.problems.empty() &&
                            lead.find(blk.mame_set) != std::string::npos;
      const bool ok = wrong->opened && wrong->panel && st_->check_done && v.checked && !v.check_ok && named && each &&
                      u4 && kept && moved_ok && pic.wrote;
      std::string files;
      for (const auto &[f, what] : v.files) files += (files.empty() ? "" : "; ") + f + ": " + (what.empty() ? "matches" : what);
      std::string note = std::string(wrong->opened ? "the game select opened with Black Label behind it" : "NOT on the game select with Black Label") +
                         "; " + path_to_utf8(g_blk.ibara_set.filename()) + " chosen on its game data panel" +
                         (wrong->panel ? "" : " (NOT its panel)") + ": " + (v.checked ? "checked" : "NOT checked") +
                         ", headline \"" + v.verdict + "\"" + (named ? "" : " (does NOT name both games)") + "; " + files +
                         (each ? "" : " (NOT each of Black Label's files with its fault)") + "; " +
                         (kept ? "its own set kept and still running" : "its set was REPLACED or stopped") +
                         "; a moved set given for Black Label is refused with \"" + lead + "\"" +
                         (moved_ok ? "" : " (NOT Black Label's)");
      step("blk-wrong-set", ok, "blk-wrong-set.png", note);
      return true;
    });
    press(SDL_SCANCODE_ESCAPE);  // back to the cards
    S_.push_back(wait(kSettle));
    // Over to Ibara: its card chosen, its set checked again, its title menu.
    select_lr(Page::kGameSelect, 0);
    press(SDL_SCANCODE_RETURN);
    S_.push_back([this] {
      return (ui_->page() == Page::kTitle && game_ == game_by_id("ibara") && machine_ && !check_job_.valid()) ||
             st_->stage_frames > 1200;
    });
    S_.push_back(wait(kSettle));
    S_.push_back([this, &blk, picture] {
      g_blk.switched = ui_->page() == Page::kTitle && game_ == game_by_id("ibara") && machine_ &&
                       settings_.last_game == "ibara";
      g_blk.switch_note = std::string("Ibara's card chosen: ") +
                          (g_blk.switched ? "its set checked again and its title menu opened" : "it did NOT go over to Ibara");
      g_blk.blk_mid = listing(game_dir(opt_.data, blk.id));
      picture("blk-switch-title.png");  // for a person to look at
      return true;
    });
    select_entry(0);
    press(SDL_SCANCODE_RETURN);
    credit(500);
    S_.push_back([this] {
      shot_wanted_ = true;
      return true;
    });
    S_.push_back(wait(20));
    S_.push_back([this] {
      collect_screenshots();
      return !st_->shot_native.empty() || st_->stage_frames > 600;
    });
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back(wait(16));
    select_entry(6);  // Quit to menu: Ibara's credit kept as its replay, its scores saved
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &blk] {
      std::vector<std::string> wrong_place;
      // Every replay and state under a game's folder is that game's (a replay is named for its game, too).
      auto check_folder = [&](const GameDesc &g, int &replays, int &states) {
        const std::filesystem::path dir = game_dir(opt_.data, g.id);
        for (const auto &[rel, v] : listing(dir)) {
          const std::filesystem::path p = dir / path_from_utf8(rel);
          if (p.extension() == ".toml" && p.parent_path().filename() == "replays") {
            Replay r;
            const std::string e = load_replay(p, r);
            const std::string name = path_to_utf8(p.filename());
            if (!e.empty() || r.game != g.id || name.rfind(std::string(g.id) + "-", 0) != 0)
              wrong_place.push_back(g.id + std::string("/") + rel + " is " + (e.empty() ? r.game + "'s" : e));
            ++replays;
          }
          if (p.extension() == ".state") {
            const StateHead h = read_state_head(p);
            if (h.game != g.id) wrong_place.push_back(g.id + std::string("/") + rel + " is " + h.game + "'s");
            ++states;
          }
        }
      };
      const GameDesc &ibara = *game_by_id("ibara");
      int ib_replays = 0, ib_states = 0, bk_replays = 0, bk_states = 0;
      check_folder(ibara, ib_replays, ib_states);
      check_folder(blk, bk_replays, bk_states);
      // What each game's session wrote in the other's folder: nothing.
      // (But for Ibara's own art, cut from Ibara's set for its card while Black Label's session showed the cards.)
      std::vector<std::string> in_ibara, ibara_art;
      for (const std::string &ch : changes(g_blk.ibara_before, g_blk.ibara_after_blk))
        (ch.rfind("+ cache", 0) == 0 ? ibara_art : in_ibara).push_back(ch);
      const std::vector<std::string> in_blk = changes(g_blk.blk_mid, listing(game_dir(opt_.data, blk.id)));
      // Each game's screenshot in its own folder; each game's scores in its own saves.
      std::error_code ec;
      const bool blk_shot = !g_blk.blk_shot_native.empty() && std::filesystem::is_regular_file(g_blk.blk_shot_native, ec) &&
                            g_blk.blk_shot_native.parent_path() == game_dir(opt_.data, blk.id) / "screenshots";
      const bool ib_shot = !st_->shot_native.empty() && std::filesystem::is_regular_file(st_->shot_native, ec) &&
                           st_->shot_native.parent_path() == game_dir(opt_.data, ibara.id) / "screenshots";
      std::string warning;
      const std::optional<Eeprom> ib_nv = load_eeprom(eeprom_path(opt_.data, ibara.id), warning);
      const std::optional<Eeprom> bk_nv = load_eeprom(eeprom_path(opt_.data, blk.id), warning);
      const bool nv = ib_nv && bk_nv && saved_eeprom_ && *ib_nv == *saved_eeprom_ && *ib_nv != *bk_nv;
      // Nothing beside the games' folders but settings.toml.
      std::vector<std::string> stray;
      for (const auto &e : std::filesystem::directory_iterator(opt_.data, ec)) {
        const std::string n = path_to_utf8(e.path().filename());
        if (n != "settings.toml" && n != ibara.id && n != blk.id) stray.push_back(n);
      }
      const bool ok = g_blk.switched && wrong_place.empty() && in_ibara.empty() && in_blk.empty() && ib_replays >= 1 &&
                      bk_replays >= 1 && bk_states >= 1 && blk_shot && ib_shot && nv && stray.empty();
      std::string note = g_blk.switch_note + "; ibara/ holds " + std::to_string(ib_replays) + " replay(s), " +
                         std::to_string(ib_states) + " state(s); ibarablk/ " + std::to_string(bk_replays) + " replay(s), " +
                         std::to_string(bk_states) + " state(s); " +
                         (wrong_place.empty() ? "each is its own folder's game's" : "IN THE WRONG PLACE: " + listed(wrong_place)) +
                         "; Black Label's session changed in ibara/: " + listed(in_ibara) +
                         (ibara_art.empty() ? "" : " but Ibara's card art cut from its set (" + listed(ibara_art) + ")") +
                         "; Ibara's session changed in ibarablk/: " + listed(in_blk) + "; Black Label's screenshot " +
                         (blk_shot ? "in ibarablk/screenshots" : "NOT in ibarablk/screenshots") + ", Ibara's " +
                         (ib_shot ? "in ibara/screenshots" : "NOT in ibara/screenshots") + "; each game's saves/eeprom.nv " +
                         (nv ? "its own (Ibara's the one its board saved, Black Label's different)" : "NOT each its own") +
                         (stray.empty() ? "" : "; ALSO in the data folder: " + listed(stray));
      step("blk-data-separate", ok, "", note);
      quit_ = true;
      return true;
    });
  }
}

}  // namespace rg
