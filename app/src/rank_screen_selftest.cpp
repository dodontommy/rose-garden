// The rank's story's screen (ui_rank.cpp, app_rank.cpp, rank_view.h): the groups `rank-screen` (Ibara),
// `rank-screen-blk` and `rank-screen-pink`, side by side. Each game's credits are first told on boards of their own (the
// machine alone, the recompiler, cache timing; one after another on one worker thread), as replays with their story and marks beside them, written
// into the start's replays folder as the program writes them:
//   long   the achievements' presses from a coin at frame 1500, a coin and Start every 180 frames from 200 after it (the
//          continues), to 300 frames into stage 2 (the rank story's own scripted credit, rank_story_selftest.cpp);
//   short  a coin and Start, then nothing pressed: to the title when the continue runs out, or 8000 frames after the
//          coin (Ibara's is the credit played in the program, below);
//   empty  a coin and Start, and the recording stopped two seconds after the credit began.
// Work RAM's rank is read after every frame of each, for the line's checks.
//
// Then a start of the game (Ibara's set is the self-test's; the others' zips in ROSEGARDEN_SELFTEST_ROMS, else their
// steps are reported skipped), on its title menu, with every credit's page opened from its replay and pictured, wide
// (1920 x 1080), upright (1080 x 1920) and on a handheld (1280 x 800, a pad in use: capitals at least 12 px, no key of
// the keyboard named), in English and in Japanese. Ibara's start first plays a short credit of its
// own in the program, nothing pressed after Start, fast-forwarded:
//   rank-screen-note           at its game over the quiet note shows over the game, in words, and for two seconds the
//                              page does not open by itself (the game runs on under it);
//   rank-screen-start-plays-on a coin and Start pressed there: the player is back in play within five seconds (a
//                              continue), and the note gone;
//   rank-screen-key-opens      at the next game over the note's key (Tab) opens the page over the frozen game; its
//                              numbers are the board's own story's; Back returns to the game at the frame it left;
//   rank-screen-moment-replay  opened again, Enter on the first of the three moments: it only asks (the credit can still
//                              be continued), Enter again: the credit is kept as a replay,
//                              which runs on to three seconds before the moment; the frame there is that one, and work RAM's
//                              rank there and at the moment is what the credit had (read after every frame of it);
//   rank-screen-from-replays   the replays page, its list by the pad on that replay: the page from the files kept beside it,
//                              the story as the board told it when the moment was chosen;
//   rank-screen-seek-back      Enter on its latest moment, and Back while the replay runs on to it: stopped, the
//                              replays page again;
//   rank-screen-told-again     a replay whose story and marks are deleted, opened the same way: told again from the replay
//                              on a worker thread (its progress drawn), the same story and marks as the board told, and
//                              both written again;
//   rank-screen-from-records   the Records page, Shift+Enter: the page of the plain credit kept with the highest score.
// For each game:
//   rank-screen-numbers-<game> every credit's page: each cause that moved the rank a row with the engine's own sum, on
//                              the gauge's scale from the credit's first rank, none else, largest first; the three moments the
//                              engine's; and each of those amounts drawn on the page (the ink of its words) where it belongs;
//   rank-screen-line-<game>    the line against work RAM's rank: at every sample of the story exactly; the hardest frame
//                              of each stage within the creep of one sample; the highest column drawn where the board was
//                              at its highest;
//   rank-screen-pictures-<game> the pictures, each with no word off its panel, clipped or over another.
#include <algorithm>
#include <cmath>
#include <future>
#include <map>
#include <memory>

#include "app.h"
#include "ink_log.h"
#include "machine_engine.h"
#include "rank_view.h"
#include "replay.h"
#include "romset.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

constexpr int kRankScreenPhase = 84, kRankScreenBlkPhase = 85, kRankScreenPinkPhase = 86;  // the museum's 80..83
constexpr uint64_t kCoinAt = 1500, kContinuesFrom = kCoinAt + 200, kGiveUp = kCoinAt + 17000, kAfterStage2 = 300;
constexpr uint64_t kShortGiveUp = kCoinAt + 8000, kEmptyFor = 120;
constexpr int kFramesPerLoop = 24;

uint32_t rank_address(const std::string &id) {
  return id == "ibara" ? 0x0C27DFF8 : id == "ibarablk" ? 0x0C297A3C : 0x0C453AB0;  // findings.md, "The rank story"
}
uint32_t read_rank(const ibara::Machine &m, uint32_t address) {
  const std::vector<uint8_t> &ram = m.work_ram();
  const size_t at = address - ibara::Machine::kWorkRamBase;
  return static_cast<uint32_t>(ram[at]) << 24 | static_cast<uint32_t>(ram[at + 1]) << 16 |
         static_cast<uint32_t>(ram[at + 2]) << 8 | ram[at + 3];
}
std::string short_id(const std::string &id) { return id == "ibara" ? "ibara" : id == "ibarablk" ? "blk" : "pink"; }

// A credit told on a board of its own.
struct Told {
  std::string problem;
  Replay replay;
  RankStory story;
  RankMarks marks;
  std::vector<uint32_t> rank;  // work RAM's rank after each frame (index: the frame)
  std::vector<uint32_t> picture;
  std::filesystem::path file;  // where it was written in the start's replays folder
};
struct GameTold {
  const GameDesc *game = nullptr;
  std::filesystem::path set;
  std::string problem;
  Told credit[3];  // long, short, empty
  bool short_played = false;  // Ibara's short credit is played in the program, not told here
  double seconds = 0;
};
const char *const kKinds[3] = {"long", "short", "empty"};

void tell_one(const ibara::Roms &roms, const std::string &id, int kind, Told &out) {
  const ibara::RtcTime clock = {2026, 12, 18, 6, 12, 0, 0};
  auto m = std::make_unique<ibara::Machine>(roms, clock);
  m->set_cpu_timing(ibara::Machine::CpuTiming::cache);
  ibara::recomp::use_recompiler(*m);
  Replay &rec = out.replay;
  rec.begin(id, clock, m->eeprom());
  rec.cpu_timing = m->cpu_timing();
  out.story.attach(*m, id);
  out.marks.attach(id);
  const uint32_t at = rank_address(id);
  out.rank.push_back(read_rank(*m, at));
  uint64_t stage2 = 0, began = 0;
  while (true) {
    const uint64_t f = m->frame() + 1;
    const auto &credits = out.story.credits();
    if (kind == 0 && (f > kGiveUp || (stage2 && f > stage2 + kAfterStage2))) break;
    if (kind == 1 && (f > kShortGiveUp || (!credits.empty() && credits.back().ended))) break;
    if (kind == 2 && (f > kShortGiveUp || (began && f > began + kEmptyFor))) break;
    using B = ibara::Button;
    for (const B b : {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right}) {
      bool down = false;
      if (kind == 0) {
        down = f >= kCoinAt && ach_play_held(b, f - kCoinAt);
        if (f >= kContinuesFrom && b == B::coin1) down = down || (f % 180 >= 51 && f % 180 < 55);
        if (f >= kContinuesFrom && b == B::start1) down = down || (f % 180 >= 57 && f % 180 < 59);
      } else {
        down = (b == B::coin1 && f >= kCoinAt && f < kCoinAt + 6) || (b == B::start1 && f >= kCoinAt + 60 && f < kCoinAt + 66);
      }
      m->set_button(b, down);
    }
    rec.note(*m);
    m->run_frame();
    out.story.after_frame(*m);
    out.marks.after_frame(*m);
    out.rank.push_back(read_rank(*m, at));
    if (!stage2 && !credits.empty() && credits.back().stages.size() >= 2) stage2 = m->frame();
    if (!began && !credits.empty()) began = m->frame();
  }
  out.story.finish();
  out.story.detach();
  const HudText hud = find_hud(m->work_ram());
  rec.stage = hud.stage;
  rec.score = hud.found ? hud.score1 : -1;
  rec.end_ram = m->ram_crc();
  rec.end_picture = m->picture_crc();
  // Its last picture upright, as the program keeps it.
  const std::vector<uint32_t> &src = m->screen();
  constexpr int SW = ibara::Machine::kScreenWidth, GW = ibara::Machine::kScreenHeight, GH = ibara::Machine::kScreenWidth;
  out.picture.resize(static_cast<size_t>(GW) * GH);
  for (int y = 0; y < GH; ++y)
    for (int x = 0; x < GW; ++x) out.picture[static_cast<size_t>(y) * GW + x] = src[static_cast<size_t>(x) * SW + (SW - 1 - y)];
}

void tell_game(GameTold &g) {
  const auto t0 = std::chrono::steady_clock::now();
  RomSetResult r = read_rom_set(g.set, g.game);
  if (!r.problems.empty()) {
    g.problem = "its set could not be read: " + describe(r.problems);
    return;
  }
  const ibara::Game *machine_game = ibara::find_game(g.game->mame_set);
  if (!machine_game) {
    g.problem = "the machine does not know it";
    return;
  }
  ibara::Roms roms;
  try {
    roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]), std::move(r.files.data[2]),
                                   r.files.data[3], *machine_game);
  } catch (const ibara::RomError &e) {
    g.problem = e.what();
    return;
  }
  // One board at a time, on this one worker thread: the gate gives a group one slot (about a core), and the timing
  // checks of the groups beside it (clip-pace, the pace of play) suffer from every thread more.
  for (int k = 0; k < 3; ++k)
    if (k != 1 || !g.short_played) tell_one(roms, g.game->id, k, g.credit[k]);
  g.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// Writes a game's three credits into `data`'s replays folder, as the program writes a replay and its story and marks.
std::string write_credits(GameTold &g, const std::filesystem::path &data) {
  const char *when[3] = {"2026-12-18T06:10:00", "2026-12-18T06:11:00", "2026-12-18T06:12:00"};
  const std::filesystem::path dir = replays_dir(data, g.game->id);
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  for (int k = 0; k < 3; ++k) {
    if (k == 1 && g.short_played) continue;
    Told &t = g.credit[k];
    t.replay.recorded = when[k];
    if (std::string e = save_replay(dir, t.replay, t.picture, t.file); !e.empty()) return e;
    if (std::string e = save_rank_story(rank_story_file(t.file), t.story); !e.empty()) return e;
    if (std::string e = save_rank_marks(rank_marks_file(t.file), t.marks); !e.empty()) return e;
  }
  return {};
}

// What the self-test keeps across its starts.
struct Probe {
  std::map<std::string, std::shared_ptr<GameTold>> told;
  std::map<std::string, std::shared_future<void>> ready;
  // Ibara's credit played in the program.
  bool driving = false;
  uint64_t coin = 0, start_at = 0;  // frames of its coin and Start
  std::vector<uint32_t> live_rank;  // work RAM's rank after each frame of it (index: the frame)
  std::vector<uint32_t> replay_rank;
  bool live_done = false;
  bool press_continue = false;
  uint64_t continue_from = 0;
  // For each game's steps.
  bool numbers = true, line = true, pictures = true;
  std::string numbers_note, line_note, pictures_note;
  int pictures_made = 0, words_checked = 0;
};
Probe g;

bool ours(int phase) { return phase >= kRankScreenPhase && phase <= kRankScreenPinkPhase; }
std::string game_of(int phase) {
  return phase == kRankScreenPhase ? "ibara" : phase == kRankScreenBlkPhase ? "ibarablk" : "pinkswts";
}

std::string num(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.4f", v);
  return b;
}

// rank-screen-numbers: the view of credit `c` against the engine's story.
std::string numbers_problem(const RankView &v, const RankStory &s) {
  if (v.credit < 0 || v.credit >= static_cast<int>(s.credits().size())) return "no credit shown";
  const RankCredit &c = s.credits()[static_cast<size_t>(v.credit)];
  if (v.base != c.rank_from) return "the gauge's 0 is not the credit's first rank";
  for (int i = 0; i < kRankCauses; ++i) {
    const auto cause = static_cast<RankCause>(i);
    for (const bool raised : {true, false}) {
      const int64_t raw = raised ? c.sums.harder[static_cast<size_t>(i)] : c.sums.easier[static_cast<size_t>(i)];
      const auto &rows = raised ? v.raised : v.lowered;
      const auto it = std::find_if(rows.begin(), rows.end(), [&](const RankView::Row &r) { return r.cause == cause; });
      const std::string what = std::string(rank_cause_name(cause)) + (raised ? " raised" : " lowered");
      if (raw == 0 && it != rows.end()) return what + ": a row for nothing";
      if (raw != 0 && it == rows.end()) return what + ": no row for " + std::to_string(raw);
      if (raw != 0 && (it->raw != raw || std::fabs(it->amount - rank_amount(raw, c.rank_from)) > 1e-9))
        return what + ": the row holds " + std::to_string(it->raw) + ", the engine " + std::to_string(raw);
    }
  }
  for (const auto *rows : {&v.raised, &v.lowered})
    for (size_t i = 1; i < rows->size(); ++i)
      if ((*rows)[i].raw > (*rows)[i - 1].raw) return "the rows are not largest first";
  size_t k = 0;
  for (const RankJump &m : c.sums.top) {
    if (m.change == 0) continue;
    if (k >= v.top_moments.size() || !(v.top_moments[k].jump == m) ||
        std::fabs(v.top_moments[k].amount + rank_amount(m.change, c.rank_from)) > 1e-9)
      return "moment " + std::to_string(k + 1) + " is not the engine's";
    ++k;
  }
  if (k != v.top_moments.size()) return "a moment the engine does not have";
  return {};
}

// rank-screen-line: the view's line against work RAM's rank after each frame.
std::string line_problem(const RankView &v, const RankStory &s, const std::vector<uint32_t> &ram, int columns,
                         std::string &said) {
  const RankCredit &c = s.credits()[static_cast<size_t>(v.credit)];
  auto board = [&](uint32_t f) { return f < ram.size() ? rank_gauge(ram[f], v.base) : 0.0; };
  // At each sample, exactly the board.
  int samples = 0;
  for (const RankSample &x : s.samples()) {
    if (x.frame < c.from || x.frame > c.to) continue;
    ++samples;
    const bool there = std::any_of(v.line.begin(), v.line.end(), [&](const RankView::Point &p) {
      return p.frame == x.frame && std::fabs(p.gauge - board(x.frame)) < 1e-9;
    });
    if (!there) return "no point of the line at the sample of frame " + std::to_string(x.frame) + " at the board's " + num(board(x.frame));
  }
  // The creep of the sample a frame is in, on the gauge: how near the line can be between two samples.
  auto creep_at = [&](uint32_t f) {
    for (const RankSample &x : s.samples())
      if (x.frame >= f) return std::fabs(rank_amount(x.creep_sum(), v.base));
    return 0.0;
  };
  double worst = 0;
  for (const RankView::Stage &st : v.stages) {
    uint32_t peak = st.from;
    for (uint32_t f = st.from; f <= st.to && f < ram.size(); ++f)
      if (board(f) > board(peak)) peak = f;
    const double off = std::fabs(v.gauge_at(peak) - board(peak)), tol = creep_at(peak) + 1e-9;
    worst = std::max(worst, off);
    said += "stage " + std::to_string(st.stage) + "'s hardest at frame " + std::to_string(peak) + " " + num(board(peak)) +
            ", the line " + num(v.gauge_at(peak)) + "; ";
    if (off > tol)
      return "stage " + std::to_string(st.stage) + "'s hardest, frame " + std::to_string(peak) + ": the board " +
             num(board(peak)) + ", the line " + num(v.gauge_at(peak)) + " (within " + num(tol) + " wanted)";
  }
  // The highest column drawn holds the board's highest, and is where the board had it.
  const std::vector<RankColumn> cols = rank_columns(v, columns);
  int top = -1;
  for (int i = 0; i < columns; ++i)
    if (cols[static_cast<size_t>(i)].any && (top < 0 || cols[static_cast<size_t>(i)].hi > cols[static_cast<size_t>(top)].hi)) top = i;
  uint32_t peak = c.from;
  for (uint32_t f = c.from; f <= c.to && f < ram.size(); ++f)
    if (board(f) > board(peak)) peak = f;
  if (top < 0) return "no column drawn";
  const double span = std::max<double>(1, v.to - v.from);
  const auto fa = static_cast<uint32_t>(v.from + std::floor(span * top / columns)),
             fb = static_cast<uint32_t>(v.from + std::ceil(span * (top + 1) / columns));
  double there = -1e9;
  for (uint32_t f = fa > 0 ? fa - 1 : 0; f <= fb + 1 && f < ram.size(); ++f) there = std::max(there, board(f));
  const double hi = cols[static_cast<size_t>(top)].hi, tol = creep_at(peak) + 1e-9;
  said += std::to_string(samples) + " samples exact; the highest column " + std::to_string(top) + " of " +
          std::to_string(columns) + " (frames " + std::to_string(fa) + "-" + std::to_string(fb) + ") at " + num(hi) +
          ", the board's highest " + num(board(peak)) + " at frame " + std::to_string(peak) + "; most off at a stage's peak " +
          num(worst);
  if (hi < board(peak) - tol || there < hi - tol)
    return "the highest column (" + num(hi) + ", frames " + std::to_string(fa) + "-" + std::to_string(fb) +
           ") is not where the board was highest (" + num(board(peak)) + " at frame " + std::to_string(peak) + ")";
  return {};
}

}  // namespace

// Before each board frame of Ibara's credit in the program: a coin and Start, then nothing; and a coin and Start
// at the first game over (the continue).
void App::rank_screen_inputs() {
  if (!ours(opt_.selftest_phase) || !machine_ || !g.driving || player_ || mode_ != Mode::kGame) return;
  const uint64_t f = machine_->frame() + 1;
  if (g.coin == 0) {
    g.coin = std::max<uint64_t>(f, game_->coin_ready_frame) + 10;
    g.start_at = g.coin + 60;
  }
  using B = ibara::Button;
  bool coin = f >= g.coin && f < g.coin + 6, start = f >= g.start_at && f < g.start_at + 6;
  if (g.press_continue && f >= g.continue_from) {
    coin = coin || (f >= g.continue_from && f < g.continue_from + 6);
    start = start || (f >= g.continue_from + 40 && f < g.continue_from + 46);
  }
  input_.press(B::coin1, coin);
  input_.press(B::start1, start);
}

void App::rank_screen_after_frame() {
  if (!ours(opt_.selftest_phase) || !machine_) return;
  const uint32_t r = read_rank(*machine_, rank_address(game_id()));
  std::vector<uint32_t> &v = player_ ? g.replay_rank : g.live_rank;
  if (!player_ && g.live_done) return;  // the program's own credit, from its first frame to the moment chosen
  if (v.size() <= machine_->frame()) v.resize(machine_->frame() + 1, 0);
  v[machine_->frame()] = r;
}

void App::add_rank_screen_steps() {
  if (!ours(opt_.selftest_phase)) return;
  auto &S_ = st_->script;
  const std::string id = game_of(opt_.selftest_phase), sid = short_id(id);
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
  auto fast = [this](bool on) {
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), on);
    st_->fast_frames = on ? kFramesPerLoop : 0;
  };
  // A look at the screen: rendered with the ink log on, read back.
  struct Look {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    bool read = false;
    std::vector<InkBox> words;
  };
  auto look = [this] {
    Look p;
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    p.words = std::move(log.boxes);
    log.boxes.clear();
    p.read = read_canvas(p.rgb, p.w, p.h);
    present();
    return p;
  };
  auto words_in = [](const Look &p, const std::string &text, const std::string &region) {
    return std::count_if(p.words.begin(), p.words.end(), [&](const InkBox &b) {
      return b.text == text && (region.empty() || b.region == region);
    });
  };
  // The page shown now, checked and pictured: its numbers against `story`, its line against `ram` (when given), each
  // amount drawn where it belongs, and its pictures wide, upright and at 1280 x 800 in both languages, every word in its place.
  auto check_page = [this, look, words_in, sid](const std::string &kind, const RankStory &story, const std::vector<uint32_t> *ram) {
    ui_->settle();
    const RankView *v = nullptr;
    if (rank_.views && !rank_.views->empty()) v = &rank_.views->back();
    const std::string head = kind + ": ";
    if (!v || v->empty()) {
      g.numbers = false;
      g.numbers_note += head + "no credit shown; ";
      return;
    }
    if (std::string e = numbers_problem(*v, story); !e.empty()) {
      g.numbers = false;
      g.numbers_note += head + e + "; ";
    } else {
      g.numbers_note += head + std::to_string(v->raised.size()) + " raised, " + std::to_string(v->lowered.size()) +
                        " lowered, " + std::to_string(v->top_moments.size()) + " moments, the engine's; ";
    }
    const std::string keep = language();
    const SDL_Point canvas = test_canvas_;
    int plot_columns = 0;
    const bool pad_before = ui_->pad_in_use();
    // Wide, upright, and a handheld's 1280 x 800 with a pad in use (no capitals under kLeastCap, no key of the
    // keyboard named).
    for (const int shape : {0, 1, 2})
      for (const char *lang : {"en", "ja"}) {
        const bool tall = shape == 1, handheld = shape == 2;
        test_canvas_ = tall ? SDL_Point{1080, 1920} : handheld ? SDL_Point{1280, 800} : SDL_Point{1920, 1080};
        set_language(lang);
        if (handheld) ui_->set_device(Device::kPad);
        render();  // the canvas at its size, the page laid out for it
        present();
        ui_->settle();
        const Look p = look();
        const std::string file = "rank-screen-" + sid + "-" + kind + "-" + (tall ? "tall" : handheld ? "handheld" : "wide") +
                                 "-" + lang + ".png";
        const bool wrote = p.read && write_png(st_->out / file, p.rgb, p.w, p.h);
        g.pictures = g.pictures && wrote;
        g.pictures_made += wrote;
        if (shape == 0 && std::string(lang) == "en") plot_columns = std::max(1, static_cast<int>(ui_->rank_plot().w / std::max(1.0f, std::round(2 * std::min(p.w / 1920.0f, p.h / 1080.0f)))));
        std::vector<std::string> wrong = ink_problems(p.words, p.w, p.h);
        if (handheld) {
          for (const InkBox &b : p.words) {
            if (b.cap > 0 && b.cap < kLeastCap - 0.25f)
              wrong.push_back("\"" + b.text + "\" its capitals " + std::to_string(b.cap) + " px high");
            if (const std::string k = selftest::key_named(b.text); !k.empty())
              wrong.push_back("\"" + b.text + "\" names the key " + k + " with a pad in use");
          }
          ui_->set_device(pad_before ? Device::kPad : Device::kKeyboard);
        }
        if (!wrong.empty()) {
          g.pictures = false;
          g.pictures_note += file + ": " + listed(wrong, 3) + "; ";
        }
        // Each amount, drawn where it belongs.
        for (const auto *rows : {&v->raised, &v->lowered})
          for (const RankView::Row &r : *rows) {
            ++g.words_checked;
            const char *region = rows == &v->raised ? "what raised it" : "what lowered it";
            if (words_in(p, rank_amount_text(r.amount), region) < 1) {
              g.numbers = false;
              g.numbers_note += file + ": " + rank_amount_text(r.amount) + " not drawn in " + region + "; ";
            }
          }
        for (const RankView::Moment &m : v->top_moments) {
          ++g.words_checked;
          if (words_in(p, rank_amount_text(m.amount), "the rank's moments") < 1) {
            g.numbers = false;
            g.numbers_note += file + ": the moment's " + rank_amount_text(m.amount) + " not drawn; ";
          }
        }
      }
    set_language(keep);
    test_canvas_ = canvas;
    render();
    present();
    if (ram) {
      std::string said;
      if (std::string e = line_problem(*v, story, *ram, plot_columns, said); !e.empty()) {
        g.line = false;
        g.line_note += head + e + "; ";
      } else {
        g.line_note += head + said + "; ";
      }
    }
  };
  // Waits for the told credits of this game, writes them as replays into this start's folder, lists them.
  S_.push_back([this, id] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(20));

  if (opt_.selftest_phase == kRankScreenPhase) {
    // Ibara's credit in the program: Play, a coin and Start, nothing more, fast-forwarded to its game over.
    S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
    S_.push_back([this] {
      ui_->set_selection(Page::kTitle, 0);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this, fast] {
      if (mode_ != Mode::kGame) return false;
      g.driving = true;
      fast(true);
      return true;
    });
    auto to_game_over = [this, fast](uint64_t give_up) {
      return [this, fast, give_up] {
        if (marks_.out() && rank_note_on()) {
          fast(false);
          return true;
        }
        if (machine_->frame() > give_up) {
          fast(false);
          return true;
        }
        return false;
      };
    };
    S_.push_back(to_game_over(30000));
    // rank-screen-note: the note over the game, and two seconds of the game going on under it.
    auto seen_over = std::make_shared<uint64_t>(0);
    S_.push_back([this, step, look, words_in, seen_over] {
      *seen_over = machine_->frame();
      if (!rank_note_on()) {
        step("rank-screen-note", false, "", "no game over with the note by frame " + std::to_string(machine_->frame()));
        return true;
      }
      const Look p = look();
      const bool wrote = p.read && write_png(st_->out / "rank-screen-note.png", p.rgb, p.w, p.h);
      // The plate's title in the game's capitals.
      auto upper = [](std::string t) {
        for (char &c : t)
          if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        return t;
      };
      const bool words = std::any_of(p.words.begin(), p.words.end(),
                                     [&](const InkBox &b) { return upper(b.text) == upper(tr(S::kRankStory)); });
      st_->log->steps.push_back({"rank-screen-note", wrote && words, "rank-screen-note.png",
                                 std::string("the game over at frame ") + std::to_string(marks_.out_since()) +
                                     (words ? ": the note's words drawn" : ": the note's words NOT drawn")});
      return true;
    });
    S_.push_back([this, seen_over] {
      // Two seconds: the page never opens by itself.
      if (mode_ != Mode::kGame || ui_->page() == Page::kRankStory) {
        st_->log->steps.back().ok = false;
        st_->log->steps.back().note += "; the page opened by itself";
        return true;
      }
      return machine_->frame() >= *seen_over + 120;
    });
    S_.push_back([this] {
      if (!st_->log->steps.empty() && st_->log->steps.back().name == "rank-screen-note")
        st_->log->steps.back().note += "; for two seconds after it the game went on under the note, the page closed";
      // rank-screen-start-plays-on: a coin and Start.
      g.press_continue = true;
      g.continue_from = machine_->frame() + 2;
      return true;
    });
    S_.push_back([this, step] {
      const bool back = !marks_.out();
      if (!back && machine_->frame() < g.continue_from + 300) return false;
      bool continued = false;
      for (const RankMark &k : marks_.marks()) continued = continued || (k.kind == RankMark::Kind::kContinue && k.frame >= g.continue_from);
      g.press_continue = false;
      step("rank-screen-start-plays-on", back && continued && !rank_note_on() && mode_ == Mode::kGame, "",
           std::string("Start pressed at frame ") + std::to_string(g.continue_from + 40) +
               (back ? ": back in play by frame " + std::to_string(machine_->frame()) : ": NOT back in play") +
               (continued ? ", a continue" : ", no continue seen") + (rank_note_on() ? ", the note still shown" : ", the note gone"));
      return true;
    });
    S_.push_back([fast] {
      fast(true);
      return true;
    });
    S_.push_back(to_game_over(60000));
    // rank-screen-key-opens: Tab at the note.
    auto opened_at = std::make_shared<uint64_t>(0);
    S_.push_back([this] { return rank_note_on() || machine_->frame() > 60000; });
    S_.push_back(key(SDL_SCANCODE_TAB));
    S_.push_back(wait(3));
    S_.push_back([this, opened_at, check_page] {
      *opened_at = 0;
      if (ui_->page() == Page::kRankStory && mode_ == Mode::kMenu) {
        *opened_at = machine_->frame();
        RankStory now = story_;  // the board's own, as it stands (frozen under the page)
        now.finish();
        check_page("short", now, &g.live_rank);
      }
      return true;
    });
    S_.push_back(wait(20));
    S_.push_back([this, opened_at] {
      // Still frozen where it was opened, after twenty loops.
      if (*opened_at && machine_->frame() != *opened_at) *opened_at = 0;
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    // At once (the loop that took Back ran no frame of the game yet).
    S_.push_back([this, step, opened_at] {
      const bool opened = *opened_at && rank_.views == nullptr;  // closed by Back
      const bool back = mode_ == Mode::kGame && machine_->frame() == *opened_at;
      step("rank-screen-key-opens", opened && back && g.numbers, "rank-screen-ibara-short-wide-en.png",
           "Tab at the note: the page over the frozen game at frame " + std::to_string(*opened_at) +
               (back ? "; Back: the game again at that frame" : "; Back did NOT return to the game where it was") + "; " +
               g.numbers_note);
      return true;
    });
    // rank-screen-moment-replay: opened again, Enter on the first moment.
    S_.push_back(key(SDL_SCANCODE_TAB));
    S_.push_back(wait(3));
    auto want = std::make_shared<std::pair<uint64_t, uint64_t>>(0, 0);  // the moment's frame, and where the replay goes
    auto snapshot = std::make_shared<RankStory>();
    S_.push_back([this, want, snapshot] {
      if (ui_->page() != Page::kRankStory || !rank_.views || rank_.views->empty() || rank_.views->back().top_moments.empty())
        return true;
      want->first = rank_.views->back().top_moments.front().jump.frame;
      want->second = want->first > 180 ? want->first - 180 : 0;
      *snapshot = story_;
      snapshot->finish();
      ui_->set_selection(Page::kRankStory, 0);
      g.live_done = true;
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    // The credit can still be continued: the first press only asks; the second watches.
    auto asked = std::make_shared<bool>(false);
    S_.push_back(wait(3));
    S_.push_back([this, asked] {
      *asked = ui_->page() == Page::kRankStory && mode_ == Mode::kMenu && !player_ && rec_.credit;
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    auto at_seek = std::make_shared<std::pair<uint64_t, uint32_t>>(0, 0);
    S_.push_back([this, at_seek] {
      // Where the replay stands as it has run on (the loop that ended it ran no frame of it to be seen).
      if (!(player_ && !seek_.on) && st_->stage_frames <= 4000) return false;
      if (machine_) *at_seek = {machine_->frame(), read_rank(*machine_, rank_address(game_id()))};
      return true;
    });
    S_.push_back([this, want] { return !player_ || machine_->frame() >= want->first + 2 || st_->stage_frames > 2000; });
    S_.push_back([this, step, want, at_seek, asked] {
      const uint64_t to = want->second, at = want->first;
      const bool frame_ok = want->first && at_seek->first == to;
      const bool rank_there = to < g.live_rank.size() && at_seek->second == g.live_rank[to];
      const bool rank_at = at < g.live_rank.size() && at < g.replay_rank.size() && g.replay_rank[at] == g.live_rank[at];
      step("rank-screen-moment-replay", *asked && frame_ok && rank_there && rank_at && player_.has_value(), "",
           std::string(*asked ? "Enter once asked first (the credit could still be continued: still on the page, still "
                                "in the credit), again watched it; "
                              : "Enter once did NOT only ask: ") +
               "the first moment at frame " + std::to_string(at) + "; the replay ran on to frame " +
               std::to_string(at_seek->first) + " (" + std::to_string(to) + " wanted), the rank there " +
               hex32(at_seek->second) + " (the credit's " + (to < g.live_rank.size() ? hex32(g.live_rank[to]) : "?") +
               "), at the moment " + (at < g.replay_rank.size() ? hex32(g.replay_rank[at]) : "?") + " (the credit's " +
               (at < g.live_rank.size() ? hex32(g.live_rank[at]) : "?") + ")");
      return true;
    });
    // rank-screen-from-replays: the replays page, its list by the pad on the credit just kept.
    S_.push_back([this] {
      stop_replay();  // the title menu, the replays page over it
      return true;
    });
    S_.push_back(wait(5));
    S_.push_back([this] {
      int at = 0;
      for (size_t i = 0; i < replays_.size(); ++i)
        if (replays_[i].file == last_replay_) at = static_cast<int>(i);
      ui_->set_selection(Page::kReplays, at);
      render();
      ui_->nav(Nav::kAlt, Device::kPad);  // its list, down to The rank's story
      ui_->nav(Nav::kDown, Device::kPad);
      ui_->nav(Nav::kDown, Device::kPad);
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
      return true;
    });
    S_.push_back(wait(3));
    S_.push_back([this] {
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
      return true;
    });
    S_.push_back(wait(5));
    S_.push_back([this, step, snapshot] {
      const bool open = ui_->page() == Page::kRankStory && rank_.views != nullptr;
      const bool same = open && rank_.story == *snapshot && rank_.marks.whole() && !rank_.marks.marks().empty();
      step("rank-screen-from-replays", same && rank_.replay == last_replay_, "",
           open ? std::string("its page from ") + path_to_utf8(rank_.replay.filename()) + " and the files beside it: " +
                      (rank_.story == *snapshot ? "the story the board told" : "NOT the story the board told") + ", " +
                      std::to_string(rank_.marks.marks().size()) + " marks"
                : "the page did not open from the replays page");
      return true;
    });
    // rank-screen-seek-back: Enter on its latest moment (a replay's page: at once), and Back while it runs on there.
    auto seek_to = std::make_shared<uint64_t>(0);
    auto back_at = std::make_shared<uint64_t>(0);
    S_.push_back([this, seek_to] {
      if (ui_->page() != Page::kRankStory || !rank_.views || rank_.views->empty()) return true;
      const auto &ms = rank_.views->back().top_moments;
      int last = 0;
      for (size_t i = 0; i < ms.size(); ++i)
        if (ms[i].jump.frame > ms[static_cast<size_t>(last)].jump.frame) last = static_cast<int>(i);
      if (ms.empty()) return true;
      *seek_to = ms[static_cast<size_t>(last)].jump.frame > 180 ? ms[static_cast<size_t>(last)].jump.frame - 180 : 0;
      ui_->set_selection(Page::kRankStory, last);
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    auto waited = std::make_shared<uint64_t>(0);
    S_.push_back([this, back_at, waited] {
      // Running on, a loop of it run at least (500 frames a loop under the self-test).
      if (!(seek_.on && machine_ && machine_->frame() > 0) && st_->stage_frames < 3000) return false;
      *waited = st_->stage_frames;
      if (seek_.on && machine_) {
        *back_at = machine_->frame();
        push_key(window_, SDL_SCANCODE_ESCAPE, true);
        push_key(window_, SDL_SCANCODE_ESCAPE, false);
      }
      return true;
    });
    S_.push_back(wait(5));
    S_.push_back([this, step, seek_to, back_at, waited] {
      const bool stopped = *back_at && *back_at < *seek_to && !seek_.on && !player_ && mode_ == Mode::kMenu &&
                           ui_->page() == Page::kReplays;
      step("rank-screen-seek-back", stopped, "",
           *back_at ? "running on " + std::to_string(*waited) + " loop(s) after Enter; Back at frame " +
                          std::to_string(*back_at) + " of the " + std::to_string(*seek_to) +
                          " it was running on to: " +
                          (stopped ? "stopped there, the replays page again" : "NOT stopped, or not back on the replays page")
                    : "the replay never ran on to the moment (to frame " + std::to_string(*seek_to) + "; now: page " +
                          std::to_string(static_cast<int>(ui_->page())) + (player_ ? ", a replay at frame " +
                          std::to_string(machine_ ? machine_->frame() : 0) : std::string(", no replay")) + ")");
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(4));
  }

  // The credits told on boards of their own: written as replays here, each one's page opened from its replay.
  auto told = std::make_shared<std::shared_ptr<GameTold>>();
  S_.push_back([this, id, told] {
    const auto it = g.ready.find(id);
    if (it == g.ready.end()) return true;
    if (it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    *told = g.told[id];
    if ((*told)->problem.empty()) {
      if (std::string e = write_credits(**told, opt_.data); !e.empty()) (*told)->problem = "its replays could not be written: " + e;
    }
    refresh_replays();
    return true;
  });
  for (int k = 0; k < 3; ++k) {
    if (opt_.selftest_phase == kRankScreenPhase && k == 1) continue;  // Ibara's short credit is the one played above
    S_.push_back([this, told, k, check_page] {
      GameTold &gt = **told;
      if (!gt.problem.empty()) return true;
      ui_->open(Page::kTitle);
      mode_ = Mode::kMenu;
      open_rank_of_replay(gt.credit[k].file, shown_time(gt.credit[k].replay.recorded), true);
      if (rank_.views) check_page(kKinds[k], gt.credit[k].story, &gt.credit[k].rank);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(3));
  }

  if (opt_.selftest_phase == kRankScreenPhase) {
    // rank-screen-told-again: the empty credit's story and marks deleted, then opened from the replays page.
    S_.push_back([this, told] {
      GameTold &gt = **told;
      if (!gt.problem.empty()) return true;
      std::error_code ec;
      std::filesystem::remove(rank_story_file(gt.credit[2].file), ec);
      std::filesystem::remove(rank_marks_file(gt.credit[2].file), ec);
      ui_->open(Page::kTitle);
      ui_->push(Page::kReplays);
      refresh_replays();
      for (size_t i = 0; i < replays_.size(); ++i)
        if (replays_[i].file == gt.credit[2].file) ui_->set_selection(Page::kReplays, static_cast<int>(i));
      render();
      ui_->nav(Nav::kAlt, Device::kPad);  // its list, down to The rank's story
      ui_->nav(Nav::kDown, Device::kPad);
      ui_->nav(Nav::kDown, Device::kPad);
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
      return true;
    });
    S_.push_back(wait(3));
    auto reading = std::make_shared<bool>(false);
    S_.push_back([this, reading] {
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
      *reading = rank_.job.valid();
      if (*reading) {
        Look p;
        ui_->settle();
        render();
        p.read = read_canvas(p.rgb, p.w, p.h);
        present();
        if (p.read) write_png(st_->out / "rank-screen-reading.png", p.rgb, p.w, p.h);
      }
      return true;
    });
    S_.push_back([this] { return !rank_.job.valid() || st_->stage_frames > 20000; });
    S_.push_back([this, step, told, reading] {
      GameTold &gt = **told;
      if (!gt.problem.empty()) {
        step("rank-screen-told-again", true, "", "skipped: " + gt.problem);
        return true;
      }
      RankStory again;
      RankMarks marks;
      const bool written = load_rank_story(rank_story_file(gt.credit[2].file), again).empty() &&
                           load_rank_marks(rank_marks_file(gt.credit[2].file), marks).empty();
      const bool same = rank_.views && rank_.story == gt.credit[2].story && rank_.marks == gt.credit[2].marks;
      step("rank-screen-told-again", *reading && same && written && again == gt.credit[2].story && marks == gt.credit[2].marks,
           *reading ? "rank-screen-reading.png" : "",
           std::string(*reading ? "told again on a worker thread, its progress drawn" : "NOT told on a worker thread") +
               "; " + (same ? "the same story and marks as the board told" : "NOT the story and marks the board told") +
               "; " + (written ? "both written beside the replay again" : "NOT written again") +
               (rank_.problem.empty() ? "" : "; " + rank_.problem) +
               (rank_.replay == gt.credit[2].file ? "" : "; of ANOTHER replay, " + path_to_utf8(rank_.replay.filename()) + ", not " +
                                                             path_to_utf8(gt.credit[2].file.filename())));
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(3));
    // rank-screen-from-records: Shift+Enter on the Records page.
    S_.push_back([this] {
      ui_->open(Page::kTitle);
      ui_->push(Page::kRecords);
      SDL_Event e{};
      e.type = SDL_EVENT_KEY_DOWN;
      e.key.timestamp = SDL_GetTicksNS();
      e.key.windowID = SDL_GetWindowID(window_);
      e.key.scancode = SDL_SCANCODE_RETURN;
      e.key.key = SDLK_RETURN;
      e.key.mod = SDL_KMOD_LSHIFT;
      e.key.down = true;
      SDL_PushEvent(&e);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back(wait(5));
    S_.push_back([this, step] {
      const ReplayEntry *best = nullptr;
      const std::vector<ReplayEntry> kept = list_replays(replays_dir(opt_.data, game_id()));
      for (const ReplayEntry &e : kept)
        if (e.problem.empty() && earns(e.head) && e.head.score >= 0 && (!best || e.head.score > best->head.score)) best = &e;
      const bool open = ui_->page() == Page::kRankStory && rank_.views;
      step("rank-screen-from-records", open && best && rank_.replay == best->file, "",
           best ? (open ? "its page of " : "no page of ") + path_to_utf8(best->file.filename()) + ", the plain credit kept with " +
                      shown_score(best->head.score) + (open && rank_.replay != best->file ? "; another was opened" : "")
                : "no plain credit kept");
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(3));
  }
  S_.push_back([this, step, told, sid] {
    const bool skipped = !*told || !(*told)->problem.empty();
    const std::string why = !*told ? "its credits were not told" : (*told)->problem;
    if (skipped && opt_.selftest_phase != kRankScreenPhase) {
      for (const char *s : {"numbers", "line", "pictures"})
        step(std::string("rank-screen-") + s + "-" + sid, false, "", why);
    } else {
      const std::string name = std::string(game_->title_en) + (skipped ? " (" + why + ")" : "") + ": ";
      step("rank-screen-numbers-" + sid, !skipped && g.numbers, "",
           name + std::to_string(g.words_checked) + " amounts looked for on the pictures; " + g.numbers_note);
      step("rank-screen-line-" + sid, !skipped && g.line, "", name + g.line_note);
      step("rank-screen-pictures-" + sid, !skipped && g.pictures && g.pictures_made >= 8,
           "rank-screen-" + sid + "-long-wide-en.png",
           name + std::to_string(g.pictures_made) + " pictures" + (g.pictures_note.empty() ? ", every word in its place" : ": " + g.pictures_note) +
               "; told on boards of their own in " + num((*told) ? (*told)->seconds : 0) + " s (" +
               std::to_string(*told ? (*told)->credit[0].replay.frames : 0) + ", " +
               std::to_string(*told ? (*told)->credit[1].replay.frames : 0) + " and " +
               std::to_string(*told ? (*told)->credit[2].replay.frames : 0) + " frames)");
    }
    g.driving = false;
    quit_ = true;
    return true;
  });
}

// One game's start (each game its own group, side by side): its credits told on boards of their own while the program
// starts, then its steps.
static void rank_screen_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase) {
  std::error_code ec;
  g = Probe{};
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  const bool ibara = phase == kRankScreenPhase;
  const std::string id = game_of(phase), sid = short_id(id);
  const GameDesc *gd = game_by_id(id.c_str());
  std::filesystem::path set = ibara && options.game ? *options.game : std::filesystem::path();
  if (!ibara && roms && *roms) set = path_from_utf8(roms) / (std::string(gd->mame_set) + ".zip");
  if (set.empty() || !std::filesystem::exists(set, ec)) {
    const std::string why = ibara         ? "no ROM set given"
                            : roms && *roms ? std::string("skipped: there is no ") + gd->mame_set + ".zip in " + roms
                                            : "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known";
    for (const char *step : {"numbers", "line", "pictures"})
      log.steps.push_back({std::string("rank-screen-") + step + "-" + sid, !ibara, "", why});
    return;
  }
  auto t = std::make_shared<GameTold>();
  t->game = gd;
  t->set = set;
  t->short_played = ibara;
  g.told[id] = t;
  g.ready[id] = std::async(std::launch::async, [t] { tell_game(*t); }).share();

  Options o = options;
  if (!ibara) {
    o.game.reset();
    o.play = id;
    o.roms = {{id, set}};
  }
  const std::filesystem::path d = options.data / ("selftest-rank-screen" + (ibara ? std::string() : "-" + sid));
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(game_dir(d, id) / "cache", ec);
  const std::filesystem::path art = game_dir(ibara ? first : options.data / ("selftest-" + sid), id) / "cache";
  if (std::filesystem::is_directory(art, ec))
    for (const auto &f : std::filesystem::directory_iterator(art, ec))
      std::filesystem::copy_file(f.path(), game_dir(d, id) / "cache" / f.path().filename(), ec);
  Settings settings;
  settings.first_run_done = true;
  save_settings(d, settings);
  o.selftest_phase = phase;
  o.log = &log;
  o.data = d;
  const size_t before = log.steps.size();
  {
    App app(std::move(o));
    app.run();
  }
  bool seen = false;
  for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == "rank-screen-pictures-" + sid;
  if (!seen) log.steps.push_back({"rank-screen-pictures-" + sid, false, "", "its start ended before this step"});
  for (auto &[name, f] : g.ready) f.wait();
}

namespace {
struct RankScreenSteps;
}  // namespace

template <>
void App::group_steps<RankScreenSteps>() {
  add_rank_screen_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps =
    selftest_steps([](int p) { return ours(p); }, &App::group_steps<RankScreenSteps>);
[[maybe_unused]] const bool kGroup = selftest_group("rank-screen", 380, [](SelftestRun &r) {
  rank_screen_selftests(r.log, r.options, r.art, kRankScreenPhase);
});
[[maybe_unused]] const bool kBlkGroup = selftest_group("rank-screen-blk", 380, [](SelftestRun &r) {
  rank_screen_selftests(r.log, r.options, r.art, kRankScreenBlkPhase);
});
[[maybe_unused]] const bool kPinkGroup = selftest_group("rank-screen-pink", 380, [](SelftestRun &r) {
  rank_screen_selftests(r.log, r.options, r.art, kRankScreenPinkPhase);
});

}  // namespace

}  // namespace rg
