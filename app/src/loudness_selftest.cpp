// The self-test of the sound's level (docs/notes/findings.md, "The sound's level"), after the other games' starts. One
// start for each game whose set is at hand (Ibara's is the one the self-test was given; the others' zips are looked
// for in ROSEGARDEN_SELFTEST_ROMS), all in one fresh data folder. Each plays the same credit, scenarios/long-play.toml's
// presses from power-on, and keeps the board's samples as they came. Then those samples are played through the
// program's own sound, from Audio::push to what SDL is given for the device (Audio::listen), as they were before the
// amplifier and with it, and measured there. The last start goes on:
//   - loudness-equal: the games' levels side by side;
//   - menu-sound-level: each of the menus' sounds, measured at the same place, against the game;
//   - game-volume-trim: the game's volume turned down on Settings, Sound; the level again; then over to each other
//     game by its card, whose level is as it was, and back to the game, still turned down.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "app.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

constexpr int kSettle = 48;  // loops for a page's motion to settle before its picture
constexpr const char *kSteps[] = {"loudness-equal", "menu-sound-level", "game-volume-trim"};
constexpr uint64_t kCoinAt = 1500;                 // the scenarios' coin
constexpr uint64_t kFrom = 2200, kTo = 3800;       // every game is in its first stage from one to the other
constexpr int kTrimmed = 70;                       // percent: six presses of Left from 100

double db(double v) { return 20 * std::log10(std::max(v, 1e-9)); }

std::string text(const char *format, double a, double b = 0, double c = 0) {
  char s[160];
  std::snprintf(s, sizeof s, format, a, b, c);
  return s;
}

// What left the program, measured: its level (dB under full scale, RMS), its highest sample, and the longest run of
// samples standing at the limiter's ceiling (a wave cut off flat stands there; one turned down only touches it).
struct Level {
  double rms = -180;
  float peak = 0;
  int flat = 0;
};
Level measure(const std::vector<float> &out) {
  Level l;
  double sum = 0;
  int run = 0;
  for (const float v : out) {
    sum += static_cast<double>(v) * v;
    const float a = std::abs(v);
    l.peak = std::max(l.peak, a);
    run = a >= Limiter::kCeiling - 1e-5f ? run + 1 : 0;
    l.flat = std::max(l.flat, run);
  }
  if (!out.empty()) l.rms = db(std::sqrt(sum / static_cast<double>(out.size())));
  return l;
}

// The loudest tenth of a second, RMS, dB under full scale.
double loudest_tenth(const std::vector<float> &out, int rate) {
  const size_t n = static_cast<size_t>(rate / 10);
  double sum = 0, best = 0;
  for (size_t i = 0; i < out.size(); ++i) {
    sum += static_cast<double>(out[i]) * out[i];
    if (i >= n) sum -= static_cast<double>(out[i - n]) * out[i - n];
    best = std::max(best, sum);
  }
  return db(std::sqrt(best / static_cast<double>(std::max<size_t>(1, n))));
}

struct GameHeard {
  const GameDesc *game = nullptr;
  std::filesystem::path set;
  std::vector<int16_t> credit;  // the board's samples from the coin to kTo
  size_t play_at = 0;           // where kFrom begins in them
  uint64_t frames = 0;
  bool whole = false;           // every frame's, none missed
  std::string stage;
  Level board, normal, full, credit_full, loudest;
  double play_gain = 0, credit_gain = 0;  // the lowest gain the limiter gave: over play, and over the whole credit
  bool complete = true;                   // nothing was cut short on the way out
  std::vector<int16_t> play() const { return {credit.begin() + static_cast<std::ptrdiff_t>(play_at), credit.end()}; }
};

struct Shared {
  std::vector<GameHeard> games;
  size_t now = 0;  // the start under way
};
Shared g_loud;

}  // namespace

void loudness_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  if (!options.game) return;
  std::error_code ec;
  g_loud = Shared{};
  const size_t steps_before = log.steps.size();
  const std::filesystem::path data = options.data / "selftest-loudness";
  std::filesystem::remove_all(data, ec);
  Options o = options;
  o.game.reset();
  o.log = &log;
  o.data = data;
  o.selftest_phase = kLoudnessSelftestPhase;
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  for (const GameDesc &g : games()) {
    const bool given = &g == &default_game();
    const std::filesystem::path set = given ? *options.game
                                      : roms && *roms ? path_from_utf8(roms) / (std::string(g.mame_set) + ".zip")
                                                      : std::filesystem::path();
    if (!g.playable || set.empty() || (!given && !std::filesystem::is_regular_file(set, ec))) continue;
    GameHeard h;
    h.game = &g;
    h.set = set;
    g_loud.games.push_back(std::move(h));
    o.roms[g.id] = set;
    // The art the other starts cut, so it is not cut again.
    const std::filesystem::path from = given ? first : options.data / (std::string("selftest-") + (g.id == std::string("ibarablk") ? "blk" : "pink"));
    std::filesystem::create_directories(game_dir(data, g.id) / "cache", ec);
    for (const auto &f : std::filesystem::directory_iterator(game_dir(from, g.id) / "cache", ec))
      std::filesystem::copy_file(f.path(), game_dir(data, g.id) / "cache" / f.path().filename(), ec);
  }
  Settings s;
  s.first_run_done = true;
  s.gadget_layout = GadgetLayout::kOff;
  s.cpu_cache_timing = false;  // the scenarios' timing, so the credit is the one the gains were measured on
  save_settings(data, s);
  for (size_t i = 0; i < g_loud.games.size(); ++i) {
    g_loud.now = i;
    o.play = g_loud.games[i].game->id;
    App app(o);
    app.run();
  }
  for (const char *name : kSteps) {
    bool seen = false;
    for (size_t i = steps_before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == name;
    if (!seen) log.steps.push_back({name, false, "", "the loudness starts ended before this step"});
  }
}

std::vector<float> App::sound_out(const std::function<void()> &put, double *least_gain) {
  // The device opened again as the program opens it, but taking sound as fast as it comes (SDL's dummy driver); what
  // is put waits until the device is let go, so nothing runs dry on the way.
  std::vector<float> out;
  audio_.close();
  SDL_SetHint(SDL_HINT_AUDIO_DUMMY_TIMESCALE, "0");
  if (audio_.open()) {
    audio_.hold(true);
    audio_.set_game_level(1);
    audio_.listen(&out);
    put();
    audio_.finish();
    audio_.hold(false);
    // Waited for as it happens, not for a time a busy computer may not give the device's thread: the streams empty,
    // then the mix that took the last of them handed on, and one more for the limiter's 2 ms (the limits are against a
    // device that never goes on).
    const uint64_t t0 = SDL_GetTicksNS();
    while (audio_.finish() > 0 && SDL_GetTicksNS() - t0 < 60'000'000'000ull) SDL_Delay(1);
    const uint64_t drained = audio_.mixes();
    while (audio_.mixes() < drained + 2 && SDL_GetTicksNS() - t0 < 60'000'000'000ull) SDL_Delay(1);
    audio_.hold(true);
    audio_.listen(nullptr);
    if (least_gain) *least_gain = audio_.limiter().least_gain();
  }
  audio_.close();
  SDL_ResetHint(SDL_HINT_AUDIO_DUMMY_TIMESCALE);
  audio_.open();
  return out;
}

void App::add_loudness_steps() {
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
  // The selection moved to `want` with the keys `less` and `more`.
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
  // The samples as this start's sound has them leave now, at the settings in force. `h.complete`: all of them did.
  auto played = [this](GameHeard &h, const std::vector<int16_t> &samples, double *least_gain = nullptr) {
    std::vector<float> out = sound_out([&] { audio_.push(samples); }, least_gain);
    const size_t want = static_cast<size_t>(static_cast<double>(samples.size()) * audio_.device_rate() /
                                            ibara::Ymz770::kSampleRate);
    h.complete = h.complete && want > 0 && out.size() + 32 >= want;
    out.resize(std::min(out.size(), want));
    return measure(out);
  };

  S_.push_back([this] {
    st_->waiting_for_art = false;  // the menus' art is not looked at here, but for the Sound page's picture at the end
    return ui_->page() == Page::kTitle && machine_ != nullptr;
  });
  S_.push_back(wait(8));
  press(SDL_SCANCODE_RETURN);  // Play
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 120; });
  struct Credit {
    uint64_t last = 0;
    bool missed = false;
  };
  auto credit = std::make_shared<Credit>();
  S_.push_back([this, credit] {
    if (mode_ != Mode::kGame || !machine_) return true;
    GameHeard &h = g_loud.games[g_loud.now];
    // The frame just run, its samples as the board gave them (sound_, which run_frame pushed).
    const uint64_t frame = machine_->frame();
    if (frame >= kCoinAt && frame <= kTo && frame != credit->last) {
      if (h.frames == 0 ? frame != kCoinAt : frame != credit->last + 1) credit->missed = true;
      if (frame == kFrom) {
        h.play_at = h.credit.size();
        h.stage = find_hud(machine_->work_ram()).stage;
      }
      h.credit.insert(h.credit.end(), sound_.begin(), sound_.end());
      credit->last = frame;
      ++h.frames;
    }
    using B = ibara::Button;
    for (const B b : {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right})
      input_.press(b, frame + 1 >= kCoinAt && frame < kTo && long_play_held(b, frame + 1 - kCoinAt));
    if (frame < kTo) return false;
    h.whole = !credit->missed && h.frames == kTo - kCoinAt + 1 && h.play_at > 0;
    return true;
  });
  S_.push_back([this, played] {
    GameHeard &h = g_loud.games[g_loud.now];
    const std::vector<int16_t> play = h.play();
    // As the program played it before the amplifier, then as it does now, at the volume a new player has.
    audio_.set_game(1, 1);
    h.board = played(h, play);
    apply_game_sound();
    h.normal = played(h, play);
    // At full volume: the play, the whole credit from its coin, and the credit with the game turned up all the way.
    audio_.set_master(1);
    h.full = played(h, play, &h.play_gain);
    h.credit_full = played(h, h.credit, &h.credit_gain);
    audio_.set_game(game_->sound_gain, 1.5f);
    h.loudest = played(h, h.credit);
    apply_settings(false);
    return true;
  });
  if (g_loud.now + 1 < g_loud.games.size()) {
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
    return;
  }

  S_.push_back([=, this] {
    double low = 1e9, high = -1e9, up_least = 1e9;
    float peak = 0, play_peak = 0;
    bool whole = true, in_play_untouched = true;
    int flat = 0;
    std::string note = "frames " + std::to_string(kFrom) + "-" + std::to_string(kTo) +
                       " of the long-play credit, measured at the device: ";
    for (const GameHeard &h : g_loud.games) {
      low = std::min(low, h.normal.rms);
      high = std::max(high, h.normal.rms);
      up_least = std::min(up_least, h.normal.rms - h.board.rms);
      peak = std::max({peak, h.normal.peak, h.full.peak, h.credit_full.peak, h.loudest.peak});
      play_peak = std::max(play_peak, h.full.peak);
      flat = std::max({flat, h.full.flat, h.credit_full.flat, h.loudest.flat});
      whole = whole && h.whole && h.complete;
      in_play_untouched = in_play_untouched && h.play_gain > 0.999;
      note += std::string(h.game->title_en) + (h.stage.empty() ? "" : " (" + h.stage + ")") + " " +
              text("%.2f dBFS RMS at the default volume, %.2f before the amplifier (%+.2f dB)", h.normal.rms, h.board.rms,
                   h.normal.rms - h.board.rms) +
              text("; at 100%% %.2f, highest sample %.3f in play", h.full.rms, h.full.peak) +
              text(" and %.3f from the coin on (the limiter at most %.1f dB down)", h.credit_full.peak, std::abs(db(h.credit_gain))) +
              text(", %.3f with the game at 150%%", h.loudest.peak) + (h.whole ? "" : "; FRAMES WERE MISSED") +
              (h.complete ? "" : "; the sound was CUT SHORT") + ". ";
    }
    const bool equal = high - low <= 1, louder = up_least >= 8, under = peak < 1 && peak > 0;
    // Black Label's loudest play is what the three games' level is set by, so only with it here does play come up to the
    // ceiling; the others stand lower at 100%, as they must to be equal to it.
    const bool top_here = std::any_of(g_loud.games.begin(), g_loud.games.end(),
                                      [](const GameHeard &h) { return h.game->id == std::string("ibarablk"); });
    const bool loud = (!top_here || play_peak >= 0.9f) && in_play_untouched;
    note += g_loud.games.size() < 2 ? std::string("Only Ibara's set is here: nothing to compare it with")
                                    : text("%.0f games", static_cast<double>(g_loud.games.size())) +
                                          text(" within %.2f dB of each other", high - low) + (equal ? "" : " (MORE THAN 1)");
    note += std::string("; each at least 8 dB up: ") + (louder ? "yes" : "NO") + "; " +
            (under ? "no sample at full scale" : "a sample AT FULL SCALE") + ", the longest stand at the ceiling " +
            std::to_string(flat) + " samples" + (flat <= 2 ? "" : " (CUT OFF FLAT)") + "; at 100% play reaches " +
            text("%.3f", play_peak) + (in_play_untouched ? " with the limiter idle" : " with the limiter WORKING") +
            (top_here ? "" : " (Black Label, whose play sets the level, is not here: 0.9 not asked)") +
            (loud ? "" : " (NOT as loud as it can be)");
    step("loudness-equal", whole && equal && louder && under && flat <= 2 && loud, "", note);
    return true;
  });

  S_.push_back([=, this] {
    const GameHeard &h = g_loud.games[g_loud.now];
    const std::pair<UiSound, const char *> sounds[] = {{UiSound::kMove, "move"},     {UiSound::kAdjust, "adjust"},
                                                       {UiSound::kConfirm, "confirm"}, {UiSound::kPage, "page"},
                                                       {UiSound::kBack, "back"},     {UiSound::kLocked, "locked"}};
    bool ok = true;
    std::string note = text("against the game's %.2f dBFS in play, each sound's loudest tenth of a second:", h.normal.rms);
    for (const auto &[sound, name] : sounds) {
      const std::vector<float> out = sound_out([&, s = sound] { audio_.ui(s); });
      const double under = h.normal.rms - loudest_tenth(out, audio_.device_rate());
      const bool here = under >= 3 && under <= 18;
      ok = ok && here;
      note += std::string(" ") + name + text(" %.1f dB under", under) + (here ? "," : " (NOT 3 to 18),");
    }
    note.back() = ' ';
    step("menu-sound-level", ok, "", note + "(3 to 18 wanted: heard, and never over the game)");
    return true;
  });

  // Settings, Sound, from the pause menu: Down to Game volume, Left to 70%.
  press(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(16));
  select(Page::kPause, 4, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN);  // Settings
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    if (ui_->page() != Page::kSettings) return st_->stage_frames > 120;
    if (ui_->tab() == 1) return true;
    push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, true);
    push_key(window_, ui_->tab() > 1 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, false);
    return false;
  });
  S_.push_back(wait(4));
  press(SDL_SCANCODE_DOWN);
  for (int v = 100; v > kTrimmed; v -= 5) press(SDL_SCANCODE_LEFT);
  S_.push_back([this] { return art_.ok() || st_->stage_waited(150); });  // the art's thread
  S_.push_back(wait(kSettle));
  struct Trim {
    bool ok = false;
    double level = 0;
    std::string note;
  };
  auto trim = std::make_shared<Trim>();
  S_.push_back([=, this] {
    GameHeard &h = g_loud.games[g_loud.now];
    trim->level = played(h, h.play()).rms;
    const double want = db(std::pow(kTrimmed / 100.0, 2)), got = trim->level - h.normal.rms;
    std::string warning, others;
    const Settings disk = load_settings(opt_.data, warning);
    bool alone = true;
    for (const GameDesc &g : games()) {
      if (&g == h.game) continue;
      alone = alone && disk.volume_of(g.id) == 100;
      others += std::string(others.empty() ? "" : ", ") + g.id + " " + std::to_string(disk.volume_of(g.id)) + "%";
    }
    const std::string shown = ui_->row_value(S::kGameVolume);
    trim->note = std::string(h.game->title_en) + ": six presses of Left on Settings, Sound, Game volume show " + shown +
                 text(" and change its level by %.2f dB (want %.2f)", got, want) + "; settings.toml holds " + h.game->id +
                 " " + std::to_string(disk.volume_of(h.game->id)) + "%, " + others;
    trim->ok = ui_->page() == Page::kSettings && ui_->tab() == 1 && shown == std::to_string(kTrimmed) + "%" &&
               std::abs(got - want) <= 0.1 && disk.volume_of(h.game->id) == kTrimmed && alone && warning.empty() &&
               disk.master_volume == 80;
    trim->ok = shoot("game-volume-trim.png", trim->note) && trim->ok;
    return true;
  });
  // To each other game by its card, and back to this one: every game's level as its own volume makes it.
  press(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(16));
  select(Page::kPause, 7, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN);  // Quit to menu
  press(SDL_SCANCODE_RETURN);
  S_.push_back(wait(kSettle));
  std::vector<size_t> tour;
  if (g_loud.games.size() > 1)
    for (size_t i = 0; i < g_loud.games.size(); ++i) tour.push_back(i);  // this one is the last
  for (const size_t i : tour) {
    const GameDesc *to = g_loud.games[i].game;
    press(SDL_SCANCODE_ESCAPE);  // the title menu, up to the cards
    S_.push_back(wait(16));
    select(Page::kGameSelect, static_cast<int>(to - games().data()), SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT);
    press(SDL_SCANCODE_RETURN);
    S_.push_back([this, to] {
      return (ui_->page() == Page::kTitle && game_ == to && machine_ && !check_job_.valid()) ||
             st_->stage_waited(120);  // the set checked again on a thread
    });
    S_.push_back(wait(16));
    S_.push_back([=, this] {
      GameHeard &h = g_loud.games[i];
      const double level = played(h, h.play()).rms, before = i == g_loud.now ? trim->level : h.normal.rms;
      const bool same = game_ == to && std::abs(level - before) <= 0.05 && h.complete;
      trim->ok = trim->ok && same;
      trim->note += "; over to " + std::string(to->title_en) + (game_ == to ? "" : " (NOT REACHED)") +
                    text(": %.2f dBFS, %.2f before", level, before) + (same ? "" : " (CHANGED)");
      return true;
    });
  }
  S_.push_back([=, this] {
    step("game-volume-trim", trim->ok, "game-volume-trim.png",
         trim->note + (tour.empty() ? "; only Ibara's set is here, so no other game was gone over to" : ""));
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct LoudnessSteps;
}  // namespace

template <>
void App::group_steps<LoudnessSteps>() {
  add_loudness_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p == kLoudnessSelftestPhase; }, &App::group_steps<LoudnessSteps>);
[[maybe_unused]] const bool kLoudnessGroup = selftest_group("loudness", 270, [](SelftestRun &r) {
  loudness_selftests(r.log, r.options, r.art);
});

}  // namespace

}  // namespace rg
