// The game select and the way to it, after the other games' starts, when ROSEGARDEN_SELFTEST_ROMS (set by the smoke
// gate) holds ibarablk.zip and pinkswts.zip beside Ibara's set; otherwise each step is reported skipped, saying why:
//   27. the program started with exactly what the launcher's Play on the release itself gives it: the release zip's
//       manifest, its start.args alone, two of the three sets chosen (Black Label's and Pink Sweets'), a data folder
//       with no settings. The game select opens with those two cards ready and no screen or picker asks for a set
//       (start-args-open-select); a ready card then goes to its game;
//   28. all three sets remembered, Ibara's title menu: from each game's title menu in turn the Games entry opens the
//       game select on that game's card and Back returns to that game's menu; at the end Quit, chosen in the menu,
//       ends the program (title-games-entry). On the way, the three cards measured on the picture as a 1920 x 1080 and
//       a 1280 x 720 display show them (cards-even), and the game data panel over them, which covers them whole
//       (game-data-covers-cards);
//   29. as 27, but the set chosen for Black Label has a byte of u24 changed: its card says so and names it, Pink
//       Sweets' is ready, and the game data panel says which file is wrong; a good set chosen there, the card is ready
//       (start-args-bad-set-said).
// The art the other starts cut is copied, not cut again.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>

#include "app.h"
#include "ink_log.h"
#include "release_check.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

constexpr int kSettle = 48;  // loops for a page's motion to settle before its picture
constexpr const char *kSteps[] = {"title-games-entry", "collection-other-games", "start-args-open-select", "cards-even", "game-data-covers-cards",
                                  "start-args-bad-set-said"};
constexpr int kQuitEntry = 5;  // the title menu's last entry
// How far Black Label's picture is from Ibara's at the least, as the player sees them: the mean difference of their
// colours, 0 to 255 a channel, over a grid of blocks. The two framed cards the games keep themselves, which look like
// one card in two tints, are 16 apart (docs/notes/findings.md, "The game select's cards").
constexpr float kApart = 45;

struct Shared {
  bool one_set = false;  // the first start's look at the entry with one game's set alone, and what it saw
  std::string one_set_note;
  bool menus_ok = false;  // start 28's part of title-games-entry, before Quit
  std::string menus_note;
  std::filesystem::path good_blk;  // start 29: the set chosen after the damaged one
  std::optional<std::chrono::steady_clock::time_point> quit_at;  // when Quit was chosen in the menu (SDL's own
                                                                  // clock starts again with each start)
};
Shared g_sel;

std::string num(float v, int digits = 0) {
  char b[32];
  std::snprintf(b, sizeof b, "%.*f", digits, static_cast<double>(v));
  return b;
}

}  // namespace

void select_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::error_code ec;
  std::map<std::string, std::filesystem::path> sets;
  std::string missing;
  for (const GameDesc &g : games()) {
    const bool given = &g == &default_game();
    const std::filesystem::path p = given         ? options.game.value_or(std::filesystem::path())
                                    : roms && *roms ? path_from_utf8(roms) / (std::string(g.mame_set) + ".zip")
                                                    : std::filesystem::path();
    if (!p.empty() && std::filesystem::exists(p, ec))
      sets[g.id] = p;
    else
      missing += (missing.empty() ? "" : ", ") + std::string(g.mame_set) + ".zip";
  }
  if (!missing.empty()) {
    const std::string why = !roms || !*roms
                                ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so the other games' sets are not known"
                                : "skipped: there is no " + missing + " in " + std::string(roms) +
                                      " (these steps run where the three sets are)";
    for (const char *s : kSteps) log.steps.push_back({s, true, "", why});
    return;
  }
  const size_t steps_before = log.steps.size();
  g_sel = Shared{};
  g_sel.one_set = log.one_set_games;
  g_sel.one_set_note = log.one_set_note;
  // A data folder holding nothing but the art the other starts cut from the same sets.
  auto fresh = [&](const char *name) {
    const std::filesystem::path d = options.data / name;
    std::filesystem::remove_all(d, ec);
    for (const GameDesc &g : games()) {
      const std::filesystem::path from = &g == &default_game() ? first
                                         : g.id == std::string("ibarablk") ? options.data / "selftest-blk"
                                                                           : options.data / "selftest-pink";
      std::filesystem::create_directories(game_dir(d, g.id) / "cache", ec);
      for (const auto &f : std::filesystem::directory_iterator(game_dir(from, g.id) / "cache", ec))
        std::filesystem::copy_file(f.path(), game_dir(d, g.id) / "cache" / f.path().filename(), ec);
    }
    return d;
  };

  // The launcher's Play on the release itself with these inputs chosen: the command line from the manifest in the zip
  // the build made, a data folder with no settings.
  auto play_on_release = [&](const char *step, int phase, const std::map<std::string, std::filesystem::path> &inputs) {
    const std::filesystem::path data = fresh("selftest-start-args"), program = options.data / "selftest-start-program";
    const char *base = SDL_GetBasePath();
    std::vector<std::string> names;
#ifdef _WIN32
    std::string trouble = unpack_zip(release_zip(path_from_utf8(base ? base : "")), program, names);
#else
    // No Windows release zip on this system: the build put the same manifest in package/ (on a Mac, the package folder
    // beside RoseGarden.app).
    (void)base;
    std::error_code cec;
    std::filesystem::create_directories(program, cec);
    std::filesystem::copy_file(package_dir() / "recomplauncher.json", program / "recomplauncher.json",
                               std::filesystem::copy_options::overwrite_existing, cec);
    std::string trouble = cec ? "the launcher's manifest is not in the program's package folder: " + cec.message() : "";
#endif
    std::string line;
    Options o;
    if (trouble.empty()) {
      std::ifstream in(program / "recomplauncher.json", std::ios::binary);
      const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      const std::optional<json::Value> manifest = json::parse(text, trouble);
      if (manifest)
        trouble = read_as_program(launcher_args(*manifest, "", program, data, inputs), o, line);
    }
    if (!trouble.empty()) {
      log.steps.push_back({step, false, "", "not started: " + trouble});
    } else {
      o.selftest = options.selftest;
      o.selftest_phase = phase;
      o.log = &log;
      log.start_line = line;
      App app(std::move(o));
      app.run();
    }
    std::filesystem::remove_all(program, ec);
  };
  // 27: two good sets.
  play_on_release("start-args-open-select", kStartArgsSelftestPhase,
                  {{"rom-ibarablk", sets["ibarablk"]}, {"rom-pinkswts", sets["pinkswts"]}});

  // 28: every set remembered, as after the launcher's first start.
  {
    const std::filesystem::path data = fresh("selftest-select");
    Settings s;
    s.first_run_done = true;
    for (const auto &[id, p] : sets) {
      std::filesystem::path full = std::filesystem::absolute(p, ec);
      s.rom_set[id] = path_to_utf8(full.lexically_normal().make_preferred());
    }
    save_settings(data, s);
    Options o = options;
    o.game.reset();
    o.play = default_game().id;
    o.roms = sets;
    o.log = &log;
    o.data = data;
    o.selftest_phase = kGamesEntrySelftestPhase;
    log.last_start_stopped = true;  // until the start says how it ended
    {
      App app(std::move(o));
      app.run();
    }
    std::string w;
    const Settings kept = load_settings(data, w);
    const bool index_ok = kept.title_index == 0;
    // Nothing else ends that start: were Quit not to, it would be stopped by its time limit, minutes later. Not timed by
    // the wall clock, which a busy computer stretches: the start ended, and not by its limit.
    const bool ended = g_sel.quit_at && !log.last_start_stopped;
    log.steps.push_back(
        {"title-games-entry",
         g_sel.menus_ok && g_sel.one_set && ended && index_ok, "title-games-entry.png",
         (g_sel.menus_note.empty() ? "the start ENDED before the menus were seen" : g_sel.menus_note) + "; " +
             (g_sel.one_set_note.empty() ? "with one game's set alone: NOT SEEN" : g_sel.one_set_note) + "; Quit chosen in the menu " +
             (!g_sel.quit_at ? "was NOT reached" : ended ? "ended the program" : "did NOT end the program") +
             "; settings.toml remembers entry " + std::to_string(kept.title_index) +
             (index_ok ? " (Play, neither Games nor Quit)" : " (want 0, Play)")});
  }

  // 29: Black Label's set, as a folder, with one byte of u24 changed.
  {
    const std::filesystem::path bad = options.data / "selftest-damaged" / "ibarablk";
    std::filesystem::remove_all(bad.parent_path(), ec);
    std::filesystem::create_directories(bad, ec);
    const GameDesc &blk = *game_by_id("ibarablk");
    RomSetResult good = read_rom_set(sets["ibarablk"], &blk);
    bool made = good.problems.empty();
    for (size_t i = 0; made && i < std::size(blk.files); ++i) {
      std::vector<uint8_t> &d = good.files.data[i];
      if (std::string_view(blk.files[i].name) == "u24" && d.size() > 0x1234) d[0x1234] ^= 0x01;
      std::ofstream out(bad / blk.files[i].name, std::ios::binary);
      out.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
      made = static_cast<bool>(out);
    }
    good = RomSetResult{};
    g_sel.good_blk = sets["ibarablk"];
    if (made)
      play_on_release("start-args-bad-set-said", kBadSetSelftestPhase,
                      {{"rom-ibarablk", bad}, {"rom-pinkswts", sets["pinkswts"]}});
    else
      log.steps.push_back({"start-args-bad-set-said", false, "", "the damaged set could not be made"});
    std::filesystem::remove_all(bad.parent_path(), ec);
  }
  for (const char *s : kSteps) {
    bool seen = false;
    for (size_t i = steps_before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == s;
    if (!seen) log.steps.push_back({s, false, "", "the game select's starts ended before this step"});
  }
}

void App::add_select_steps() {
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
  // To entry `want` of page `p`, by the arrows its list moves on.
  auto select = [&](Page p, int want, SDL_Scancode less, SDL_Scancode more) {
    S_.push_back([=, this] {
      const int at = ui_->selection(p);
      if (ui_->page() != p || at == want || st_->stage_frames > 120) return true;
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, at > want ? less : more, true);
        push_key(window_, at > want ? less : more, false);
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
  // Every other ready card's art there: from the copied cache, or cut while the cards are shown, one after the other.
  auto cards_drawn = [this] {
    if (st_->spent_ns() > start_share_ns(renderer_, 200)) return true;
    if (cards_.busy()) return false;
    for (const GameDesc &g : games()) {
      const auto set = settings_.rom_set.find(g.id);
      ArtSet art;
      if (&g != game_ && set != settings_.rom_set.end() && !set->second.empty() &&
          !read_art_cache(game_dir(opt_.data, g.id) / "cache", g, art))
        return false;
    }
    return true;
  };
  // The menus as a display of w x h shows them, into a target of that size: the picture and the words drawn.
  struct Sized {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    std::vector<InkBox> boxes;
    bool wrote = false;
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
        out.w = conv->w;
        out.h = conv->h;
        out.rgb.resize(static_cast<size_t>(conv->w) * conv->h * 3);
        for (int y = 0; y < conv->h; ++y)
          std::copy_n(static_cast<const uint8_t *>(conv->pixels) + static_cast<size_t>(y) * conv->pitch,
                      static_cast<size_t>(conv->w) * 3, out.rgb.data() + static_cast<size_t>(y) * conv->w * 3);
        SDL_DestroySurface(conv);
        out.wrote = write_png(st_->out / file, out.rgb, out.w, out.h);
      }
      SDL_DestroySurface(got);
    }
    SDL_SetRenderTarget(renderer_, nullptr);
    SDL_DestroyTexture(t);
    return out;
  };
  auto same_word = [](const std::string &a, const std::string &b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
             return std::tolower(x) == std::tolower(y);
           });
  };

  if (opt_.selftest_phase == kStartArgsSelftestPhase) {
    struct Opened {
      bool on_select = false, asked = false;
      std::string where;
    };
    auto opened = std::make_shared<Opened>();
    S_.push_back([this, opened] {
      opened->on_select = mode_ == Mode::kMenu && ui_->page() == Page::kGameSelect && ui_->depth() == 1;
      opened->where = mode_ == Mode::kMessage ? "a message screen: " + message_.title : "";
      return true;
    });
    S_.push_back(art_ready);
    S_.push_back(cards_drawn);
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      opened->asked = mode_ == Mode::kMessage || st_->picks > 0;
      const Sized s = sized(1920, 1080, "start-args-open-select.png");
      const std::vector<CardSeen> cards = measure_cards(s.rgb, s.w, s.h, s.boxes);
      std::string said;
      bool cards_ok = cards.size() == games().size();
      for (size_t i = 0; cards_ok && i < games().size(); ++i) {
        const GameDesc &g = games()[i];
        const bool given = opt_.roms.count(g.id) != 0;
        int ready = 0, none = 0;
        for (const InkBox &b : cards[i].words) {
          ready += same_word(b.text, tr(S::kCardReady));
          none += same_word(b.text, tr(S::kCardNoSet));
        }
        const auto kept = settings_.rom_set.find(g.id);
        const bool remembered = kept != settings_.rom_set.end() && kept->second == (given ? shown_path(opt_.roms.at(g.id)) : "");
        const bool right = given ? ready == 1 && none == 0 && remembered
                                 : ready == 0 && none == 1 && (kept == settings_.rom_set.end() || kept->second.empty());
        cards_ok = cards_ok && right;
        said += std::string("; ") + g.title_en + " (set " + (given ? "given" : "not given") + "): " +
                (ready ? "Ready" : none ? "No ROM set" : "NEITHER Ready nor No ROM set") +
                (given && !remembered ? ", its set NOT remembered" : "") + (right ? "" : " (WRONG)");
      }
      const bool named = opt_.play.has_value() || opt_.game.has_value();
      const bool ok = opened->on_select && !opened->asked && !named && opt_.roms.size() == 2 && cards_ok && s.wrote;
      step("start-args-open-select", ok, "start-args-open-select.png",
           "a data folder with no settings, started with " + st_->log->start_line + ": " +
               (opened->on_select ? "it opened on the game select"
                                  : "it did NOT open on the game select" +
                                        (opened->where.empty() ? std::string() : " but on " + opened->where)) +
               (cards_ok || !said.empty() ? said : "; the three cards were NOT found on the picture") + "; " +
               (opened->asked ? "it ASKED for a ROM set" : "no screen and no picker asked for a set"));
      return true;
    });
    // Its card chosen, a set given goes to its game (its guide, on this first start), again asking for nothing.
    const GameDesc &blk = *game_by_id("ibarablk");
    select(Page::kGameSelect, static_cast<int>(&blk - games().data()), SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT);
    press(SDL_SCANCODE_RETURN);
    S_.push_back([this] { return ui_->page() == Page::kWelcome || st_->stage_waited(120); });  // the set checked on a thread
    S_.push_back([this, &blk] {
      const bool welcome = mode_ == Mode::kMenu && ui_->page() == Page::kWelcome && game_ == &blk && machine_;
      for (SelftestLog::Step &s : st_->log->steps)
        if (s.name == "start-args-open-select") {
          s.ok = s.ok && welcome && st_->picks == 0;
          s.note += std::string("; Black Label's card chosen: ") +
                    (welcome ? "its guide opened" : "its guide did NOT open") +
                    (st_->picks ? ", a picker ASKED for a set" : "");
        }
      return true;
    });
    press(SDL_SCANCODE_TAB);  // skip the guide
    S_.push_back(wait(kSettle));
    S_.push_back([this, &blk] {
      const bool title = mode_ == Mode::kMenu && ui_->page() == Page::kTitle && game_ == &blk && settings_.first_run_done;
      for (SelftestLog::Step &s : st_->log->steps)
        if (s.name == "start-args-open-select") {
          s.ok = s.ok && title;
          s.note += title ? ", then its title menu" : ", its title menu did NOT follow";
        }
      quit_ = true;
      return true;
    });
    return;
  }

  if (opt_.selftest_phase == kBadSetSelftestPhase) {
    const GameDesc &blk = *game_by_id("ibarablk"), &pink = *game_by_id("pinkswts");
    const int blk_index = static_cast<int>(&blk - games().data());
    struct Told {
      bool select = false, card = false, others = false, panel = false;
      std::string verdict, faults;
    };
    auto told = std::make_shared<Told>();
    // How often a card says these words, inside itself.
    auto says = [same_word](const CardSeen &c, const std::string &text) {
      int n = 0;
      for (const InkBox &b : c.words)
        n += same_word(b.text, text) && b.ink.x >= c.card.x && b.ink.x + b.ink.w <= c.card.x + c.card.w;
      return n;
    };
    S_.push_back([this, told] {
      told->select = mode_ == Mode::kMenu && ui_->page() == Page::kGameSelect && ui_->depth() == 1;
      return true;
    });
    S_.push_back(art_ready);
    S_.push_back(cards_drawn);
    select(Page::kGameSelect, blk_index, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT);
    S_.push_back(wait(70));
    S_.push_back([=, this, &blk, &pink] {
      const std::string file = path_to_utf8(opt_.roms.at(blk.id).filename());
      bool card = true, others = true;
      for (const auto &[w, h] : {std::pair{1920, 1080}, std::pair{1280, 720}}) {
        const Sized s = sized(w, h, w == 1920 ? "start-args-bad-set-said.png" : "start-args-bad-set-said-1280x720.png");
        const std::vector<CardSeen> cards = measure_cards(s.rgb, s.w, s.h, s.boxes);
        if (!s.wrote || cards.size() != games().size()) {
          card = others = false;
          continue;
        }
        const CardSeen &b = cards[static_cast<size_t>(blk_index)];
        const CardSeen &p = cards[static_cast<size_t>(&pink - games().data())];
        card = card && says(b, tr(S::kBadSetTitle)) == 1 && says(b, file) == 1 && says(b, tr(S::kCardSetBad)) == 1 &&
               says(b, tr(S::kCardNoSet)) == 0 && says(b, tr(S::kCardReady)) == 0;
        others = others && says(p, tr(S::kCardReady)) == 1 && says(p, tr(S::kBadSetTitle)) == 0 &&
                 says(cards[0], tr(S::kCardNoSet)) == 1 && says(cards[0], tr(S::kBadSetTitle)) == 0;
      }
      told->card = card && !settings_.rom_set.count(blk.id);
      told->others = others;
      const std::string keep = language();
      set_language("ja");
      sized(1920, 1080, "start-args-bad-set-said-japanese.png");  // for a person to look at
      set_language(keep);
      return true;
    });
    press(SDL_SCANCODE_RETURN);  // the card chosen: its game data panel
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &blk] {
      const Sized s = sized(1920, 1080, "start-args-bad-set-panel.png");
      const GameDataView v = game_data_view();
      const std::string path = shown_path(opt_.roms.at(blk.id));
      bool right = v.files.size() == std::size(blk.files);
      for (const auto &[f, what] : v.files) {
        right = right && what.empty() == (f != "u24");
        if (!what.empty()) told->faults += (told->faults.empty() ? "" : "; ") + f + " " + what;
      }
      // The fault as it is drawn, on a line or more, begins on the panel's picture.
      bool drawn = false;
      for (const InkBox &b : s.boxes)
        drawn = drawn || (b.region == "the game data panel" && b.text.size() > 8 && told->faults.find(b.text) != std::string::npos);
      told->verdict = v.verdict;
      told->panel = s.wrote && ui_->page() == Page::kGameData && gd_.game == blk_index && v.checked && !v.check_ok &&
                    !v.has_set && right && drawn && v.verdict.find(path) != std::string::npos && st_->picks == 0;
      st_->planted_pick = g_sel.good_blk;
      st_->check_done = false;
      return true;
    });
    press(SDL_SCANCODE_RETURN);  // Choose ROM set, the panel's first entry
    S_.push_back([this] { return st_->check_done || st_->stage_waited(120); });  // the check's thread
    S_.push_back(wait(kSettle));
    press(SDL_SCANCODE_ESCAPE);  // back to the cards
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    S_.push_back([=, this, &blk] {
      const Sized s = sized(1920, 1080, "start-args-bad-set-replaced.png");
      const std::vector<CardSeen> cards = measure_cards(s.rgb, s.w, s.h, s.boxes);
      const auto kept = settings_.rom_set.find(blk.id);
      const bool replaced = ui_->page() == Page::kGameSelect && cards.size() == games().size() &&
                            says(cards[static_cast<size_t>(blk_index)], tr(S::kCardReady)) == 1 &&
                            says(cards[static_cast<size_t>(blk_index)], tr(S::kBadSetTitle)) == 0 &&
                            kept != settings_.rom_set.end() && kept->second == shown_path(g_sel.good_blk);
      step("start-args-bad-set-said", told->select && told->card && told->others && told->panel && replaced,
           "start-args-bad-set-said.png",
           "started with " + st_->log->start_line + ", Black Label's u24 damaged: " +
               (told->select ? "it opened on the game select" : "it did NOT open on the game select") + "; its card " +
               (told->card ? "says \"" + std::string(tr(S::kBadSetTitle)) + "\" and names it, and the set is not remembered"
                           : "does NOT say which set is wrong") +
               "; " + (told->others ? "Pink Sweets' is ready and Ibara's has no set" : "the other two cards are NOT right") +
               "; chosen, the game data panel " + (told->panel ? "says" : "does NOT say all of it:") + " \"" + told->verdict +
               "\" " + told->faults + "; a good set chosen there, the card " +
               (replaced ? "is ready and says no more of it" : "is NOT ready, or still says it"));
      quit_ = true;
      return true;
    });
    return;
  }

  // 28: from each game's title menu.
  S_.push_back(art_ready);
  S_.push_back(wait(70));
  for (size_t i = 0; i < games().size(); ++i) {
    const GameDesc &g = games()[i];
    const int index = static_cast<int>(i);
    if (i) {  // over to this game, by its card
      press(SDL_SCANCODE_ESCAPE);
      select(Page::kGameSelect, index, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT);
      press(SDL_SCANCODE_RETURN);
      S_.push_back([this, &g] {
        return (ui_->page() == Page::kTitle && game_ == &g && machine_ && !check_job_.valid()) ||
               st_->stage_waited(120);  // the set checked again on a thread
      });
      S_.push_back(art_ready);
      S_.push_back(wait(70));
    }
    struct Seen {
      bool title = false, placed = false, forgotten = false, select = false, chosen = false;
    };
    auto seen = std::make_shared<Seen>();
    select(Page::kTitle, kQuitEntry, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN);
    S_.push_back(wait(24));
    S_.push_back([=, this, &g] {
      const std::string file = i ? std::string("title-games-entry-") + g.id + ".png" : "title-games-entry.png";
      if (i == 0) sized(1280, 720, "title-games-entry-1280x720.png");  // for a person to look at
      const Sized s = sized(1920, 1080, file);
      seen->title = mode_ == Mode::kMenu && ui_->page() == Page::kTitle && game_ == &g && s.wrote;
      seen->forgotten = ui_->selection(Page::kTitle) == kQuitEntry && settings_.title_index == 0;
      // Quit last, and nothing of the list below it or over the keys; the way back to the games on the keys' line. The column under the logo holds
      // the menu's entries and nothing else; each entry after Play is in it (Play is at its top edge, in or out).
      const S entries[] = {S::kPractice, S::kReplays, S::kCollection, S::kSettings, S::kQuit};
      std::vector<const InkBox *> column;
      const InkBox *quit_box = nullptr;
      bool only_entries = true;
      size_t found = 0;
      for (const InkBox &b : s.boxes) {
        if (b.ink.x > 800 || b.ink.y < 340 || b.ink.y > 985) continue;
        column.push_back(&b);
        if (b.text == tr(S::kQuit)) quit_box = &b;
        bool entry = b.text == tr(S::kPlay);
        for (const S e : entries) entry = entry || b.text == tr(e);
        only_entries = only_entries && entry;
      }
      for (const S e : entries)
        found += std::any_of(column.begin(), column.end(), [&](const InkBox *b) { return b->text == tr(e); });
      bool below = false;
      for (const InkBox *b : column) below = below || (quit_box && b->ink.y > quit_box->ink.y);
      const bool way_back = std::any_of(s.boxes.begin(), s.boxes.end(), [&](const InkBox &b) {
        return b.ink.y > 985 && (b.text == tr(S::kGamesKey) || b.text == upper(tr(S::kGamesKey)));
      });
      seen->placed = quit_box && !below && way_back && only_entries &&
                     found == std::size(entries) && column.size() <= std::size(entries) + 1 &&
                     quit_box->ink.y + quit_box->ink.h < 985;
      return true;
    });
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &g] {
      seen->select = mode_ == Mode::kMenu && ui_->page() == Page::kGameSelect && ui_->depth() == 1 && !quit_;
      seen->chosen = ui_->selection(Page::kGameSelect) == index && game_ == &g && machine_;
      return true;
    });
    if (i == 0) {
      // cards-even, with every card's picture there.
      S_.push_back(cards_drawn);
      S_.push_back(wait(kSettle));
      S_.push_back([=, this] {
        bool ok = ui_->page() == Page::kGameSelect;
        std::string note;
        std::vector<ArtImage> want;
        for (const GameDesc &c : games()) {
          ArtSet set;
          read_art_cache(game_dir(opt_.data, c.id) / "cache", c, set);
          want.push_back(card_picture(set, c.art));
          ok = ok && !want.back().px.empty();
        }
        if (!ok) note = "a game's own art is MISSING, or this is not the game select; ";
        for (const auto &[w, h] : {std::pair{1920, 1080}, std::pair{1280, 720}}) {
          const std::string file = "cards-even-" + std::to_string(w) + "x" + std::to_string(h) + ".png";
          const Sized s = sized(w, h, file);
          const std::vector<CardSeen> cards = measure_cards(s.rgb, s.w, s.h, s.boxes);
          note += std::string(w == 1920 ? "" : "; ") + std::to_string(w) + "x" + std::to_string(h) + ": ";
          if (!s.wrote || cards.size() != games().size()) {
            note += std::to_string(cards.size()) + " cards FOUND";
            ok = false;
            continue;
          }
          bool boxes = true, arts = true, lines = true, own = true;
          std::string bases, ownness;
          size_t most_lines = 0;
          for (size_t c = 0; c < cards.size(); ++c) {
            const CardSeen &k = cards[c], &k0 = cards[0];
            boxes = boxes && k.card.w == k0.card.w && k.card.h == k0.card.h && k.card.y == k0.card.y;
            arts = arts && k.art.w > 0 && k.art.w == k0.art.w && k.art.h == k0.art.h && k.art.y == k0.art.y &&
                   k.art.x - k.card.x == k0.art.x - k0.card.x;
            const std::vector<float> base = title_baselines(k, games()[c]);
            const std::vector<float> base0 = title_baselines(k0, games()[0]);
            lines = lines && !base.empty() && !base0.empty() && base[0] == base0[0];
            most_lines = std::max(most_lines, base.size());
            bases += (c ? ", " : "") + (base.empty() ? std::string("NONE") : num(base[0]));
            // Its picture is its own game's, whole in its box, and no other's.
            for (size_t o = 0; o < want.size(); ++o) {
              const float d = want[o].px.empty() ? 255 : picture_difference(s.rgb, s.w, k.art, want[o]);
              if (o == c) {
                own = own && d <= 6;
                ownness += (c ? ", " : "") + num(d, 1);
              } else {
                own = own && d > 20;
              }
            }
          }
          // The maker and the year on one height, whether the title above them takes one line or two.
          std::vector<float> under;
          for (size_t c = 0; c < cards.size(); ++c)
            for (const InkBox &b : cards[c].words)
              if (b.text == games()[c].subtitle_en) under.push_back(b.ink.y);
          const bool level = under.size() == cards.size() && under[0] == under[1] && under[1] == under[2];
          const float apart = screen_difference(s.rgb, s.w, cards[0].art, cards[1].art);
          const bool here = boxes && arts && lines && own && level && most_lines == 2 && apart >= kApart;
          ok = ok && here;
          note += "cards " + num(cards[0].card.w) + "x" + num(cards[0].card.h) + (boxes ? " each, in line" : " NOT EQUAL") +
                  "; pictures " + num(cards[0].art.w) + "x" + num(cards[0].art.h) +
                  (arts ? " each, at one place in every card" : " NOT EQUAL OR NOT IN LINE") + "; first title lines stand at " +
                  bases + (lines ? "" : " (NOT LEVEL)") + ", the maker and the year " +
                  (level ? "level under one line and two" : "NOT LEVEL") + "; each picture is its own game's (" + ownness +
                  " off)" + (own ? "" : " (NOT SO)") + "; Black Label's is " + num(apart, 1) + " from Ibara's (at least " +
                  num(kApart) + ")" + (apart >= kApart ? "" : " (TOO ALIKE)") + " (" + file + ")";
        }
        // For a person to look at: the same in Japanese.
        const std::string keep = language();
        set_language("ja");
        sized(1920, 1080, "cards-even-japanese.png");
        sized(1280, 720, "cards-even-japanese-1280x720.png");
        set_language(keep);
        step("cards-even", ok, "cards-even-1920x1080.png", note);
        return true;
      });
      // game-data-covers-cards: over the cards, the panel leaves none of one in view, the selected one's border with it.
      auto rows = std::make_shared<std::map<int, SDL_FRect>>();
      S_.push_back([=, this] {
        for (const auto &[w, h] : {std::pair{1920, 1080}, std::pair{1280, 720}}) {
          const Sized s = sized(w, h, "cards-under-panel.png");
          SDL_FRect all{};
          for (const CardSeen &c : measure_cards(s.rgb, s.w, s.h, s.boxes))
            all = all.w <= 0 ? c.card : [&] { SDL_FRect u{}; SDL_GetRectUnionFloat(&all, &c.card, &u); return u; }();
          const float border = std::round(5 * static_cast<float>(h) / 1080);
          (*rows)[w] = {all.x - border, all.y - border, all.w + 2 * border, all.h + 2 * border};
        }
        return true;
      });
      press(SDL_SCANCODE_TAB);
      S_.push_back(wait(kSettle));
      S_.push_back([=, this] {
        bool ok = ui_->page() == Page::kGameData;
        std::string note = ok ? "" : "NOT the game data panel; ";
        for (const auto &[w, h] : {std::pair{1920, 1080}, std::pair{1280, 720}}) {
          const std::string file = "game-data-covers-cards-" + std::to_string(w) + "x" + std::to_string(h) + ".png";
          const Sized s = sized(w, h, file);
          const SDL_FRect &row = (*rows)[w];
          SDL_FRect panel{};
          for (const InkBox &b : s.boxes)
            if (b.region == "the game data panel") panel = b.region_rect;
          const bool covers = s.wrote && row.w > static_cast<float>(w) / 2 && panel.x <= row.x && panel.y <= row.y &&
                              panel.x + panel.w >= row.x + row.w && panel.y + panel.h >= row.y + row.h;
          ok = ok && covers;
          note += (w == 1920 ? "" : "; ") + std::to_string(w) + "x" + std::to_string(h) + ": the panel, x " + num(panel.x) +
                  " to " + num(panel.x + panel.w) + " and y " + num(panel.y) + " to " + num(panel.y + panel.h) +
                  (covers ? ", covers the row of cards" : ", does NOT cover the row of cards") + ", x " + num(row.x) + " to " +
                  num(row.x + row.w) + " and y " + num(row.y) + " to " + num(row.y + row.h);
        }
        step("game-data-covers-cards", ok, "game-data-covers-cards-1920x1080.png", note);
        return true;
      });
      press(SDL_SCANCODE_ESCAPE);
      S_.push_back(wait(kSettle));
    }
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back(wait(kSettle));
    S_.push_back([=, this, &g] {
      const bool back = mode_ == Mode::kMenu && ui_->page() == Page::kTitle && game_ == &g && machine_ && !quit_;
      const bool here = seen->title && seen->placed && seen->forgotten && seen->select && seen->chosen && back;
      g_sel.menus_ok = (i == 0 || g_sel.menus_ok) && here;
      g_sel.menus_note += std::string(i ? "; " : "") + g.title_en + "'s title menu: Games " +
                          (!seen->title    ? "NOT SEEN (not its title menu)"
                           : seen->placed ? "ended by Quit, the way to the games on the keys' line"
                                          : "NOT directly above Quit in a list clear of the keys") +
                          (seen->forgotten ? "" : ", REMEMBERED as the entry to start on") +
                          (seen->select ? ", opened the game select" : ", did NOT open the game select") +
                          (seen->chosen ? " on its card" : " NOT on its card") +
                          (back ? ", Back returned to its menu" : ", Back did NOT return to its menu");
      return true;
    });
  }
  // collection-other-games: from the last game's title menu, the Collection turned to the others without leaving it.
  {
    struct Other {
      bool started = false, one = false;
      std::string note;
    };
    auto o = std::make_shared<Other>();
    const GameDesc *own = &games().back(), *first = &games()[0], *second = &games()[1];
    select(Page::kTitle, 3, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN);
    press(SDL_SCANCODE_RETURN);
    press(SDL_SCANCODE_TAB);  // the first game (round from the last), and on at once to the second
    press(SDL_SCANCODE_TAB);
    auto made = [this](const GameDesc *g) {
      return museum_game_ == g && museum_view_.pictures_ready && museum_view_.sounds_ready && !museum_view_.failed;
    };
    S_.push_back([this, made, second] { return made(second) || museum_view_.failed || st_->stage_waited(200); });
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const Sized s = sized(1920, 1080, "collection-other-games.png");
      sized(1080, 1920, "collection-other-games-upright.png");
      sized(1280, 720, "collection-other-games-1280x720.png");
      const std::filesystem::path cache = game_dir(opt_.data, second->id) / "cache";
      o->one = made(second) && ui_->page() == Page::kMuseum && ui_->shelf_game() == second && game_ == own && s.wrote &&
               !museum_view_.pictures.empty() && std::filesystem::exists(cache);
      const std::vector<std::string> trouble = selftest::ink_problems(s.boxes, s.w, s.h);
      // The page's words stand when the pictures come, however long they took.
      const bool words = std::any_of(s.boxes.begin(), s.boxes.end(), [](const InkBox &b) { return b.text == tr(S::kCollection); }) &&
                         std::any_of(s.boxes.begin(), s.boxes.end(), [](const InkBox &b) { return b.text == tr(S::kRecords); });
      o->one = o->one && trouble.empty() && words;
      o->note = std::string(words ? "" : "the page's words NOT there; ") + std::string(second->title_en) + "'s museum " + (o->one ? "shown" : "NOT shown as it should be") + " from " +
                own->title_en + "'s menu, past " + first->title_en + "'s, whose set was still being read (" +
                std::to_string(museum_view_.pictures.size()) + " pictures, " + std::to_string(museum_view_.sounds.size()) +
                " sounds)" + (trouble.empty() ? "" : ": " + trouble.front());
      return true;
    });
    press(SDL_SCANCODE_Q);  // round to Records
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const Sized s = sized(1920, 1080, "collection-other-games-records.png");
      sized(1080, 1920, "collection-other-games-records-upright.png");
      const RecordsView want = ach_.view(second->id), shown = ui_state().records;
      bool same = want.achievements.size() == shown.achievements.size() && !want.achievements.empty();
      for (size_t i = 0; same && i < want.achievements.size(); ++i) same = want.achievements[i].title == shown.achievements[i].title;
      const std::vector<std::string> trouble = selftest::ink_problems(s.boxes, s.w, s.h);
      const bool ok = ui_->page() == Page::kRecords && ui_->shelf_game() == second && same && s.wrote && trouble.empty();
      o->one = o->one && ok;
      o->note += std::string("; its records ") + (ok ? "beside it" : "NOT shown") + (trouble.empty() ? "" : ": " + trouble.front());
      return true;
    });
    press(SDL_SCANCODE_ESCAPE);
    S_.push_back(wait(kSettle));
    S_.push_back([=, this] {
      const bool back = ui_->page() == Page::kTitle && game_ == own && machine_ && ui_->selection(Page::kTitle) == 3;
      step("collection-other-games", o->one && back, "collection-other-games.png",
           o->note + (back ? "; Back to the menu it was opened from, its game still at hand" : "; Back did NOT return to its menu"));
      return true;
    });
  }
  // Quit, chosen in the menu: the program must end by itself from here.
  select(Page::kTitle, kQuitEntry, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN);
  S_.push_back([this] {
    if (ui_->page() == Page::kTitle && ui_->selection(Page::kTitle) == kQuitEntry && !quit_)
      g_sel.quit_at = std::chrono::steady_clock::now();
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct SelectSteps;
}  // namespace

template <>
void App::group_steps<SelectSteps>() {
  add_select_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kStartArgsSelftestPhase && p <= kBadSetSelftestPhase; }, &App::group_steps<SelectSteps>);
[[maybe_unused]] const bool kSelectGroup = selftest_group("select", 280, [](SelftestRun &r) {
  SelftestLog &log = r.log;
  if (log.one_set_note.empty()) {
    std::ifstream in(r.one_set, std::ios::binary);
    const std::string t{std::istreambuf_iterator<char>(in), {}};
    log.one_set_games = !t.empty() && t[0] == '1';
    log.one_set_note = t.empty() ? "" : t.substr(1);
  }
  select_selftests(log, r.options, r.art);
});

}  // namespace

}  // namespace rg
