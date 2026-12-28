// The ghost on the screen's self-test (ghost_view.h, app_ghost.cpp): the groups `ghost-screen` (Ibara),
// `ghost-screen-blk` and `ghost-screen-pink` (where ROSEGARDEN_SELFTEST_ROMS holds the set; else their steps are
// reported skipped), a start each, factory-fresh EEPROM, cache timing, the guide done, the game's art at hand.
//
// Before the start, on worker threads, boards alone (no ghost, no watcher of the blitter on them):
//   A  the achievements' presses from a coin kCoinAfter frames after the frame the program holds its board at behind
//      the menus (App::boot_hold_frame), continued; to some way past its first boss's coming. Its picture's and work
//      RAM's CRCs; its track (GhostRecorder, as a replay's is made) written as a ghost file.
//   B  the same presses from a coin kCoinLater frames later: another run. Its CRCs, and its replay written.
//   C  once A and B are done: B's replay played again, followed against A's track: what the engine says in each frame.
// The start:
//   1. Settings > Game: a damaged copy of A's file dropped on the window, refused in words; then A's file chosen on the
//      Ghost row (its picker answered): taken, the row and settings.toml say so.
//   2. Play: a live credit with A's presses, so A again, A's track as its ghost: in every frame it is shown its box is
//      the ship's as the board drew it; the credit stays plain; the board's picture and work RAM are A's (no ghost).
//   3. B's replay watched with the same ghost (the live credit is kept as the replays are): in every frame the ghost
//      stands where the engine (C) says, shown only in the same part of the game; a line at each of B's marks; the
//      board's frames B's. Pictures, wide and upright, with the ghost and the line: it is painted only in its box and
//      never over a thing drawn on the ground. In every frame it is shown, never over a bullet the bullets' finder
//      (bullets.h) says the picture shows, after a frame of slowdown too.
//   4. The live credit's replay has its track beside it, the start of A's; the replays page saves it as a ghost
//      ("Save as a ghost"); "My best run" races it.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app.h"
#include "bullets.h"
#include "ink_log.h"
#include "machine_engine.h"
#include "replay.h"
#include "romset.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;
using Btn = ibara::Button;

// Each phase is a start's own number, the same in no other group (the museum screen's are 80 to 83, the rank
// screen's 84 to 86, the bullets screen's 87, the paths' and the log's 90 to 92, practice's 93 to 95, the replay
// screen's 96 to 98, the challenges' 99 to 101).
constexpr int kPhaseIbara = 104, kPhaseBlk = 105, kPhasePink = 106;
constexpr uint64_t kCoinAfter = 10;        // A's coin, board frames after the board's hold behind the menus
constexpr uint64_t kCoinLater = 23;        // B's, after A's
constexpr uint64_t kContinuesAfter = 200;  // a coin and Start every 180 frames from this long after the coin
constexpr uint64_t kGiveUp = 15000;        // frames after the coin: a credit's first boss comes well before
constexpr uint64_t kTrackPast = 2400;      // A's track goes on this far past its own first boss's coming
constexpr uint64_t kReplayPast = 900;      // B's replay, past its own
constexpr uint64_t kLiveShown = 600;       // frames of the live credit with the ghost shown, compared
constexpr uint64_t kLiveGiveUp = 6000;     // frames after the coin
constexpr uint64_t kAfterBoss = 90;        // B watched on past its first boss's coming
constexpr uint64_t kShotGiveUp = 600;      // frames a wanted picture waits for the ghost to be shown
constexpr uint64_t kRamEvery = 30;         // work RAM's CRC compared every this many frames
constexpr int kFramesPerLoop = 24;
constexpr int kSettle = 48;
constexpr int kNearPixels = 2;      // a banking ship's box against the straight shape's: their centres this close
constexpr int kApartPixels = 28;    // the wide picture: the ghost this far from the ship, to be seen beside it
constexpr int kLeastPainted = 60;   // pixels of the ghost a picture must show
constexpr float kLineSettled = 0.4f;  // seconds the line has stood before its picture (it fades in)
constexpr size_t kMostNoted = 4;
constexpr uint64_t kJobGiveUpNs = 90'000'000'000ull;  // a track made from the live credit's replay, at most
const ibara::RtcTime kClock = {2026, 12, 18, 6, 12, 0, 0};
const char *const kFriendFile = "friend-run.ghost";

struct Game {
  const char *id, *step;
  int phase;
  const char *art;  // the folder whose art it copies ("": the group base's)
};
constexpr Game kGames[] = {{"ibara", "ibara", kPhaseIbara, ""},
                           {"ibarablk", "blk", kPhaseBlk, "selftest-blk"},
                           {"pinkswts", "pink", kPhasePink, "selftest-pink"}};

// The presses: the achievements' credit's from the coin, and a coin and Start every 180 frames (a game over continued).
bool held(Btn b, uint64_t f, uint64_t coin) {
  if (f < coin) return false;
  bool down = ach_play_held(b, f - coin);
  if (f >= coin + kContinuesAfter && b == Btn::coin1) down = down || (f % 180 >= 51 && f % 180 < 55);
  if (f >= coin + kContinuesAfter && b == Btn::start1) down = down || (f % 180 >= 57 && f % 180 < 59);
  return down;
}
constexpr Btn kUsed[] = {Btn::coin1, Btn::start1, Btn::p1_b1, Btn::p1_b2, Btn::p1_up, Btn::p1_down, Btn::p1_left, Btn::p1_right};

// Wrong frames, named up to kMostNoted, counted beyond.
struct Faults {
  size_t count = 0;
  std::string text;
  void add(const std::string &what) {
    if (count++ < kMostNoted) text += (text.empty() ? "" : "; ") + what;
  }
  std::string said(const std::string &of) const {
    if (!count) return {};
    return of + " WRONG in " + std::to_string(count) + " frames: " + text + (count > kMostNoted ? "; ..." : "");
  }
};

// A board's run on a worker thread.
struct Run {
  std::vector<uint32_t> pic;  // the picture's CRC after board frame f, at f
  std::vector<uint32_t> ram;  // work RAM's after frame f, at f / kRamEvery (f a multiple of it)
  uint64_t boss_at = 0;       // the board frame its first boss came in (its track's mark)
  std::string problem;
  double seconds = 0;
};

// What the engine says of B against A's track, after each of B's frames.
struct Expect {
  std::vector<GhostNow> now;  // at f
  std::vector<GhostSplit> splits;
  std::vector<uint64_t> split_at;  // the board frame of each
  uint64_t pic_wrong = 0;          // frames B's replay played back with another picture than B's run
  std::string problem;
};

// What the program showed after one of B's frames.
struct Shown {
  bool known = false, shown = false;
  GhostNow now;
  SDL_Rect box{};
};

// A line said at a mark, as the program set it.
struct Said {
  uint64_t frame = 0;
  GhostSplit split;
  std::string title, detail;
};

// A picture with the ghost in it.
struct Shot {
  bool want = false, taken = false, ok = false;
  uint64_t wanted_at = 0;
  std::string files, note;
};

struct Probe {
  const Game *game = nullptr;
  std::string id;
  std::filesystem::path scratch;  // files of the threads' and the drops'
  std::filesystem::path track_file, damaged_file, friend_file, replay_b;
  uint64_t coin_a = 0, coin_b = 0;
  ibara::Roms roms_c;
  std::future<void> ab, c;
  Run a, b;
  std::shared_ptr<GhostTrack> track;
  Expect expect;
  // 1. The file.
  bool file_ok = false;
  std::string file_note, file_shots;
  // 2. The live credit.
  bool driving = false, live_done = false, live_coin_right = true;
  uint64_t live_frames = 0, shown = 0, exact = 0, pixel = 0, near = 0, undrawn = 0;
  Faults lies, plain, live_pic, live_ram, layout_moved;
  bool layout_known = false;
  std::array<SDL_FRect, 11> layout{};
  uint64_t line_frames = 0;
  uint64_t live_pic_checked = 0, live_ram_checked = 0;
  // 3. B watched.
  bool watching = false, b_done = false;
  uint64_t b_frames = 0, boss_at = 0;
  std::vector<Shown> seen;
  std::vector<Said> said;
  size_t splits_seen = 0;
  Faults b_pic, b_ram;
  uint64_t b_pic_checked = 0, b_ram_checked = 0;
  Shot beside, line;
  // The bullets: a finder of the enemies' bullets (bullets.h, the bullets screen's) beside B's replay, its draws logged
  // (it reads), and in each frame the ghost is shown, its paint against the bullets the picture shows.
  std::optional<BulletFinder> finder;
  uint64_t bullet_frames = 0, bullet_no_list = 0, bullet_few = 0, bullet_near = 0, bullet_pixels = 0;
  bool ran_before = true, few_before = false;  // the frame before's list: ran, and only a few draws
  Faults bullet_over;
  // 4. Kept.
  bool kept_ok = false;
  std::string kept_note, kept_shot;
};
Probe g;

bool same_now(const GhostNow &a, const GhostNow &b) {
  return a.relation == b.relation && a.frame == b.frame && a.ship == b.ship && a.x == b.x && a.y == b.y &&
         a.on_screen == b.on_screen && a.bombing == b.bombing;
}
bool same_split(const GhostSplit &a, const GhostSplit &b) {
  return a.mark == b.mark && a.ghost_has == b.ghost_has && (!a.ghost_has || a.ghost == b.ghost) &&
         a.score_difference == b.score_difference && a.timed == b.timed && a.frames_difference == b.frames_difference;
}
const char *relation_name(GhostNow::Relation r) {
  switch (r) {
    case GhostNow::Relation::kTogether: return "together";
    case GhostNow::Relation::kAhead: return "ahead";
    case GhostNow::Relation::kOver: return "over";
    default: return "waiting";
  }
}
std::string rect_text(const SDL_Rect &r) {
  return std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.w) + "x" + std::to_string(r.h);
}
std::string now_text(const GhostNow &n) {
  return std::string(relation_name(n.relation)) + " frame " + std::to_string(n.frame) + " at " + std::to_string(n.x) +
         "," + std::to_string(n.y);
}

bool read_roms(const GameDesc *game, const std::filesystem::path &set, ibara::Roms &roms, std::string &problem) {
  RomSetResult r = read_rom_set(set, game);
  if (!r.problems.empty()) {
    problem = "its set could not be read: " + describe(r.problems);
    return false;
  }
  const ibara::Game *mg = ibara::find_game(game->mame_set);
  if (!mg) {
    problem = "the machine does not know it";
    return false;
  }
  try {
    roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]), std::move(r.files.data[2]),
                                   r.files.data[3], *mg);
  } catch (const ibara::RomError &e) {
    problem = e.what();
    return false;
  }
  return true;
}

std::string read_file(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return in ? std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) : std::string();
}

double since(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

// A or B: the presses from `coin` on a board of its own, to `past` frames after its first boss's coming. A (`track`)
// keeps its track and writes it; B (`replay`) writes its replay.
void play(ibara::Roms roms, uint64_t coin, uint64_t past, Run &out, std::shared_ptr<GhostTrack> *track,
          const std::filesystem::path &file, bool replay) {
  const auto t0 = std::chrono::steady_clock::now();
  ibara::Machine m(std::move(roms), kClock);
  m.set_cpu_timing(ibara::Machine::CpuTiming::cache);
  ibara::recomp::use_recompiler(m);
  Replay rec;
  rec.begin(g.id, kClock, m.eeprom());
  rec.cpu_timing = m.cpu_timing();
  GhostRecorder r;
  r.reset(g.id, track != nullptr);
  out.pic.assign(1, 0);
  out.ram.assign(1, 0);
  uint64_t end = coin + kGiveUp;
  while (m.frame() < end) {
    const uint64_t f = m.frame() + 1;
    for (const Btn b : kUsed) m.set_button(b, held(b, f, coin));
    rec.note(m);
    m.run_frame();
    r.frame(m);
    out.pic.push_back(m.picture_crc());
    if (m.frame() % kRamEvery == 0) out.ram.push_back(m.ram_crc());
    if (!out.boss_at)
      for (const GhostMark &k : r.marks())
        if (k.kind == GhostMarkKind::kBossComes) {
          out.boss_at = m.frame();
          end = std::min(end, m.frame() + past);
          break;
        }
  }
  if (!out.boss_at) out.problem = "no boss came in " + std::to_string(kGiveUp) + " frames after the coin";
  if (track) {
    GhostTrack t = r.finish();
    t.replay_frames = m.frame();
    t.replay_ram = m.ram_crc();
    t.replay_picture = m.picture_crc();
    if (std::string e = save_ghost(file, t); !e.empty()) out.problem = "A's track could not be written: " + e;
    *track = std::make_shared<GhostTrack>(std::move(t));
  }
  if (replay) {
    rec.recorded = "2026-12-18T06:12:00";
    rec.end_ram = m.ram_crc();
    rec.end_picture = m.picture_crc();
    std::ofstream(file, std::ios::binary) << replay_text(rec, false);
  }
  out.seconds = since(t0);
}

// C: B's replay played again, followed against A's track.
void follow(ibara::Roms roms) {
  Expect &x = g.expect;
  Replay r;
  if (std::string e = load_replay(g.replay_b, r); !e.empty()) {
    x.problem = "B's replay could not be read back: " + e;
    return;
  }
  ibara::Machine m(std::move(roms), r.clock);
  m.set_cpu_timing(r.cpu_timing);
  ibara::recomp::use_recompiler(m);
  m.set_eeprom(r.eeprom);
  ReplayPlayer player(r);
  GhostFollower f;
  f.reset(g.id, g.track);
  x.now.assign(1, GhostNow{});
  while (m.frame() < player.frames()) {
    player.apply(m);
    m.run_frame();
    f.frame(m);
    x.now.push_back(f.now());
    if (m.frame() < g.b.pic.size() && m.picture_crc() != g.b.pic[m.frame()]) ++x.pic_wrong;
    while (x.splits.size() < f.splits().size()) {
      x.splits.push_back(f.splits()[x.splits.size()]);
      x.split_at.push_back(m.frame());
    }
  }
}

// The start's options for the game, its set found; else why not.
bool options_for(const Game &e, const Options &options, Options &o, std::filesystem::path &set, std::string &why) {
  std::error_code ec;
  o = options;
  if (std::string(e.id) == "ibara") {
    if (!options.game) {
      why = "skipped: no ROM set given";
      return false;
    }
    set = *options.game;
    return true;
  }
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  const std::filesystem::path zip =
      roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(e.id)->mame_set) + ".zip") : std::filesystem::path();
  if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
    why = zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                      : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms;
    return false;
  }
  o.game.reset();
  o.play = e.id;
  o.roms = {{e.id, zip}};
  set = zip;
  return true;
}

// A data folder of its own, the guide done, with the art of the group before it.
std::filesystem::path fresh_data(const Options &options, const std::filesystem::path &first, const Game &e) {
  std::error_code ec;
  const std::filesystem::path d = options.data / (std::string("selftest-ghost-screen-") + e.id);
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(game_dir(d, e.id) / "cache", ec);
  const std::filesystem::path art = game_dir(*e.art ? options.data / e.art : first, e.id) / "cache";
  if (std::filesystem::is_directory(art, ec))
    for (const auto &f : std::filesystem::directory_iterator(art, ec))
      std::filesystem::copy_file(f.path(), game_dir(d, e.id) / "cache" / f.path().filename(), ec);
  Settings set;
  set.first_run_done = true;
  save_settings(d, set);
  return d;
}

const std::vector<std::string> kSteps = {"file", "own", "other", "same", "pictures", "bullets", "kept"};

void ghost_screen_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase) {
  const Game *pe = nullptr;
  for (const Game &e : kGames)
    if (e.phase == phase) pe = &e;
  if (!pe) return;
  const Game &e = *pe;
  auto name = [&](const std::string &s) { return "ghost-screen-" + s + "-" + e.step; };
  Options o;
  std::filesystem::path set;
  std::string why;
  if (!options_for(e, options, o, set, why)) {
    for (const std::string &s : kSteps) log.steps.push_back({name(s), true, "", why});
    return;
  }
  g = Probe{};
  g.game = &e;
  g.id = e.id;
  const GameDesc *desc = game_by_id(e.id);
  g.coin_a = static_cast<uint64_t>(desc->coin_ready_frame) + 60 + kCoinAfter;  // App::boot_hold_frame + kCoinAfter
  g.coin_b = g.coin_a + kCoinLater;
  g.scratch = options.data / (std::string("selftest-ghost-screen-work-") + e.id);
  std::error_code ec;
  std::filesystem::remove_all(g.scratch, ec);
  std::filesystem::create_directories(g.scratch, ec);
  g.track_file = g.scratch / "a-track.ghost";
  g.friend_file = g.scratch / kFriendFile;
  g.damaged_file = g.scratch / "damaged.ghost";
  g.replay_b = g.scratch / (std::string(e.id) + "-b.toml");
  // The threads: A and B side by side, then C.
  ibara::Roms roms;
  std::string problem;
  if (!read_roms(desc, set, roms, problem)) {
    for (const std::string &s : kSteps) log.steps.push_back({name(s), false, "", std::string(desc->title_en) + ": " + problem});
    return;
  }
  g.roms_c = roms;
  ibara::Roms roms_b = roms;
  g.ab = std::async(std::launch::async, [roms_a = std::move(roms), roms_b = std::move(roms_b)]() mutable {
    auto fb = std::async(std::launch::async, [rb = std::move(roms_b)]() mutable {
      play(std::move(rb), g.coin_b, kReplayPast, g.b, nullptr, g.replay_b, true);
    });
    play(std::move(roms_a), g.coin_a, kTrackPast, g.a, &g.track, g.track_file, false);
    fb.get();
    if (g.a.problem.empty() && g.b.problem.empty())
      g.c = std::async(std::launch::async, [] { follow(std::move(g.roms_c)); });
  });
  const size_t before = log.steps.size();
  {
    Options run = o;
    run.selftest_phase = phase;
    run.log = &log;
    run.data = fresh_data(options, first, e);
    App app(std::move(run));
    app.run();
  }
  if (g.ab.valid()) g.ab.wait();
  if (g.c.valid()) g.c.wait();
  for (const std::string &s : kSteps) {
    bool seen = false;
    for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == name(s);
    if (!seen) log.steps.push_back({name(s), false, "", "its start ended before this step"});
  }
  g = Probe{};
}

}  // namespace

void App::ghost_screen_inputs() {
  if (!g.game || g.game->phase != opt_.selftest_phase || !machine_ || !g.driving || mode_ != Mode::kGame || player_) return;
  const uint64_t f = machine_->frame() + 1;
  for (const Btn b : kUsed) input_.press(b, held(b, f, g.coin_a));
}

void App::ghost_screen_after_frame() {
  if (!g.game || g.game->phase != opt_.selftest_phase || !machine_ || mode_ != Mode::kGame) return;
  const uint64_t f = machine_->frame();
  const GhostView::Plan p = ghost_view_.plan(0);
  // 2. The live credit: A again, against A's own track.
  if (g.driving && !player_ && !g.live_done) {
    ++g.live_frames;
    if (f < g.a.pic.size()) {
      ++g.live_pic_checked;
      if (machine_->picture_crc() != g.a.pic[f]) g.live_pic.add("frame " + std::to_string(f));
      if (f % kRamEvery == 0 && f / kRamEvery < g.a.ram.size()) {
        ++g.live_ram_checked;
        if (machine_->ram_crc() != g.a.ram[f / kRamEvery]) g.live_ram.add("frame " + std::to_string(f));
      }
    }
    if (!earns(rec_) || rec_.casual) g.plain.add("frame " + std::to_string(f));
    {
      // The gadgets of an upright screen, planned as this frame's picture would (the marks' strip kept or not): the
      // same in every frame of the credit, the lines at its stage's start and boss's coming included.
      gadgets_.set_marks(marks_shown());
      const auto boxes = gadgets_.plan(settings_, 1080, 1920).boxes();
      if (!g.layout_known) {
        g.layout = boxes;
        g.layout_known = true;
      } else {
        bool same = boxes.size() == g.layout.size();
        for (size_t i = 0; same && i < boxes.size(); ++i)
          same = boxes[i].x == g.layout[i].x && boxes[i].y == g.layout[i].y && boxes[i].w == g.layout[i].w &&
                 boxes[i].h == g.layout[i].h;
        if (!same) g.layout_moved.add("frame " + std::to_string(f) + (ghost_line_shown() ? " (a line shown)" : ""));
      }
      if (ghost_line_shown()) ++g.line_frames;
    }
    if (p.shown) {
      ++g.shown;
      const SDL_Rect s = ghost_view_.present_box();
      if (s.w <= 0) {
        ++g.undrawn;  // the ship not drawn there (flashing as it comes back)
      } else if (s.x == p.box.x && s.y == p.box.y && s.w == p.box.w && s.h == p.box.h) {
        ++g.exact;
      } else if (s.w == p.box.w && s.h == p.box.h && std::abs(s.x - p.box.x) <= 1 && std::abs(s.y - p.box.y) <= 1) {
        ++g.pixel;  // the track keeps whole pixels; the game draws from its place's fraction (findings.md)
      } else if ((s.w != p.box.w || s.h != p.box.h) &&
                 std::abs((s.x + s.w / 2) - (p.box.x + p.box.w / 2)) <= kNearPixels &&
                 std::abs((s.y + s.h / 2) - (p.box.y + p.box.h / 2)) <= kNearPixels) {
        ++g.near;  // banking: the ship's picture is narrower than the straight shape, about the same place
      } else {
        g.lies.add("frame " + std::to_string(f) + ": the ghost at " + rect_text(p.box) + ", the ship drawn at " + rect_text(s));
      }
    }
    if (g.shown >= kLiveShown || f >= g.coin_a + kLiveGiveUp) g.live_done = true;
    return;
  }
  // 3. B watched against A's track.
  if (g.watching && player_ && !g.b_done) {
    ++g.b_frames;
    if (f < g.b.pic.size()) {
      ++g.b_pic_checked;
      if (machine_->picture_crc() != g.b.pic[f]) g.b_pic.add("frame " + std::to_string(f));
      if (f % kRamEvery == 0 && f / kRamEvery < g.b.ram.size()) {
        ++g.b_ram_checked;
        if (machine_->ram_crc() != g.b.ram[f / kRamEvery]) g.b_ram.add("frame " + std::to_string(f));
      }
    }
    if (g.seen.size() <= f) g.seen.resize(f + 1);
    g.seen[f] = {true, p.shown, p.now, p.box};
    // The bullets: the ghost painted as the picture after this frame has it, against the bullets the finder says that
    // picture shows (by work RAM's pool and the buffer the board scrolls to; not by the ghost's own draws), each bullet's
    // opaque pixels. A frame after one in which no list ran (slowdown) or only a few draws did is counted apart.
    if (g.finder) {
      g.finder->end_frame(*machine_);
      if (p.shown && ghost_view_.has_shape()) {
        constexpr int SW = ibara::Machine::kScreenWidth, SH = ibara::Machine::kScreenHeight;
        const std::vector<uint32_t> &board = machine_->screen();
        std::vector<uint32_t> before(static_cast<size_t>(kGameWidth) * kGameHeight), painted;
        for (int y = 0; y < kGameHeight; ++y)
          for (int x = 0; x < kGameWidth; ++x)
            before[static_cast<size_t>(y) * kGameWidth + x] = board[static_cast<size_t>(x) * SW + (SW - 1 - y)];
        painted = before;
        const std::vector<uint32_t> &vram = machine_->video_ram();
        ghost_view_.paint(painted, vram, 0);
        ++g.bullet_frames;
        // The picture after this frame is the list's of the frame before (ghost_view.h): that one ran none, or a few.
        const bool no_list = !g.ran_before, few = g.ran_before && g.few_before;
        g.bullet_no_list += no_list;
        g.bullet_few += few;
        int over = 0;
        for (const BulletMark &mk : g.finder->shown()) {
          if (!mk.drawn || mk.w <= 0 || mk.h <= 0 || mk.w > 256 || mk.h > 256) continue;
          const SDL_Rect up{mk.y, SW - mk.x - mk.w, mk.h, mk.w};
          if (up.x >= p.box.x + p.box.w || p.box.x >= up.x + up.w || up.y >= p.box.y + p.box.h || p.box.y >= up.y + up.h)
            continue;
          ++g.bullet_near;
          for (int j = 0; j < mk.h; ++j) {
            const int sy = (mk.src_y + (mk.flip_y ? mk.h - 1 - j : j)) & (ibara::Cv1kBlitter::kVramHeight - 1);
            for (int i = 0; i < mk.w; ++i) {
              const int sx = (mk.src_x + (mk.flip_x ? mk.w - 1 - i : i)) & (ibara::Cv1kBlitter::kVramWidth - 1);
              if (!(vram[static_cast<size_t>(sy) * ibara::Cv1kBlitter::kVramWidth + static_cast<size_t>(sx)] & (1u << 29)))
                continue;
              const int bx = mk.x + i, by = mk.y + j;
              if (bx < 0 || by < 0 || bx >= SW || by >= SH) continue;
              const size_t at = static_cast<size_t>(SW - 1 - bx) * kGameWidth + static_cast<size_t>(by);
              ++g.bullet_pixels;
              over += painted[at] != before[at];
            }
          }
        }
        if (over)
          g.bullet_over.add("frame " + std::to_string(f) + ": " + std::to_string(over) + " pixels" +
                            (no_list ? " (the frame before ran no list)" : few ? " (the frame before drew a few)" : ""));
      }
      g.ran_before = g.finder->last().ran;
      g.few_before = g.finder->last().partial;
    } else if (const BulletLayout *layout = bullet_layout(g.id)) {
      g.finder.emplace(*layout);
    }
    if (g.finder) {
      g.finder->begin_frame();
      machine_->set_draw_log(&g.finder->log());  // the next frame's draws, read (it changes nothing)
    }
    const std::vector<GhostSplit> &splits = ghost_follow_.splits();
    for (; g.splits_seen < splits.size(); ++g.splits_seen) {
      const GhostSplit &s = splits[g.splits_seen];
      g.said.push_back({f, s, ghost_line_.title, ghost_line_.detail});
      if (!g.boss_at && s.mark.kind == GhostMarkKind::kBossComes) {
        g.boss_at = f;
        g.line.want = true;
        g.line.wanted_at = f;
      }
    }
    // The wide picture: the ghost shown well apart from B's ship, both on the screen.
    const SDL_Rect s = ghost_view_.present_box();
    if (!g.beside.taken && !g.beside.want && p.shown && s.w > 0 && p.box.x >= 8 && p.box.y >= 40 &&
        p.box.x + p.box.w <= kGameWidth - 8 && p.box.y + p.box.h <= kGameHeight - 24 &&
        (std::abs((s.x + s.w / 2) - (p.box.x + p.box.w / 2)) >= kApartPixels ||
         std::abs((s.y + s.h / 2) - (p.box.y + p.box.h / 2)) >= kApartPixels)) {
      g.beside.want = true;
      g.beside.wanted_at = f;
    }
    // A picture is taken by the next loop, the frames stopped here.
    auto ready = [&](const Shot &x) { return x.want && !x.taken && p.shown; };
    if (ready(g.beside) || ready(g.line)) st_->stop_loop = true;
    if ((g.boss_at && f >= g.boss_at + kAfterBoss && (g.line.taken || f >= g.boss_at + kShotGiveUp)) ||
        f >= g.coin_b + kGiveUp)
      g.b_done = true;
    if (g.b_done && g.finder) machine_->set_draw_log(nullptr);
  }
}

namespace {
struct GhostScreenSteps;
}  // namespace

template <>
void App::group_steps<GhostScreenSteps>() {
  auto &S_ = st_->script;
  const Game &e = *g.game;
  const std::string step_suffix = e.step;
  auto name = [step_suffix](const std::string &s) { return "ghost-screen-" + s + "-" + step_suffix; };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto press = [this, &S_](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
  };
  auto fast = [this](bool on) {
    st_->fast_frames = on ? kFramesPerLoop : 0;
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), on);
  };
  // Rendered with the words measured; the canvas read back and written. Returns the words.
  auto picture = [this](const std::string &file, bool &wrote) {
    render();
    if (screen_.art_pending()) {
      screen_.finish_art(renderer_);
      render();
    }
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    std::vector<InkBox> words = std::move(log.boxes);
    log.boxes.clear();
    log.regions.clear();
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    wrote = read_canvas(rgb, w, h) && write_png(st_->out / file, rgb, w, h);
    present();
    return words;
  };
  // On the screen: the words as given, or in capitals (the game's small face sets them so).
  auto said_words = [](const std::vector<InkBox> &words, const std::string &text) {
    return std::any_of(words.begin(), words.end(), [&](const InkBox &b) { return b.text == text || b.text == upper(text); });
  };

  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(30));
  // The threads' A and B (C goes on behind): A's track is the ghost.
  S_.push_back([this] {
    if (!g.ab.valid() || g.ab.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return false;
    if (!g.a.problem.empty() || !g.b.problem.empty() || !g.track) quit_ = true;
    return true;
  });
  // 1. Settings > Game.
  S_.push_back([this] {
    ui_->push(Page::kSettings);
    return true;
  });
  S_.push_back([this] {
    if (ui_->page() != Page::kSettings) return st_->stage_frames > 120;
    if (ui_->tab() == 3) return true;
    push_key(window_, ui_->tab() > 3 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, true);
    push_key(window_, ui_->tab() > 3 ? SDL_SCANCODE_Q : SDL_SCANCODE_E, false);
    return false;
  });
  S_.push_back([this] {
    ui_->set_selection(Page::kSettings, 2);  // Ghost
    return true;
  });
  auto file = std::make_shared<std::string>();
  // A damaged copy of A's file dropped on the window.
  S_.push_back([this, file] {
    std::string bytes = read_file(g.track_file);
    const GhostProblem as_is = ghost_problem(bytes, g.id);
    if (bytes.size() > 64) bytes[bytes.size() * 2 / 3] = static_cast<char>(bytes[bytes.size() * 2 / 3] ^ 0x5A);
    std::ofstream(g.damaged_file, std::ios::binary) << bytes;
    const GhostProblem damaged = ghost_problem(bytes, g.id);
    *file = path_to_utf8(g.damaged_file);
    if (as_is != GhostProblem::kNone || damaged != GhostProblem::kDamaged)
      g.file_note += "A's file read as problem " + std::to_string(static_cast<int>(as_is)) + ", its damaged copy as " +
                     std::to_string(static_cast<int>(damaged)) + " (NOT none and damaged); ";
    st_->ghost_refused.clear();
    SDL_Event ev{};
    ev.type = SDL_EVENT_DROP_FILE;
    ev.drop.timestamp = SDL_GetTicksNS();
    ev.drop.windowID = SDL_GetWindowID(window_);
    ev.drop.data = file->c_str();
    SDL_PushEvent(&ev);
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const std::string want = format(tr(S::kGhostRefused), {ghost_problem_text(GhostProblem::kDamaged, {}, g.id)});
    bool wrote = false;
    const std::vector<InkBox> words = picture(std::string("ghost-screen-refused-") + g.game->step + ".png", wrote);
    const bool words_ok = st_->ghost_refused == want && said_words(words, want);
    const bool still_off = settings_.ghost == GhostChoice::kOff && !ghost_on();
    g.file_ok = words_ok && still_off && wrote;
    g.file_note += "a damaged copy of A's file dropped on the window: " +
                   (words_ok ? "refused in words on the screen, \"" + want + "\""
                             : "NOT refused in the words wanted (\"" + want + "\"; said \"" + st_->ghost_refused + "\")") +
                   (still_off ? ", the ghost still off" : ", the ghost NOT left off") + "; ";
    g.file_shots = std::string("ghost-screen-refused-") + g.game->step + ".png";
    // A's file, as a friend's, chosen on the Ghost row: its picker answered.
    std::error_code ec;
    std::filesystem::copy_file(g.track_file, g.friend_file, std::filesystem::copy_options::overwrite_existing, ec);
    st_->planted_pick = g.friend_file;
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    bool wrote = false;
    const std::string file_name = std::string("ghost-screen-settings-") + g.game->step + ".png";
    const std::vector<InkBox> words = picture(file_name, wrote);
    std::string warning;
    const Settings disk = load_settings(opt_.data, warning);
    const auto named = disk.ghost_name.find(g.id);
    const std::string row = ui_->row_value(S::kGhost);
    const bool taken = ghost_on() && ghost_track_ && ghost_track_->same(*g.track) && settings_.ghost == GhostChoice::kFile &&
                       disk.ghost == GhostChoice::kFile && named != disk.ghost_name.end() && named->second == kFriendFile &&
                       row == kFriendFile && st_->ghost_refused.empty() &&
                       said_words(words, format(tr(S::kGhostSet), {kFriendFile}));
    g.file_ok = g.file_ok && taken && wrote;
    g.file_note += std::string("A's file chosen on Settings > Game > Ghost: ") +
                   (taken ? "taken, the row says \"" + row + "\", settings.toml holds it, and the screen says \"" +
                                format(tr(S::kGhostSet), {kFriendFile}) + "\""
                          : "NOT taken as it should be (the row says \"" + row + "\", settings.toml " +
                                (disk.ghost == GhostChoice::kFile ? "file" : "not file") + ")");
    g.file_shots += ", " + file_name;
    st_->log->steps.push_back({name("file"), g.file_ok, file_name, g.file_note + ". Pictures: " + g.file_shots});
    return true;
  });
  // 2. Play: the live credit.
  S_.push_back([this] {
    ui_->open(Page::kTitle);
    ui_->set_selection(Page::kTitle, 0);
    return true;
  });
  S_.push_back(wait(8));
  // Behind the title the board runs on to its hold (slower on a busy machine): Play once it is there.
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  press(SDL_SCANCODE_RETURN);
  S_.push_back([this, fast] {
    if (mode_ != Mode::kGame) return st_->stage_frames > 600 ? (quit_ = true) : false;
    g.live_coin_right = machine_->frame() == boot_hold_frame();
    g.driving = true;
    fast(true);
    return true;
  });
  S_.push_back([] { return g.live_done; });
  S_.push_back([=, this] {
    fast(false);
    g.driving = false;
    char head[400];
    std::snprintf(head, sizeof head,
                  "a live credit with A's presses from frame %llu, A's own track its ghost: %llu frames, the ghost "
                  "shown in %llu, its box the ship's as drawn in %llu, a pixel from it (the track's whole pixels "
                  "against the game's fractions) in %llu, about the ship's place (the ship banking) in %llu, the ship "
                  "not drawn in %llu",
                  static_cast<unsigned long long>(g.coin_a), static_cast<unsigned long long>(g.live_frames),
                  static_cast<unsigned long long>(g.shown), static_cast<unsigned long long>(g.exact),
                  static_cast<unsigned long long>(g.pixel), static_cast<unsigned long long>(g.near),
                  static_cast<unsigned long long>(g.undrawn));
    std::string note = head;
    // On the ship as drawn, to the pixel or a pixel from it, in most frames (banking and flashing the rest), and
    // never further: the track keeps whole pixels, so a pixel is all a ghost of the very same run may stray.
    const bool on_ship = (g.exact + g.pixel) * 2 >= g.shown;
    const bool still = g.line_frames > 0 && !g.layout_moved.count;
    const bool ok = g.live_coin_right && g.shown >= kLiveShown && !g.lies.count && on_ship && !g.plain.count && still;
    note += g.layout_moved.count ? "; " + g.layout_moved.said("the upright gadgets' places (against the credit's start)")
            : g.line_frames ? "; the upright gadgets planned the same in every frame, " + std::to_string(g.line_frames) +
                                  " of them with a line shown"
                            : "; NO line shown in the credit";
    if (!g.live_coin_right) note += "; Play came at a frame other than the board's hold";
    if (g.shown < kLiveShown) note += "; the ghost shown in too FEW frames";
    if (!on_ship) note += "; the ghost on the ship as drawn in too FEW of them";
    if (g.lies.count) note += "; " + g.lies.said("the ghost on the ship");
    note += g.plain.count ? "; " + g.plain.said("the credit plain") : "; the credit plain (not casual) in every frame";
    st_->log->steps.push_back({name("own"), ok, "", note});
    return true;
  });
  // 3. B's replay, watched with the same ghost.
  S_.push_back([this, fast] {
    if (!watch_replay(g.replay_b)) {
      quit_ = true;
      return true;
    }
    g.watching = true;
    fast(true);
    return true;
  });
  // Each loop: the pictures asked for, then on to B's end.
  S_.push_back([=, this] {
    auto take = [&](Shot &x, bool upright_too, const std::string &base) {
      const GhostView::Plan p = ghost_view_.plan(0);
      if (!p.shown) return;
      if (upright_too) {
        // Gone (or never come): no picture of it; the frames run on to kShotGiveUp and the step says so. Never stopped
        // here for a line that is not there: the frames would stand still for good.
        if (!ghost_line_shown()) return;
        const uint64_t now = SDL_GetTicksNS();
        const auto settled_ns = static_cast<uint64_t>(kLineSettled * 1e9f);
        if (now - ghost_line_.at_ns < settled_ns) {
          st_->stop_loop = true;  // the line settles first
          return;
        }
        // The line goes by the wall clock and the frames come slower on a busy machine: while its picture waits for
        // the ghost to be seen, the line is held as it stands once settled (its words are the engine's, unchanged).
        ghost_line_.at_ns = std::max(ghost_line_.at_ns, now - 2 * settled_ns);
      }
      // Painted only in its box, never over a thing drawn on the ground, in the copy shown (the board's own unchanged).
      // Two covers. `cover`: what the paint's own rule hides it under (every draw not ground). `after`: every draw the
      // board made after the present's own ship, whatever that rule says (findings.md, "The order of the draws":
      // the enemies' bullets, the shots and the score come after the ship in all three games), so a wrong ground
      // rule that let the ghost over a bullet shows here.
      int changed = 0, outside = 0, over = 0, over_after = 0;
      const std::vector<ScreenDraw> &draws = ghost_view_.shown_draws(0);
      const std::vector<uint32_t> &vram = machine_->video_ram();
      std::vector<uint8_t> cover(static_cast<size_t>(kGameWidth) * kGameHeight, 0);
      std::vector<uint8_t> after(cover.size(), 0);
      const GhostLook *look = ghost_look(g.id);
      size_t ship_at = draws.size();
      for (size_t i = 0; look && i < draws.size(); ++i) {
        const ScreenDraw &d = draws[i];
        if (!d.blended && d.src_x >= look->x0 && d.src_x < look->x1 && d.src_y >= look->y0 && d.src_y < look->y1) ship_at = i;
      }
      size_t drawn_after = 0;
      for (size_t i = 0; i < draws.size(); ++i) {
        const bool hides = !ghost_view_.ground(draws, i), later = ship_at < draws.size() && i > ship_at;
        if (!hides && !later) continue;
        drawn_after += later;
        const ScreenDraw &d = draws[i];
        for (int py = 0; py < d.h; ++py)
          for (int px = 0; px < d.w; ++px) {
            const int bx = d.x + px, by = d.y + py;  // the board's way round
            if (bx < 0 || by < 0 || bx >= ibara::Machine::kScreenWidth || by >= ibara::Machine::kScreenHeight) continue;
            const int sx = d.flip_x ? d.src_x + d.w - 1 - px : d.src_x + px;
            const int sy = d.flip_y ? d.src_y + d.h - 1 - py : d.src_y + py;
            if (d.transparent &&
                !(vram[static_cast<size_t>(sy) * ibara::Cv1kBlitter::kVramWidth + static_cast<size_t>(sx)] & (1u << 29)))
              continue;
            const size_t at = static_cast<size_t>(ibara::Machine::kScreenWidth - 1 - bx) * kGameWidth + static_cast<size_t>(by);
            if (hides) cover[at] = 1;
            if (later) after[at] = 1;
          }
      }
      for (int y = 0; y < kGameHeight; ++y)
        for (int xx = 0; xx < kGameWidth; ++xx) {
          const size_t i = static_cast<size_t>(y) * kGameWidth + static_cast<size_t>(xx);
          if (!ghost_painted_ || ghost_picture_[i] == (picture_marked_ ? upright_marked_ : upright_)[i]) continue;
          ++changed;
          if (xx < p.box.x || y < p.box.y || xx >= p.box.x + p.box.w || y >= p.box.y + p.box.h) ++outside;
          if (cover[i]) ++over;
          if (after[i]) ++over_after;
        }
      // Too little of it to be seen (under the things on the ground): a later frame, while there is time.
      int opaque = 0;
      for (const uint32_t c : ghost_view_.shape().px) opaque += c != 0;
      const bool seen = changed >= kLeastPainted && changed * 10 >= opaque * 7;
      if ((!seen || ship_at >= draws.size()) && machine_->frame() < x.wanted_at + kShotGiveUp) {
        if (!upright_too) x.want = false;  // the wide one looks again for a frame where it stands apart
        return;
      }
      x.taken = true;
      std::string files;
      bool wrote_all = true;
      std::vector<InkBox> words;
      for (const bool tall : upright_too ? std::vector<bool>{false, true} : std::vector<bool>{false}) {
        test_canvas_ = tall ? SDL_Point{1080, 1920} : SDL_Point{1920, 1080};
        const std::string f = base + (tall ? "-upright" : "-wide") + ".png";
        bool wrote = false;
        std::vector<InkBox> w = picture(f, wrote);
        words.insert(words.end(), w.begin(), w.end());
        wrote_all = wrote_all && wrote;
        files += (files.empty() ? "" : ", ") + f;
      }
      test_canvas_ = {1920, 1080};
      const bool line_ok = !upright_too || (said_words(words, ghost_line_.title) && said_words(words, ghost_line_.detail));
      const bool ship_seen = ship_at < draws.size();
      x.ok = wrote_all && changed >= kLeastPainted && changed <= ghost_painted_ && !outside && !over && !over_after &&
             ship_seen && line_ok;
      x.files = files;
      x.note = std::to_string(changed) + " pixels of the ghost painted at " + rect_text(p.box) + " (frame " +
               std::to_string(machine_->frame()) + ", the ship at " + rect_text(ghost_view_.present_box()) + ")" +
               (outside ? ", " + std::to_string(outside) + " of them OUTSIDE its box" : ", all inside its box") +
               (over ? ", " + std::to_string(over) + " OVER a thing drawn on the ground" : ", none over a thing drawn on the ground") +
               (!ship_seen ? ", the ship's own draw NOT found"
                : over_after ? ", " + std::to_string(over_after) + " OVER the " + std::to_string(drawn_after) +
                                   " draws made after the ship (bullets, shots, the score)"
                             : ", none over the " + std::to_string(drawn_after) +
                                   " draws made after the ship (bullets, shots, the score)") +
               (upright_too ? (line_ok ? ", the line \"" + ghost_line_.title + "  " + ghost_line_.detail + "\" on the screen"
                                       : ", the line NOT on the screen")
                            : "") +
               (wrote_all ? "" : ", a picture NOT written");
    };
    if (g.beside.want && !g.beside.taken) take(g.beside, false, std::string("ghost-screen-beside-") + g.game->step);
    if (g.line.want && !g.line.taken) take(g.line, true, std::string("ghost-screen-line-") + g.game->step);
    return g.b_done || replay_done_ || !player_;
  });
  // Its steps, once C has said what the engine says.
  S_.push_back([this] { return !g.c.valid() || g.c.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready; });
  S_.push_back([=, this] {
    fast(false);
    g.watching = false;
    // other: the ghost where the engine says, in every frame watched.
    const Expect &x = g.expect;
    Faults where, shown_wrong;
    size_t compared = 0, shown = 0, together = 0, hidden_apart = 0;
    for (uint64_t f = 3; f < g.seen.size(); ++f) {
      const Shown &s = g.seen[f];
      if (!s.known || f - 2 >= x.now.size()) continue;
      ++compared;
      const GhostNow &want = x.now[f - 2];  // the picture after frame f shows frame f - 2's place (ghost_view.h)
      if (!same_now(s.now, want))
        where.add("frame " + std::to_string(f) + ": " + now_text(s.now) + ", the engine " + now_text(want));
      const bool flying = want.ship.ship == GhostShip::kOn || want.ship.ship == GhostShip::kBack;
      const SDL_Rect box{want.x + ghost_view_.shape_dx(), want.y + ghost_view_.shape_dy(), ghost_view_.shape().w,
                         ghost_view_.shape().h};
      const bool on_picture = box.x < kGameWidth && box.x + box.w > 0 && box.y < kGameHeight && box.y + box.h > 0;
      const bool should = want.relation == GhostNow::Relation::kTogether && flying && on_picture;
      if (s.shown != should)
        shown_wrong.add("frame " + std::to_string(f) + ": " + (s.shown ? "shown" : "not shown") + " " + now_text(want));
      shown += s.shown;
      together += want.relation == GhostNow::Relation::kTogether;
      hidden_apart += want.relation != GhostNow::Relation::kTogether && !s.shown;
    }
    // The lines: at each of B's marks, as the engine has it, in words.
    std::string lines, lines_wrong;
    bool splits_ok = g.said.size() == x.splits.size() && !g.said.empty();
    for (size_t i = 0; i < g.said.size() && i < x.splits.size(); ++i) {
      const Said &s = g.said[i];
      const GhostSplit &k = x.splits[i];
      const bool same = same_split(s.split, k) && s.frame == x.split_at[i];
      // The words it should say.
      const std::string stage = std::to_string(k.mark.stage), boss = std::to_string(k.mark.boss);
      std::string title, detail;
      if (i == 0 && k.mark.kind == GhostMarkKind::kStage && k.timed) {
        title = tr(S::kGhost);
        detail = format(tr(S::kGhostRacingFile), {kFriendFile});
      } else {
        title = k.mark.kind == GhostMarkKind::kStage       ? format(tr(S::kGhostSplitStage), {stage})
                : k.mark.kind == GhostMarkKind::kBossComes ? format(tr(S::kGhostSplitBoss), {stage, boss})
                : format(tr(k.mark.beaten ? S::kGhostSplitBeaten : S::kGhostSplitGone), {stage, boss});
        if (!k.ghost_has) {
          detail = tr(S::kGhostNeverHere);
        } else {
          const int64_t d = k.score_difference;
          const std::string pts =
              format(tr(S::kGhostPoints), {d == 0 ? std::string("\xC2\xB1" "0")
                                                  : std::string(d > 0 ? "+" : "\xE2\x88\x92") + shown_score(d < 0 ? -d : d)});
          char sec[32];
          std::snprintf(sec, sizeof sec, "%.1f",
                        std::max(0.1, static_cast<double>(std::llabs(k.frames_difference)) / App::kFrameRate));
          if (k.timed && k.frames_difference != 0)
            detail = format(tr(k.frames_difference < 0 ? S::kGhostAhead : S::kGhostBehind), {sec}) + "   " + pts;
          else if (k.timed)
            detail = std::string(tr(S::kGhostLevel)) + "   " + pts;
          else
            detail = pts;
        }
      }
      const bool words = s.title == title && s.detail == detail;
      splits_ok = splits_ok && same && words;
      lines += (lines.empty() ? "" : "; ") + std::string("frame ") + std::to_string(s.frame) + " \"" + s.title + " / " +
               s.detail + "\"";
      if (!same) lines_wrong += "; the mark at frame " + std::to_string(s.frame) + " is NOT the engine's";
      if (!words) lines_wrong += "; the line at frame " + std::to_string(s.frame) + " should say \"" + title + " / " + detail + "\"";
    }
    if (g.said.size() != x.splits.size())
      lines_wrong += "; " + std::to_string(g.said.size()) + " lines for the engine's " + std::to_string(x.splits.size()) + " marks";
    const bool boss_line = std::any_of(g.said.begin(), g.said.end(), [](const Said &s) {
      return s.split.mark.kind == GhostMarkKind::kBossComes;
    });
    {
      char head[400];
      std::snprintf(head, sizeof head,
                    "B's replay watched to its first boss's coming (frame %llu) with A's track as its ghost: %zu frames "
                    "against the engine (C): the ghost together with B in %zu, shown in %zu, not shown in all %zu "
                    "where it is not in the same part of the game; its place and word the engine's in every frame",
                    static_cast<unsigned long long>(g.boss_at), compared, together, shown, hidden_apart);
      std::string note = head;
      if (where.count) note = where.said("the ghost's place") + "; " + note;
      if (shown_wrong.count) note = shown_wrong.said("shown or not") + "; " + note;
      note += ". Lines: " + lines + lines_wrong;
      const bool ok = x.problem.empty() && compared > 0 && !where.count && !shown_wrong.count && shown > 0 &&
                      hidden_apart > 0 && splits_ok && boss_line && g.boss_at;
      if (!x.problem.empty()) note = x.problem + "; " + note;
      if (!boss_line) note += "; NO line at a boss";
      st_->log->steps.push_back({name("other"), ok, "", note});
    }
    // same: the board's frames with the ghost those without.
    {
      char head[400];
      std::snprintf(head, sizeof head,
                    "the board with the ghost against the same runs without one on boards of their own: the live "
                    "credit's picture in %llu frames and work RAM in %llu, A's; B's replay's picture in %llu and work RAM "
                    "in %llu, B's; B's replay played on the engine's board in %llu frames of another picture",
                    static_cast<unsigned long long>(g.live_pic_checked), static_cast<unsigned long long>(g.live_ram_checked),
                    static_cast<unsigned long long>(g.b_pic_checked), static_cast<unsigned long long>(g.b_ram_checked),
                    static_cast<unsigned long long>(x.pic_wrong));
      std::string note = head;
      const std::pair<const Faults *, const char *> faults[] = {{&g.live_pic, "the live credit's picture"},
                                                                {&g.live_ram, "its work RAM"},
                                                                {&g.b_pic, "B's picture"},
                                                                {&g.b_ram, "B's work RAM"}};
      for (const auto &[f, of] : faults)
        if (f->count) note += "; " + f->said(of);
      const bool ok = g.live_pic_checked >= kLiveShown && g.live_ram_checked > 0 && g.b_pic_checked > 0 &&
                      g.b_ram_checked > 0 && !g.live_pic.count && !g.live_ram.count && !g.b_pic.count && !g.b_ram.count &&
                      x.pic_wrong == 0;
      st_->log->steps.push_back({name("same"), ok, "", note});
    }
    // pictures.
    {
      std::string note = "beside B's ship (wide): " + (g.beside.taken ? g.beside.note : std::string("NOT taken")) +
                         "; at B's first boss's line (wide and upright): " +
                         (g.line.taken ? g.line.note : std::string("NOT taken"));
      const bool ok = g.beside.taken && g.beside.ok && g.line.taken && g.line.ok;
      st_->log->steps.push_back({name("pictures"), ok, g.line.taken ? g.line.files.substr(g.line.files.rfind(' ') + 1) : "",
                                 note + ". Pictures: " + g.beside.files + (g.beside.files.empty() ? "" : ", ") + g.line.files});
    }
    // bullets: never over one, in any frame of B's the ghost was shown in, slowdown's included.
    {
      char head[400];
      std::snprintf(head, sizeof head,
                    "B's replay, the ghost painted in each of %llu frames it was shown in against the enemies' bullets "
                    "the picture shows (bullets.h's finder, by work RAM and the buffer shown): %llu bullets in its box, "
                    "%llu of their opaque pixels; %llu of the frames after one in which the game ran no list (slowdown: "
                    "the picture before shown again), %llu after one that drew only a few draws",
                    static_cast<unsigned long long>(g.bullet_frames), static_cast<unsigned long long>(g.bullet_near),
                    static_cast<unsigned long long>(g.bullet_pixels), static_cast<unsigned long long>(g.bullet_no_list),
                    static_cast<unsigned long long>(g.bullet_few));
      std::string note = head;
      note += g.bullet_over.count ? "; " + g.bullet_over.said("the ghost over a bullet") : "; the ghost over none of them";
      if (!g.finder) note += "; NO bullet finder for this game";
      const bool ok = g.finder && g.bullet_frames >= kLiveShown && g.bullet_near > 0 && !g.bullet_over.count;
      st_->log->steps.push_back({name("bullets"), ok, "", note});
    }
    stop_replay();
    refresh_replays();
    return true;
  });
  // 4. Kept: the live credit's replay and the track beside it; Save as a ghost; My best run.
  S_.push_back(wait(kSettle));
  auto saved_to = std::make_shared<std::filesystem::path>();
  struct Later {
    bool ok = false, making = false, saved_after = false;
    std::string note, shot, bytes;
    std::filesystem::path replay;
    int picks = 0, told = 0;
    uint64_t since = 0;
  };
  auto later = std::make_shared<Later>();
  // A note on the replays page: on the keys' line, clear of every other word (the panel's foot note above all),
  // whole (in two or three lines where one is too long for the lane the keys leave).
  auto note_clear = [](const std::vector<InkBox> &ws, const std::string &toast, std::string &said) {
    const InkBox *key = nullptr;
    for (const InkBox &b : ws)
      if (b.text == tr(S::kMore) || b.text == upper(tr(S::kMore))) key = &b;
    // Its lines: words of the note (six letters or more, so that no stray short word elsewhere counts) near the keys'
    // line; any of them drawn elsewhere makes the joined lines fall short of the note.
    std::vector<const InkBox *> mine;
    if (key)
      for (const InkBox &b : ws) {
        const float cy = b.ink.y + b.ink.h / 2;
        if (b.text.size() >= 6 && toast.find(b.text) != std::string::npos && cy > key->ink.y - 60 &&
            cy < key->ink.y + key->ink.h + 60)
          mine.push_back(&b);
      }
    std::string joined;
    for (const InkBox *b : mine) joined += (joined.empty() ? "" : " ") + b->text;
    if (!key || mine.empty() || joined.size() + 2 < toast.size()) {
      said = "NOT drawn whole";
      return false;
    }
    int over = 0;
    bool on_line = true;
    for (const InkBox *b : mine) {
      const float cy = b->ink.y + b->ink.h / 2;
      on_line = on_line && cy > key->ink.y - 40 && cy < key->ink.y + key->ink.h + 40;
      for (const InkBox &o : ws) {
        if (std::find(mine.begin(), mine.end(), &o) != mine.end()) continue;
        if (b->ink.x < o.ink.x + o.ink.w && o.ink.x < b->ink.x + b->ink.w && b->ink.y < o.ink.y + o.ink.h &&
            o.ink.y < b->ink.y + b->ink.h) {
          ++over;
          said += (said.empty() ? "over \"" : ", \"") + o.text + "\"";
        }
      }
    }
    said = std::to_string(mine.size()) + (mine.size() == 1 ? " line" : " lines") + (on_line ? " on the keys' line" : " OFF the keys' line") +
           (over ? ", " + said : ", over no other word");
    return on_line && !over;
  };
  // The replays page's list, as the player opens it (Tab): Save as a ghost, its second line.
  auto list_shown = std::make_shared<bool>(false);
  auto press_save = [=, this] {
    render();  // the page told of the replays before it is asked for one's list
    ui_->nav(Nav::kAlt, Device::kKeyboard);
    ui_frames_ += 60;
    bool drawn = false;
    *list_shown = said_words(picture(std::string("ghost-screen-replays-list-") + g.game->step + ".png", drawn), tr(S::kSaveAsGhost)) && drawn;
    for (const SDL_Scancode sc : {SDL_SCANCODE_DOWN, SDL_SCANCODE_RETURN}) {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
    }
  };
  S_.push_back([=, this] {
    if (ui_->page() != Page::kReplays) ui_->push(Page::kReplays);
    ui_->set_selection(Page::kReplays, 0);
    *saved_to = g.scratch / "saved-from-replays.ghost";
    st_->planted_pick = *saved_to;
    st_->ghost_saved_to.clear();
    press_save();
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    std::string note;
    bool ok = true;
    // The live credit's replay, plain, and its track beside it: the start of A's (the credit A played again).
    const ReplayEntry *live = replays_.empty() ? nullptr : &replays_.front();
    GhostTrack kept;
    const std::string e2 = live ? load_ghost(ghost_file(live->file), g.id, kept) : std::string("no replay");
    bool prefix = e2.empty() && !kept.frames.empty() && kept.frames.size() <= g.track->frames.size() &&
                  kept.first_frame == g.track->first_frame && !kept.marks.empty();
    for (size_t i = 0; prefix && i < kept.frames.size(); ++i) prefix = kept.frames[i] == g.track->frames[i];
    for (size_t i = 0; prefix && i < kept.marks.size(); ++i) prefix = i < g.track->marks.size() && kept.marks[i] == g.track->marks[i];
    const bool plain = live && earns(live->head);
    ok = ok && prefix && plain;
    note += live ? "the live credit kept as a replay, " + std::string(plain ? "plain" : "NOT plain") + ", its track beside it " +
                       (prefix ? "(" + std::to_string(kept.frames.size()) + " frames, " + std::to_string(kept.marks.size()) +
                                     " marks) the start of A's, frame for frame and mark for mark"
                               : "NOT the start of A's" + (e2.empty() ? std::string() : " (" + e2 + ")"))
                 : "the live credit's replay NOT found";
    // Save as a ghost, from the replays page: the picker answered, the file written is the track beside the replay.
    bool wrote = false;
    const std::string shot = std::string("ghost-screen-replays-") + g.game->step + ".png";
    const std::vector<InkBox> words = picture(shot, wrote);
    const bool key_shown = *list_shown;
    const bool saved = !st_->ghost_saved_to.empty() && st_->ghost_saved_to == *saved_to && live &&
                       read_file(*saved_to) == read_file(ghost_file(live->file)) && !read_file(*saved_to).empty();
    ok = ok && key_shown && saved && wrote && ui_->page() == Page::kReplays;
    note += std::string("; the replays page ") + (key_shown ? "offers \"" + std::string(tr(S::kSaveAsGhost)) + "\"" : "does NOT offer Save as a ghost") +
            (saved ? ", which wrote the credit's track where the picker said" : ", which did NOT write the track where the picker said");
    // The page's notes: the short one ("Ghost saved: ..."); the longest a save can say comes next.
    std::string short_said;
    const bool short_ok = note_clear(words, format(tr(S::kGhostSaved), {saved_to->filename().string()}), short_said);
    ok = ok && short_ok;
    note += "; its note \"" + format(tr(S::kGhostSaved), {saved_to->filename().string()}) + "\": " + short_said;
    // My best run: the live credit's track, read from beside its replay.
    settings_.ghost = GhostChoice::kBest;
    refresh_ghost(true);
    restart_ghost();
    const bool best = live && ghost_best_ && ghost_on() && ghost_source_ == path_to_utf8(ghost_file(live->file)) &&
                      ui_state().ghost_value == tr(S::kGhostBest);
    ok = ok && best;
    note += best ? "; Ghost: My best run races it (read from beside its replay, no board run for it)"
                 : "; Ghost: My best run does NOT race it";
    later->ok = ok;
    later->note = note;
    later->shot = shot;
    // Then a replay with no track beside it (as every one kept before ghosts were): Save as a ghost makes it on a
    // board of its own, and the player leaves the page before it is done.
    if (!live) {
      later->ok = false;
      st_->log->steps.push_back({name("kept"), false, shot, note});
      quit_ = true;
      return true;
    }
    later->replay = live->file;
    later->bytes = read_file(ghost_file(live->file));
    // The longest note a save can give, shown as any is (it fades in), then pictured.
    ui_->toast(format(tr(S::kGhostSaveFailed), {tr(S::kGhostReplayDiffers)}));
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const std::string longest = format(tr(S::kGhostSaveFailed), {tr(S::kGhostReplayDiffers)});
    bool wrote_long = false;
    std::string long_said;
    const std::string long_shot = std::string("ghost-screen-replays-note-") + g.game->step + ".png";
    const bool long_ok = note_clear(picture(long_shot, wrote_long), longest, long_said) && wrote_long;
    later->ok = later->ok && long_ok;
    later->note += "; the longest, \"" + longest + "\": " + long_said + " (" + long_shot + ")";
    std::error_code ec;
    std::filesystem::remove(ghost_file(later->replay), ec);
    // A best run's track being made as the key is pressed (as one kept before tracks were is, at a board's start): B's
    // replay's, the ghost off so that it is not raced once made. The save waits for it, then makes its own.
    settings_.ghost = GhostChoice::kOff;
    ghost_job_ = std::make_unique<GhostJob>();
    if (ghost_job_->start(machine_->roms(), g.replay_b)) {
      ghost_work_ = GhostWork::kBest;
      ghost_job_replay_ = g.replay_b;
    } else {
      ghost_job_.reset();
    }
    ui_->set_selection(Page::kReplays, 0);
    press_save();
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    later->making = ghost_job_ != nullptr && ghost_work_ == GhostWork::kBest && ghost_save_next_ == later->replay &&
                    ui_state().ghost_making;
    later->picks = st_->picks;
    later->told = st_->ghost_ready_told;
    later->since = SDL_GetTicksNS();
    ui_->back();  // off the replays page, to the title
    return true;
  });
  S_.push_back([=, this] {
    later->saved_after = later->saved_after || (ghost_job_ && ghost_work_ == GhostWork::kSave);
    return (!ghost_job_ && ghost_save_next_.empty()) || SDL_GetTicksNS() - later->since > kJobGiveUpNs;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const bool collected = !ghost_job_;
    const bool no_picker = st_->picks == later->picks && !pick_;
    const bool told = st_->ghost_ready_told == later->told + 1;
    GhostTrack made, played;
    const bool beside = load_ghost(ghost_file(later->replay), g.id, made).empty() &&
                        parse_ghost(later->bytes, g.id, played).empty() && made.same(played);
    const bool ok = later->making && later->saved_after && collected && no_picker && told && beside &&
                    ui_->page() != Page::kReplays;
    char secs[32];
    std::snprintf(secs, sizeof secs, "%.1f", static_cast<double>(SDL_GetTicksNS() - later->since) / 1e9);
    std::string note = later->note + "; a replay with no track beside it, pressed while a best run's track was being made: Save as a ghost " +
                       (later->making ? "waited for it (\"" + std::string(tr(S::kGhostMaking)) + "\")"
                                      : "did NOT wait for it") +
                       (later->saved_after ? ", then made it behind the menus" : ", then did NOT make it") +
                       ", the page left; " + (collected ? "both made in " + std::string(secs) + " s, " : "NOT made in time, ") +
                       (no_picker ? "no picker opened off the page" : "a picker OPENED off the page") + ", " +
                       (told ? "the player told \"" + std::string(tr(S::kGhostReady)) + "\"" : "the player NOT told") + ", " +
                       (beside ? "the track kept beside its replay, the same as the one recorded as it was played"
                              : "the track NOT kept beside its replay, or not the one recorded as it was played");
    later->ok = later->ok && ok;
    later->note = note;
    // My best run raced again (its track beside it now), then that replay deleted on the replays page.
    settings_.ghost = GhostChoice::kBest;
    refresh_ghost(false);
    restart_ghost();
    later->making = ghost_on() && ghost_best_ && ghost_source_ == path_to_utf8(ghost_file(later->replay));
    refresh_replays();
    for (size_t i = 0; i < replays_.size(); ++i)
      if (replays_[i].file == later->replay) {
        ui_->action_index = static_cast<int>(i);
        ui_->actions.push_back(Action::kDeleteReplay);
      }
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    std::error_code ec;
    const bool gone = !std::filesystem::exists(later->replay, ec);
    // Another plain replay of the game left: it is the best run now; none: "none yet", and nothing raced.
    bool other = false;
    for (const ReplayEntry &e : replays_) other = other || (e.problem.empty() && earns(e.head));
    const std::string value = ui_state().ghost_value;
    const bool moved_on = ghost_source_ != path_to_utf8(ghost_file(later->replay)) &&
                          (other || (!ghost_on() && value == tr(S::kGhostBestNone)));
    const bool ok = later->making && gone && moved_on;
    const std::string note =
        later->note + "; My best run " + (later->making ? "raced it" : "did NOT race it") + ", then the replay " +
        (gone ? "deleted on the replays page: " : "NOT deleted: ") +
        (moved_on ? (other ? "the best run left is raced instead" : "no ghost raced, Settings > Game says \"" + value + "\"")
                  : "the deleted run is STILL raced (Settings > Game says \"" + value + "\")");
    st_->log->steps.push_back({name("kept"), later->ok && ok, later->shot, note});
    quit_ = true;
    return true;
  });
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kPhaseIbara && p <= kPhasePink && g.game && g.game->phase == p; },
    &App::group_steps<GhostScreenSteps>);
[[maybe_unused]] const bool kIbaraGroup = selftest_group("ghost-screen", 368, [](SelftestRun &r) {
  ghost_screen_selftests(r.log, r.options, r.art, kPhaseIbara);
});
[[maybe_unused]] const bool kBlkGroup = selftest_group("ghost-screen-blk", 369, [](SelftestRun &r) {
  ghost_screen_selftests(r.log, r.options, r.art, kPhaseBlk);
});
[[maybe_unused]] const bool kPinkGroup = selftest_group("ghost-screen-pink", 370, [](SelftestRun &r) {
  ghost_screen_selftests(r.log, r.options, r.art, kPhasePink);
});

}  // namespace

}  // namespace rg
