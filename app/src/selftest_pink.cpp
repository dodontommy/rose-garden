// Pink Sweets' self-test. After the other starts, when ROSEGARDEN_SELFTEST_ROMS (set by the smoke gate) holds
// pinkswts.zip; otherwise each of its steps is reported skipped, saying why. Two starts in a fresh data folder:
//   10. --play pinkswts with a --rom for it and for each other game whose set is there, as Pink Sweets' tile in
//       RecompLauncher starts the program, and the first set this folder is given is Pink Sweets': the guide checks
//       its set, then its title menu with its own art and in its own colours (pink-title-menu); the game select, each
//       card with its own game's art, the others (never run in this folder) cut from their sets while the cards are
//       shown (pink-card-ready); the three cards measured for balance at 1920 x 1080 and 1280 x 720
//       (three-games-select); a credit past the ship select into the stage, points scored (pink-play); a state saved
//       and loaded back (pink-state-exact); Quit to menu, and the credit's replay played back (pink-replay-exact);
//   11. no game named: the game select, Pink Sweets (played last) behind it; Ibara's set offered to Pink Sweets' card
//       (pink-wrong-set); Ibara's card chosen, so the program goes over to Ibara (its menus in its own colours again),
//       and a short credit of Ibara's; then every file in the folder checked for the game it belongs to
//       (pink-data-separate).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>

#include "app.h"
#include "ink_log.h"
#include "run_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

constexpr int kSettle = 48;  // loops for a page's motion to settle before its picture
constexpr const char *kSteps[] = {"pink-card-ready",   "pink-title-menu",    "pink-play",
                                  "pink-state-exact",  "pink-replay-exact",  "pink-data-separate",
                                  "pink-wrong-set",    "three-games-select"};

// What the Pink Sweets starts share (they run one after the other in this process).
struct Shared {
  std::filesystem::path first;  // the self-test's first start's data folder (Ibara's art is kept there)
  std::filesystem::path ibara_set, pink_set;
  std::map<std::string, std::filesystem::path> others;  // each other game's set given (by id)
  std::map<std::string, Listing> before, after_pink;     // the other games' folders before start 10 and after it
  Listing pink_mid;                                      // pinkswts/ once start 11 went over to Ibara
  std::filesystem::path pink_shot_native;
  bool welcome_pink = false, screen_pink = false;
  std::string switch_note;
  bool switched = false;
};
Shared g_pink;

const GameDesc &pink_sweets() { return *game_by_id("pinkswts"); }
int index_of(const GameDesc &g) { return static_cast<int>(&g - games().data()); }

// Which colour family carries the list's selected entry at the canvas's left edge, where only the band reaches: its
// pixels counted in a strip 8-60 px from the left, bright pink ones (Pink Sweets' band) and grey-teal ones (Ibara's).
struct BandInk {
  int pink = 0, teal = 0;
};
BandInk band_ink(const std::vector<uint8_t> &rgb, int w, int h) {
  BandInk b;
  if (rgb.size() < static_cast<size_t>(w) * h * 3) return b;
  for (int y = 0; y < h; ++y)
    for (int x = 8; x < std::min(60, w); ++x) {
      const uint8_t *p = &rgb[(static_cast<size_t>(y) * w + x) * 3];
      const int r = p[0], g = p[1], bl = p[2];
      if (r >= 140 && r > g + 50 && bl > g) ++b.pink;
      if (g > r + 10 && bl > r + 10 && g > 90) ++b.teal;
    }
  return b;
}

}  // namespace

void pink_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::error_code ec;
  const std::filesystem::path zip =
      roms && *roms ? path_from_utf8(roms) / (std::string(pink_sweets().mame_set) + ".zip") : std::filesystem::path();
  if (zip.empty() || !std::filesystem::is_regular_file(zip, ec) || !options.game) {
    const std::string why =
        !roms || !*roms ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no Pink Sweets set is known"
                        : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms +
                              " (the Pink Sweets steps run where that set is)";
    for (const char *s : kSteps) log.steps.push_back({s, true, "", why});
    return;
  }
  g_pink = Shared{};
  g_pink.first = first;
  g_pink.ibara_set = *options.game;
  g_pink.pink_set = zip;
  // The other games' sets: Ibara's (the one the self-test was given), Black Label's where it is beside Pink Sweets'.
  for (const GameDesc &g : games()) {
    if (&g == &pink_sweets()) continue;
    const std::filesystem::path p = g.id == std::string("ibara") ? *options.game
                                                                 : path_from_utf8(roms) / (std::string(g.mame_set) + ".zip");
    if (std::filesystem::is_regular_file(p, ec)) g_pink.others[g.id] = p;
  }
  const size_t steps_before = log.steps.size();
  // A fresh folder, nothing in it: the first game it is given is Pink Sweets. The others' card art is cut there from
  // their sets while the game select is shown (they have never run in this folder).
  const std::filesystem::path data = options.data / "selftest-pink";
  std::filesystem::remove_all(data, ec);
  for (const auto &[id, p] : g_pink.others) g_pink.before[id] = listing(game_dir(data, id));
  Options o = options;
  o.game.reset();
  o.play = pink_sweets().id;
  o.roms = {{pink_sweets().id, zip}};
  for (const auto &[id, p] : g_pink.others) o.roms[id] = p;
  o.log = &log;
  o.data = data;
  o.selftest_phase = 10;
  {
    App app(o);
    app.run();
  }
  for (const auto &[id, p] : g_pink.others) g_pink.after_pink[id] = listing(game_dir(data, id));
  o.play.reset();
  o.roms.clear();
  o.selftest_phase = 11;
  {
    App app(o);
    app.run();
  }
  // A step a start never reached is reported failed.
  for (const char *s : kSteps) {
    bool seen = false;
    for (size_t i = steps_before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == s;
    if (!seen) log.steps.push_back({s, false, "", "the Pink Sweets starts ended before this step"});
  }
}

void App::add_pink_steps() {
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
  // The menus as a display of w x h shows them, into a target of that size: the picture and the words drawn.
  struct Sized {
    Canvas c;
    std::vector<InkBox> boxes;
  };
  auto sized = [this](int w, int h, const std::string &file) {
    Sized out;
    SDL_Texture *t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!t) return out;
    use_palette(palette_of(game_));
    SDL_SetRenderTarget(renderer_, t);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    ui_->draw(ui_state(), w, h, ui_now());
    log.on = false;
    out.boxes = std::move(log.boxes);
    log.boxes.clear();
    if (SDL_Surface *got = SDL_RenderReadPixels(renderer_, nullptr)) {
      if (SDL_Surface *conv = SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGB24)) {
        out.c.w = conv->w;
        out.c.h = conv->h;
        out.c.rgb.resize(static_cast<size_t>(conv->w) * conv->h * 3);
        for (int y = 0; y < conv->h; ++y)
          std::copy_n(static_cast<const uint8_t *>(conv->pixels) + static_cast<size_t>(y) * conv->pitch,
                      static_cast<size_t>(conv->w) * 3, out.c.rgb.data() + static_cast<size_t>(y) * conv->w * 3);
        SDL_DestroySurface(conv);
        out.c.wrote = write_png(st_->out / file, out.c.rgb, out.c.w, out.c.h);
      }
      SDL_DestroySurface(got);
    }
    SDL_SetRenderTarget(renderer_, nullptr);
    SDL_DestroyTexture(t);
    return out;
  };
  // A game's art as its cache keeps it in this data folder.
  auto kept_art = [this](const GameDesc &g) {
    ArtSet set;
    read_art_cache(game_dir(opt_.data, g.id) / "cache", g, set);
    return set;
  };
  // A credit: coin, Start, the ship and its type confirmed, then fire held into the stage, by the program's own
  // presses (the replay records them as the player's). Timed from the frame play begins at; `until` frames after
  // the coin it is done. Pink Sweets shows how to play after Start, then its character select.
  struct Credit {
    uint64_t coin = 0;
  };
  // Before Play: the board stands where it waits for it (as selftest_blk.cpp's before_play, which says why).
  auto before_play = [&] {
    S_.push_back([this] { return (machine_ && machine_->frame() >= boot_hold_frame()) || st_->stage_frames > 3000; });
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
  const GameDesc &pink = pink_sweets();
  const int pink_index = index_of(pink);
  const GameDesc &ibara = *game_by_id("ibara");

  if (opt_.selftest_phase == 10) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    // The guide: Pink Sweets is the first game this folder was given; its set came on the command line, so the guide's second step
    // is the screen's.
    S_.push_back([this, &pink] {
      g_pink.welcome_pink = mode_ == Mode::kMenu && ui_->page() == Page::kWelcome && game_ == &pink;
      return true;
    });
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    S_.push_back([this, &pink, picture] {
      g_pink.screen_pink = ui_->page() == Page::kOrientation && game_ == &pink && set_shown_ == shown_path(g_pink.pink_set);
      picture("pink-first-run.png");  // for a person to look at; checked in pink-title-menu
      return true;
    });
    press(SDL_SCANCODE_TAB);  // skip the rest of the guide
    S_.push_back(wait(70));
    // pink-title-menu: the title menu, then its Settings, whose pictures are Pink Sweets' own (its metal rose on
    // Sound, its emblem on System) at a modest scale: these pieces are small, and are not blown up to fill the room.
    struct Title {
      bool ok = false;
      std::string note;
    };
    auto title = std::make_shared<Title>();
    S_.push_back([=, this, &pink, &ibara] {
      const Canvas c = picture("pink-title-menu.png");
      const ArtSet set = kept_art(pink);
      const auto logo = set.pieces.find("logo");
      const Found f = logo == set.pieces.end() ? Found{} : find_piece(c.rgb, c.w, c.h, logo->second, 2, 6);
      const auto fig = set.pieces.find("sisters");
      const Found ff = fig == set.pieces.end() ? Found{} : find_piece(c.rgb, c.w, c.h, fig->second, 2, 4);
      // The logo is Pink Sweets' own: Ibara's (cut by the self-test's first start, in its folder) is not drawn.
      const ArtSet ib = [&] {
        ArtSet s;
        read_art_cache(game_dir(g_pink.first, ibara.id) / "cache", ibara, s);
        return s;
      }();
      const auto ilogo = ib.pieces.find("logo");
      const Found fi = ilogo == ib.pieces.end() ? Found{} : find_piece(c.rgb, c.w, c.h, ilogo->second, 2, 6);
      // Its own colours: the palette in use is Pink Sweets', and the band carrying the selected entry is pink.
      const BandInk band = band_ink(c.rgb, c.w, c.h);
      const bool colours = current_palette() == palette_of(&pink) && band.pink > 2000 && band.teal < 100;
      const Settings disk = [this] {
        std::string w;
        return load_settings(opt_.data, w);
      }();
      const bool guide = g_pink.welcome_pink && g_pink.screen_pink && disk.first_run_done;
      const bool all = set.pieces.size() == pink.art.pieces.size() && art_.ok();
      const bool type = art_.type().ok(Face::kSmall) && art_.type().ok(Face::kLarge);
      const bool ok = mode_ == Mode::kMenu && ui_->page() == Page::kTitle && game_ == &pink && machine_ && guide &&
                      all && type && f.match >= 0.9f && ff.match >= 0.9f && (ilogo == ib.pieces.end() || fi.match < 0.5f) &&
                      colours && c.wrote;
      std::string note =
          std::string("started with --play pinkswts in a fresh folder: the guide ") +
          (g_pink.welcome_pink ? "opened for Pink Sweets" : "did NOT open for Pink Sweets") + ", its second step " +
          (g_pink.screen_pink ? "set up the screen (pink-first-run.png)" : "was NOT the screen's") +
          ", skipped to " + (ui_->page() == Page::kTitle ? "the title menu" : "SOMETHING ELSE") + " of " +
          (game_ ? game_->title_en : "NO GAME") + (disk.first_run_done ? "" : "; settings.toml does NOT record the guide") +
          "; " + std::to_string(set.pieces.size()) + " of " + std::to_string(pink.art.pieces.size()) +
          " art pieces cut from its own set into pinkswts/cache" +
          (art_job_.problem().empty() ? "" : " (" + art_job_.problem() + ")") + "; its lettering " +
          (type ? "cut (the small and large alphabets)" : "NOT cut") + "; " + found_note("its logo ピンクスウィーツ", f) +
          "; " + found_note("its title's twin", ff) + "; Ibara's logo " +
          (ilogo == ib.pieces.end() ? "not at hand to compare" : fi.match < 0.5f ? "is not drawn" : "IS DRAWN") +
          "; the palette in use is " + (current_palette() == palette_of(&pink) ? "Pink Sweets'" : "NOT Pink Sweets'") +
          ", the band's edge holds " + std::to_string(band.pink) + " pink and " + std::to_string(band.teal) +
          " grey-teal pixels";
      title->ok = ok;
      title->note = note;
      return true;
    });
    // Its Settings: Sound (tab 1) shows the metal rose, System (tab 4) the emblem.
    select_entry(3);
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(4));
    struct Tab {
      int tab;
      const char *piece, *file;
    };
    for (const Tab &visit : {Tab{1, "metal_rose", "pink-settings-sound.png"}, Tab{4, "emblem", "pink-settings-system.png"}}) {
      const int tab = visit.tab;
      const std::string piece = visit.piece, file = visit.file;
      S_.push_back([this, tab] {  // to the tab, whichever page it opened on
        if (ui_->page() != Page::kSettings) return st_->stage_frames > 120;
        if (ui_->tab() == tab) return true;
        push_key(window_, ui_->tab() > tab ? SDL_SCANCODE_Q : SDL_SCANCODE_E, true);
        push_key(window_, ui_->tab() > tab ? SDL_SCANCODE_Q : SDL_SCANCODE_E, false);
        return false;
      });
      S_.push_back(wait(kSettle));
      S_.push_back([=, this, &pink] {
        const Canvas c = picture(file);
        const ArtSet set = kept_art(pink);
        const auto p = set.pieces.find(piece);
        const Found f = p == set.pieces.end() ? Found{} : find_piece(c.rgb, c.w, c.h, p->second, 1, 8);
        // At most 4x at 1080 rows (these pieces are 60 to 80 px): the picture's longer side under 480 px * scale.
        const float most = std::max(1.0f, std::floor(4.0f * static_cast<float>(c.h) / 1080.0f + 0.01f));
        const bool here = ui_->page() == Page::kSettings && ui_->tab() == tab && f.match >= 0.9f &&
                          static_cast<float>(f.k) <= most && c.wrote;
        title->ok = title->ok && here;
        title->note += "; Settings tab " + std::to_string(tab) +
                       (ui_->page() == Page::kSettings && ui_->tab() == tab ? "" : " (NOT SHOWN)") + ": " +
                       found_note(("its " + piece).c_str(), f) +
                       (f.match > 0 && static_cast<float>(f.k) > most ? " (TOO LARGE)" : "") + " (" + file + ")";
        return true;
      });
    }
    press(SDL_SCANCODE_ESCAPE);  // back to the title
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const bool back = ui_->page() == Page::kTitle;
      step("pink-title-menu", title->ok && back, "pink-title-menu.png",
           title->note + (back ? "" : "; Back from Settings did NOT return to the title"));
      return true;
    });
    // pink-card-ready: up to the game select, each card with its own game's card art and Ready. The others have none
    // kept in this folder: each is cut from its set while the cards are shown, one after the other.
    struct Cut {
      std::set<std::string> kept_before;
      bool began = false, ended = false;
      uint64_t t0 = 0;
      double seconds = 0;
    };
    auto cut = std::make_shared<Cut>();
    S_.push_back([=, this] {
      for (const auto &[id, p] : g_pink.others)
        if (!kept_art(*game_by_id(id)).pieces.empty()) cut->kept_before.insert(id);
      return true;
    });
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back([this, cut] {
      cut->began = cut->began || cards_.busy();
      if (!cut->began && st_->stage_frames < 60) return false;
      cut->t0 = SDL_GetTicksNS();
      return true;
    });
    // Every card's art cut (the cutting goes on to the next card while the cards are shown).
    S_.push_back([=, this] {
      const uint64_t now = SDL_GetTicksNS();
      size_t have = 0;
      for (const auto &[id, p] : g_pink.others) have += !kept_art(*game_by_id(id)).pieces.empty();
      if ((cards_.busy() || have < g_pink.others.size()) && now - cut->t0 < 240'000'000'000ull) return false;
      cut->ended = !cards_.busy() && have == g_pink.others.size();
      cut->seconds = static_cast<double>(now - cut->t0) / 1e9;
      return true;
    });
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &pink] {
      const std::vector<InkBox> boxes = words();
      const Canvas c = picture("pink-card-ready.png");
      // Each card's picture found where its card is: Pink Sweets' (running) and every other game's, from its cache.
      std::string found;
      bool all_found = true;
      int pink_x = -1;
      std::vector<std::pair<int, std::string>> order;
      for (const GameDesc &g : games()) {
        if (&g != &pink && !g_pink.others.count(g.id)) continue;
        const ArtSet set = kept_art(g);
        const Found f = find_piece(c.rgb, c.w, c.h, card_picture(set, g.art), 1, 3);
        all_found = all_found && f.match >= 0.9f;
        found += "; " + found_note((std::string(g.title_en) + "'s card art").c_str(), f);
        if (f.match > 0) order.emplace_back(f.x, g.id);
        if (&g == &pink) pink_x = f.x;
      }
      std::sort(order.begin(), order.end());
      std::string want_order, got_order;
      for (const GameDesc &g : games())
        if (&g == &pink || g_pink.others.count(g.id)) want_order += std::string(want_order.empty() ? "" : ", ") + g.id;
      for (const auto &[x, id] : order) got_order += (got_order.empty() ? "" : ", ") + id;
      int ready = 0, later = 0;
      for (const InkBox &b : boxes) {
        ready += upper(b.text) == upper(tr(S::kCardReady)) && b.region == "its card";
        later += upper(b.text) == upper(tr(S::kCardLater));
      }
      const int want_ready = 1 + static_cast<int>(g_pink.others.size());
      std::string kept;
      for (const auto &id : cut->kept_before) kept += " " + id;
      const bool cut_ok = cut->kept_before.empty() && cut->began && cut->ended;
      const bool ok = ui_->page() == Page::kGameSelect && ui_->selection(Page::kGameSelect) == pink_index &&
                      all_found && pink_x >= 0 && got_order == want_order && ready == want_ready && later == 0 &&
                      cut_ok && c.wrote;
      char secs[32];
      std::snprintf(secs, sizeof secs, "%.1f s", cut->seconds);
      std::string note = std::string(ui_->page() == Page::kGameSelect ? "the game select" : "NOT the game select") +
                         ", Pink Sweets' card " +
                         (ui_->selection(Page::kGameSelect) == pink_index ? "selected" : "NOT selected") + found +
                         "; left to right " + got_order + (got_order == want_order ? "" : " (want " + want_order + ")") +
                         "; the other games' art " +
                         (!cut->kept_before.empty() ? "WAS ALREADY KEPT for" + kept
                          : !cut->began          ? "was NOT cut while the cards were shown"
                          : !cut->ended          ? "was still being cut after " + std::string(secs)
                                                 : "was cut from their sets while the cards were shown (" +
                                                       std::string(secs) + "), kept in each game's cache") +
                         (cards_.problem().empty() ? "" : " (" + cards_.problem() + ")") + "; " + std::to_string(ready) +
                         " cards say Ready (want " + std::to_string(want_ready) + ": a set given for each), " +
                         std::to_string(later) + " say Later release";
      step("pink-card-ready", ok, "pink-card-ready.png", note);
      return true;
    });
    // three-games-select: the three cards, real, measured for balance as a 1920 x 1080 and a 1280 x 720 display show
    // them: equal cards, the row centred with equal gaps, every card on the screen between the heading and the keys,
    // each card's words inside it, and none overlapping another.
    S_.push_back([=, this] {
      std::string note;
      bool ok = ui_->page() == Page::kGameSelect;
      for (const auto &[w, h] : {std::pair{1920, 1080}, std::pair{1280, 720}}) {
        const std::string file = "three-games-select-" + std::to_string(w) + "x" + std::to_string(h) + ".png";
        const Sized s = sized(w, h, file);
        // The cards, from the boxes their words were set in, and their pictures, found on the picture itself.
        const std::vector<CardSeen> seen = measure_cards(s.c.rgb, s.c.w, s.c.h, s.boxes);
        std::vector<SDL_FRect> cards;
        for (const CardSeen &c : seen) cards.push_back(c.card);
        int outside = 0;
        for (const InkBox &b : s.boxes) {
          if (b.region != "its card") continue;
          const SDL_FRect &r = b.region_rect, &i = b.ink;
          if (i.x < r.x - 0.5f || i.y < r.y - 0.5f || i.x + i.w > r.x + r.w + 0.5f || i.y + i.h > r.y + r.h + 0.5f)
            ++outside;
        }
        bool same = cards.size() == games().size(), inside = same, apart = same;
        float left = 0, right = 0, gap0 = 0, gap1 = 0;
        if (same) {
          for (const SDL_FRect &r : cards) {
            same = same && std::abs(r.w - cards[0].w) < 1 && std::abs(r.h - cards[0].h) < 1;
            inside = inside && r.x >= 0 && r.x + r.w <= static_cast<float>(w) && r.y > static_cast<float>(h) * 0.15f &&
                     r.y + r.h < static_cast<float>(h) - 40.0f * static_cast<float>(h) / 1080.0f;
          }
          left = cards.front().x;
          right = static_cast<float>(w) - (cards.back().x + cards.back().w);
          gap0 = cards[1].x - (cards[0].x + cards[0].w);
          gap1 = cards[2].x - (cards[1].x + cards[1].w);
          apart = gap0 > 0 && gap1 > 0;
        }
        const bool centred = same && std::abs(left - right) <= 2.5f && std::abs(gap0 - gap1) <= 2.5f;
        // Each card's picture is its own game's, their tops in line, one height, and no wide empty band between a
        // picture's foot and its title's first ink. A fresh measure of what the player sees, not of the layout's own
        // numbers.
        const float scale = static_cast<float>(h) / 1080.0f;
        bool pictures = same;
        float gap_most = 0;
        std::string tops, gaps, talls;
        for (size_t i = 0; same && i < games().size(); ++i) {
          const CardSeen &c = seen[i];
          const ArtImage own = card_picture(kept_art(games()[i]), games()[i].art);
          const float off = own.px.empty() || c.art.h == 0 ? 255 : picture_difference(s.c.rgb, s.c.w, c.art, own);
          float word_top = c.card.y + c.card.h;
          for (const InkBox &b : c.words) word_top = std::min(word_top, b.ink.y);
          const float gap = word_top - static_cast<float>(c.art.y + c.art.h);
          pictures = pictures && off <= 6 && c.art.y == seen[0].art.y && c.art.h == seen[0].art.h;
          gap_most = std::max(gap_most, gap);
          char p[96];
          std::snprintf(p, sizeof p, "%s%s %.0f%s", i ? ", " : "", games()[i].id, static_cast<float>(c.art.y) - c.card.y,
                        off <= 6 ? "" : " (NOT ITS GAME'S PICTURE)");
          tops += p;
          std::snprintf(p, sizeof p, "%s%.0f", i ? ", " : "", gap);
          gaps += p;
          std::snprintf(p, sizeof p, "%s%d", i ? ", " : "", c.art.h);
          talls += p;
        }
        const bool balanced = pictures && gap_most <= 100 * scale;
        const bool here = same && inside && apart && centred && outside == 0 && balanced && s.c.wrote;
        ok = ok && here;
        char b[640];
        std::snprintf(b, sizeof b,
                      "%s%dx%d: %zu cards%s, %.0f px from the left edge and %.0f from the right, gaps %.0f and %.0f "
                      "px%s%s, %d words outside their card; pictures' tops below their card's (%s)%s, tall %s, "
                      "picture foot to title %s px (at most %.0f allowed)%s (%s)",
                      note.empty() ? "" : "; ", w, h, cards.size(), same ? " of one size" : " (NOT three of one size)",
                      left, right, gap0, gap1, centred ? " (centred)" : " (NOT CENTRED)",
                      inside ? ", all on screen between the heading and the keys" : ", NOT ALL ON SCREEN", outside,
                      tops.c_str(), pictures ? " in line" : " NOT IN LINE OR NOT FOUND", talls.c_str(), gaps.c_str(),
                      100 * scale, balanced ? " (balanced)" : " (NOT BALANCED)", file.c_str());
        note += b;
      }
      step("three-games-select", ok, "three-games-select-1920x1080.png", note);
      return true;
    });
    // pink-play: Enter on its card opens its title menu; Play, and a credit into the stage.
    select_lr(Page::kGameSelect, pink_index);
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    before_play();
    select_entry(0);
    press(SDL_SCANCODE_RETURN);
    auto c = credit(1300);
    S_.push_back([=, this, &pink] {
      // In play: the game's own score line shows points scored (only shots in a stage score), beside its top score.
      const HudText hud = find_hud(machine_->work_ram());
      const auto &scr = machine_->screen();
      const size_t lit = static_cast<size_t>(std::count_if(scr.begin(), scr.end(), [](uint32_t p) { return (p & 0xffffff) != 0; }));
      const Canvas pic = picture("pink-play.png");
      const bool scored = hud.found && hud.score1 > 0 && hud.top > 0;
      const bool ok =
          mode_ == Mode::kGame && game_ == &pink && c->coin && scored && !hud.stage.empty() && lit > 20000 && pic.wrote;
      std::string note = std::string(mode_ == Mode::kGame ? "in play" : "NOT in play") + " at frame " +
                         std::to_string(machine_ ? machine_->frame() : 0) + ", coin at " + std::to_string(c->coin) +
                         ", how to play passed and the character chosen at +200 and +300, fire held from +400; " +
                         std::to_string(lit) + " lit pixels; the game's score line: " +
                         (hud.found ? "1P " + std::to_string(hud.score1) + ", top " + std::to_string(hud.top) +
                                          (hud.score1 > 0 ? " (points scored)" : " (NOTHING SCORED)") + ", stage " +
                                          (hud.stage.empty() ? "NOT NAMED" : hud.stage) + "; text: " + hud.around.substr(0, 90)
                                    : "NOT FOUND") +
                         "; its gadgets come with a later task (the speed meter shows the board's own frames)";
      step("pink-play", ok, "pink-play.png", note);
      st_->shot_native.clear();
      shot_wanted_ = true;  // a screenshot of Pink Sweets', for pink-data-separate
      return true;
    });
    // Its PNGs are written on a worker thread: wait for them (or ten seconds, for a machine busy with the other
    // groups) before going on.
    S_.push_back([this] {
      if (st_->shot_native.empty() && st_->stage_frames < 600) return false;
      g_pink.pink_shot_native = st_->shot_native;
      return true;
    });
    // pink-state-exact: slot 1 saved from the pause menu, 300 frames run, loaded back, the same 300 frames again.
    static constexpr uint64_t kWindow = 300;
    struct Run {
      uint64_t saved = 0, loaded = 0;
      uint32_t ram[2]{}, pic[2]{};
      bool at[2]{};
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
      picture("pink-pause.png");
      return true;
    });
    select_entry(1);  // Save state
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    select_lr(Page::kStates, 0);
    S_.push_back(key(SDL_SCANCODE_RETURN));
    // Back in play once the menu acts on the key, however long a busy computer makes that (3000 loops only against never).
    S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 3000; });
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
      // The load waited for (it is made at the end of the loop the menu acts on the key in, before the next one's
      // frames), or a failure to load; 3000 loops only against never. Fire held again before a frame.
      if (mode_ != Mode::kGame && st_->state_error.empty() && st_->stage_frames < 3000) return false;
      input_.press(ibara::Button::p1_b1, true);
      run->loaded = mode_ == Mode::kGame ? machine_->frame() : 0;
      return true;
    });
    S_.push_back(window(1));
    S_.push_back([=, this, &pink] {
      collect_save_job(true);
      const std::filesystem::path file = state_file(opt_.data, pink.id, 0);
      const StateHead head = read_state_head(file);
      const bool equal = run->ram[0] == run->ram[1] && run->pic[0] == run->pic[1];
      const bool scored = paused->score > 0 && paused->top > 0 && head.score > 0;
      const bool ok = run->saved > 0 && run->loaded == run->saved && run->at[0] && run->at[1] && equal &&
                      head.used && head.game == pink.id && head.frame == run->saved && scored && st_->state_error.empty();
      std::string note = "saved to slot 1 at frame " + std::to_string(run->saved) + ", fire held; 300 frames on, RAM " +
                         hex32(run->ram[0]) + " picture " + hex32(run->pic[0]) + (run->at[0] ? "" : " (NOT at that frame)") +
                         "; loaded back " + (run->loaded == run->saved ? "to the same frame" : "to frame " + std::to_string(run->loaded)) +
                         ", 300 frames on, RAM " + hex32(run->ram[1]) + " picture " + hex32(run->pic[1]) +
                         (run->at[1] ? "" : " (NOT at that frame)") + (equal ? ": the same" : ": DIFFERENT") + "; the file " +
                         path_to_utf8(std::filesystem::relative(file, opt_.data)) + " is " +
                         (head.used ? "Pink Sweets' (game " + head.game + ")" : "NOT THERE") +
                         "; the pause menu showed score " + std::to_string(paused->score) + ", top " +
                         std::to_string(paused->top) + " and stage " + (paused->stage.empty() ? "(none)" : paused->stage) +
                         " (pink-pause.png), the slot holds score " + std::to_string(head.score) +
                         (scored ? "" : " (a score is MISSING)") +
                         (st_->state_error.empty() ? "" : "; error: " + st_->state_error);
      step("pink-state-exact", ok, "", note);
      input_.press(ibara::Button::p1_b1, false);
      return true;
    });
    // pink-replay-exact: Quit to menu keeps the credit as a replay; played back from Replays, fast-forwarded.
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
    S_.push_back([=, this, &pink] {
      push_key(window_, SDL_SCANCODE_INSERT, false);
      Replay file;
      const std::string err = watch->file.empty() ? "no replay listed" : load_replay(watch->file, file);
      const bool under = !watch->file.empty() && watch->file.parent_path() == replays_dir(opt_.data, pink.id);
      const bool ended = replay_done_ && ui_->page() == Page::kReplayEnd;
      const bool same = err.empty() && st_->replay_end_frame == file.frames && st_->replay_end_ram == file.end_ram &&
                        st_->replay_end_picture == file.end_picture;
      const Canvas pic = picture("pink-replay-end.png");
      const bool ok = watch->page && under && file.game == pink.id && file.credit && ended && same && replay_exact_ &&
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
      step("pink-replay-exact", ok, "pink-replay-end.png", note);
      return true;
    });
    select_entry(2);  // Back to replays (after The rank's story)
    press(SDL_SCANCODE_RETURN);
    S_.push_back([this] { return !player_ || st_->stage_frames > 10; });
    S_.push_back(wait(8));
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == 11) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    // pink-wrong-set: Ibara's set offered to Pink Sweets' card (its game data panel, Change location).
    struct Wrong {
      bool opened = false, panel = false;
      std::string set_before;
    };
    auto wrong = std::make_shared<Wrong>();
    S_.push_back([this, wrong, &pink, pink_index] {
      wrong->opened = mode_ == Mode::kMenu && ui_->page() == Page::kGameSelect && game_ == &pink && machine_ &&
                      ui_->selection(Page::kGameSelect) == pink_index;
      wrong->set_before = settings_.rom_set[pink.id];
      return true;
    });
    press(SDL_SCANCODE_TAB);  // its card's Game data
    S_.push_back(wait(kSettle));
    select_entry(1);  // Change location
    S_.push_back([this, wrong, pink_index] {
      wrong->panel = ui_->page() == Page::kGameData && gd_.game == pink_index;
      st_->planted_pick = g_pink.ibara_set;
      st_->check_done = false;
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back([this] { return st_->check_done || st_->stage_waited(120); });  // the check's thread
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &pink, &ibara] {
      const GameDataView v = game_data_view();
      const Canvas pic = picture("pink-wrong-set.png");
      const bool named = v.verdict.find(ibara.title_en) != std::string::npos && v.verdict.find(pink.title_en) != std::string::npos;
      bool each = v.files.size() == std::size(pink.files);
      for (size_t i = 0; each && i < v.files.size(); ++i)
        each = v.files[i].first == pink.files[i].name && !v.files[i].second.empty();
      const bool u4 = !v.files.empty() && v.files[0].second.find("ibara_u4") != std::string::npos;
      const bool kept = settings_.rom_set[pink.id] == wrong->set_before && game_ == &pink && machine_ != nullptr;
      // A set of Pink Sweets' that has gone (moved, as from its tile's --rom): the screen that refuses it is about
      // Pink Sweets, naming its MAME set.
      const std::filesystem::path gone = opt_.data / "moved-away" / "pinkswts.zip";
      const RomSetResult moved = read_rom_set(gone, &pink);
      const Message mm = bad_rom_set_message(shown_path(gone), moved.problems, moved.game);
      const std::string lead = mm.paragraphs.empty() ? "" : mm.paragraphs[0];
      const bool moved_ok = moved.game == &pink && !moved.problems.empty() && lead.find(pink.mame_set) != std::string::npos;
      const bool ok = wrong->opened && wrong->panel && st_->check_done && v.checked && !v.check_ok && named && each &&
                      u4 && kept && moved_ok && current_palette() == palette_of(&pink) && pic.wrote;
      std::string files;
      for (const auto &[f, what] : v.files) files += (files.empty() ? "" : "; ") + f + ": " + (what.empty() ? "matches" : what);
      std::string note = std::string(wrong->opened ? "the game select opened with Pink Sweets behind it" : "NOT on the game select with Pink Sweets") +
                         "; " + path_to_utf8(g_pink.ibara_set.filename()) + " chosen on its game data panel" +
                         (wrong->panel ? "" : " (NOT its panel)") + ": " + (v.checked ? "checked" : "NOT checked") +
                         ", headline \"" + v.verdict + "\"" + (named ? "" : " (does NOT name both games)") + "; " + files +
                         (each ? "" : " (NOT each of Pink Sweets' files with its fault)") + "; " +
                         (kept ? "its own set kept and still running" : "its set was REPLACED or stopped") +
                         "; a moved set given for Pink Sweets is refused with \"" + lead + "\"" +
                         (moved_ok ? "" : " (NOT Pink Sweets')") + "; drawn in " +
                         (current_palette() == palette_of(&pink) ? "Pink Sweets' colours (the game shown)"
                                                                 : "ANOTHER GAME'S COLOURS");
      step("pink-wrong-set", ok, "pink-wrong-set.png", note);
      return true;
    });
    press(SDL_SCANCODE_ESCAPE);  // back to the cards
    S_.push_back(wait(kSettle));
    // Over to Ibara: its card chosen, its set checked again, its title menu, in its own colours.
    select_lr(Page::kGameSelect, index_of(ibara));
    press(SDL_SCANCODE_RETURN);
    S_.push_back([this, &ibara] {
      return (ui_->page() == Page::kTitle && game_ == &ibara && machine_ && !check_job_.valid()) ||
             st_->stage_waited(120);  // the set checked again on a thread
    });
    S_.push_back(wait(70));
    S_.push_back([this, &pink, &ibara, picture] {
      const Canvas c = picture("pink-switch-title.png");
      const BandInk band = band_ink(c.rgb, c.w, c.h);
      const bool teal = current_palette() == palette_of(&ibara) && band.teal > 2000 && band.pink < 100;
      g_pink.switched = ui_->page() == Page::kTitle && game_ == &ibara && machine_ && settings_.last_game == "ibara" && teal;
      g_pink.switch_note = std::string("Ibara's card chosen: ") +
                           (ui_->page() == Page::kTitle && game_ == &ibara ? "its set checked again and its title menu opened"
                                                                          : "it did NOT go over to Ibara") +
                           ", its menus " + (teal ? "in Ibara's colours again" : "NOT in Ibara's colours") + " (" +
                           std::to_string(band.teal) + " grey-teal, " + std::to_string(band.pink) +
                           " pink pixels at the band's edge, pink-switch-title.png)";
      g_pink.pink_mid = listing(game_dir(opt_.data, pink.id));
      return true;
    });
    before_play();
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
      return !st_->shot_native.empty() || st_->stage_waited(120);  // written on a thread
    });
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back(wait(16));
    select_entry(6);  // Quit to menu: Ibara's credit kept as its replay, its scores saved
    press(SDL_SCANCODE_RETURN);
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &pink, &ibara] {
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
      int ib_replays = 0, ib_states = 0, pk_replays = 0, pk_states = 0;
      check_folder(ibara, ib_replays, ib_states);
      check_folder(pink, pk_replays, pk_states);
      // What Pink Sweets' session wrote in the other games' folders: nothing but their card art, cut from their own
      // sets while its game select showed the cards.
      std::vector<std::string> in_others, others_art;
      for (const auto &[id, before] : g_pink.before)
        for (const std::string &ch : changes(before, g_pink.after_pink[id]))
          (ch.rfind("+ cache", 0) == 0 ? others_art : in_others).push_back(id + " " + ch);
      // What Ibara's session wrote in Pink Sweets' folder: nothing.
      const std::vector<std::string> in_pink = changes(g_pink.pink_mid, listing(game_dir(opt_.data, pink.id)));
      std::error_code ec;
      const bool pink_shot = !g_pink.pink_shot_native.empty() && std::filesystem::is_regular_file(g_pink.pink_shot_native, ec) &&
                             g_pink.pink_shot_native.parent_path() == game_dir(opt_.data, pink.id) / "screenshots";
      const bool ib_shot = !st_->shot_native.empty() && std::filesystem::is_regular_file(st_->shot_native, ec) &&
                           st_->shot_native.parent_path() == game_dir(opt_.data, ibara.id) / "screenshots";
      std::string warning;
      const std::optional<Eeprom> ib_nv = load_eeprom(eeprom_path(opt_.data, ibara.id), warning);
      const std::optional<Eeprom> pk_nv = load_eeprom(eeprom_path(opt_.data, pink.id), warning);
      const bool nv = ib_nv && pk_nv && saved_eeprom_ && *ib_nv == *saved_eeprom_ && *ib_nv != *pk_nv;
      // Nothing beside the games' folders but settings.toml and the program's log (run_log.h), which are no game's.
      std::vector<std::string> stray;
      for (const auto &e : std::filesystem::directory_iterator(opt_.data, ec)) {
        const std::string n = path_to_utf8(e.path().filename());
        if (n != "settings.toml" && n != runlog::kFileName && n != runlog::kOldFileName && !game_by_id(n))
          stray.push_back(n);
      }
      const bool ok = g_pink.switched && wrong_place.empty() && in_others.empty() && in_pink.empty() &&
                      ib_replays >= 1 && pk_replays >= 1 && pk_states >= 1 && pink_shot && ib_shot && nv && stray.empty();
      std::string note = g_pink.switch_note + "; ibara/ holds " + std::to_string(ib_replays) + " replay(s), " +
                         std::to_string(ib_states) + " state(s); pinkswts/ " + std::to_string(pk_replays) + " replay(s), " +
                         std::to_string(pk_states) + " state(s); " +
                         (wrong_place.empty() ? "each is its own folder's game's" : "IN THE WRONG PLACE: " + listed(wrong_place)) +
                         "; Pink Sweets' session changed in the other games' folders: " + listed(in_others) +
                         (others_art.empty() ? "" : " but their card art cut from their sets (" + listed(others_art) + ")") +
                         "; Ibara's session changed in pinkswts/: " + listed(in_pink) + "; Pink Sweets' screenshot " +
                         (pink_shot ? "in pinkswts/screenshots" : "NOT in pinkswts/screenshots") + ", Ibara's " +
                         (ib_shot ? "in ibara/screenshots" : "NOT in ibara/screenshots") + "; each game's saves/eeprom.nv " +
                         (nv ? "its own (Ibara's the one its board saved, Pink Sweets' different)" : "NOT each its own") +
                         (stray.empty() ? "" : "; ALSO in the data folder: " + listed(stray));
      step("pink-data-separate", ok, "", note);
      quit_ = true;
      return true;
    });
  }
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct PinkSteps;
}  // namespace

template <>
void App::group_steps<PinkSteps>() {
  add_pink_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p == 10 || p == 11; }, &App::group_steps<PinkSteps>);
[[maybe_unused]] const bool kPinkGroup = selftest_group("pink", 140, [](SelftestRun &r) {
  pink_selftests(r.log, r.options, r.art);
});

}  // namespace

}  // namespace rg
