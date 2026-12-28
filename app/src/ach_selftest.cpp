// The achievements' self-test (achievements.h): four starts of Ibara, each a group of the self-test of its own (ach-off,
// ach-play, ach-records after those two, ach-p2), each from a factory-fresh EEPROM with the art at hand, a credit
// played with the same presses from its coin (fire held, the stick wandering by a fixed sequence, a bomb now and then;
// after the first game over, a coin and Start every few seconds so the credit goes on).
//   22. Without the launcher's variables (no RL_SESSION, no RL_ACH_TEST): the credit to its first game over.
//       ach-outside-noop: the tracker saw what it would send, yet nothing was sent, the library was not connected,
//       and no records file or test log was written.
//       rank-story-saved: the credit's replay has its rank story beside it (rank_story.h), whole, one credit
//       holding the game over, its causes adding up to each stage's change, no unknown cause.
//   23. The library's Test Mode (RL_ACH_TEST names the list beside the program, RL_ACH_TEST_LOG the log):
//       ach-list-valid      the list beside the program has the hosted format's fields, unique ids and events, the
//                           allowed points, built-in icons, and fits what the tracker fires; the library read it;
//       ach-score-sent      the credit's first game over (no continue yet) sends its score, as the game shows it,
//                           to leaderboard 1, at that frame, and records.json keeps it;
//       ach-stage-clear-fires  the credit (continued) clears stage 1: its event fires once, at the frame the stage
//                           counter moves on, and the stage's name the game shows changes after it;
//       ach-casual-silent   a state saved before the clear is loaded and the clear comes again at the same frame,
//                           then one saved before the game over and the game over comes again: nothing is fired or
//                           sent, and records.json is as it was.
//   24. Test Mode again, in a copy of start 23's folder: records-page (the Records page from the title menu: the list,
//       what was earned in start 23, the best score); ach-replay-silent (start 22's credit watched as a replay: the
//       tracker sees its game over again, at the frame and with the score start 22 noted, and nothing is sent).
//   25. Test Mode, a fresh folder: ach-player2-silent (a credit started with Start 2 and played by player 2 alone,
//       continuing, to the end of stage 1: the tracker follows player 1, so nothing is fired or sent).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>

#include "app.h"
#include "hud.h"
#include "json.h"
#include "replay.h"
#include "rl_achievements.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "states.h"
#include "utf8.h"

namespace rg {
namespace {

using namespace selftest;

constexpr uint64_t kCoinAfter = 10;   // the coin, frames after Play
constexpr uint64_t kGiveUp = 17000;   // frames after the coin: stage 1 is cleared well before (about 11,000 here)
constexpr uint64_t kSaveEvery = 500;  // frames between the states saved in start 23's credit
// Fast-forwarded: board frames to each drawing (the presses and the tracker go frame by frame; nothing here looks at a
// picture of the credit). One a loop just after the first game over, whose score the game shows is read then.
constexpr int kFramesPerLoop = 24;

void set_env(const char *name, const std::string &value) {
#ifdef _WIN32
  _putenv_s(name, value.c_str());  // "" removes it
#else
  if (value.empty())
    unsetenv(name);
  else
    setenv(name, value.c_str(), 1);
#endif
}

std::string read_text(const std::filesystem::path &f) {
  std::ifstream in(f, std::ios::binary);
  return in ? std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) : std::string();
}

std::vector<std::string> lines_of(const std::string &s) {
  std::vector<std::string> out;
  size_t at = 0;
  while (at < s.size()) {
    size_t nl = s.find('\n', at);
    if (nl == std::string::npos) nl = s.size();
    std::string l = s.substr(at, nl - at);
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (!l.empty()) out.push_back(l);
    at = nl + 1;
  }
  return out;
}

int count_with(const std::vector<std::string> &lines, const std::string &part) {
  return static_cast<int>(std::count_if(lines.begin(), lines.end(),
                                        [&](const std::string &l) { return l.find(part) != std::string::npos; }));
}

// The presses: whether button `b` is held `t` frames after the coin. The same sequence every run (a fixed
// generator), as the research runs had it (findings.md, "Achievements and leaderboards").
class Presses {
 public:
  Presses() {
    uint32_t s = 1;
    auto next = [&s](uint32_t n) {
      s = s * 1103515245u + 12345u;
      return (s >> 16) % n;
    };
    auto hold = [this](size_t bit, uint64_t from, uint64_t len) {
      for (uint64_t t = from; t < from + len && t < kLen; ++t) mask_[t] |= static_cast<uint16_t>(1u << bit);
    };
    hold(0, 0, 6);    // coin
    hold(1, 60, 6);   // start
    hold(2, 200, 6);  // the ship select, twice
    hold(2, 300, 6);
    for (uint64_t t = 400; t + 60 < kLen; t += 60) {
      hold(2, t, 50);
      const size_t dir = 4 + next(6) % 6;  // left, right, up, down, left, right
      // The length is drawn before the start, each in a statement of its own. As two arguments of one call they were
      // drawn in the order the compiler chose (C++ leaves it open): MSVC and GCC this way, Clang the other, so on the
      // Mac every self-test credit played other presses (findings.md, "The self-test on a Mac").
      const uint64_t len = 5 + next(31);
      const uint64_t from = t + 3 + next(13);
      hold(dir == 8 ? 4 : dir == 9 ? 5 : dir, from, len);
    }
    for (uint64_t t = 900; t + 60 < kLen; t += 240)
      if (next(4) == 0) hold(3, t + 55, 4);
  }
  bool held(ibara::Button b, uint64_t t) const {
    if (t >= kLen) return false;
    using B = ibara::Button;
    const B order[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_left, B::p1_right, B::p1_up, B::p1_down};
    for (size_t i = 0; i < std::size(order); ++i)
      if (order[i] == b) return mask_[t] & (1u << i);
    return false;
  }

 private:
  static constexpr uint64_t kLen = kGiveUp + 2000;
  std::vector<uint16_t> mask_ = std::vector<uint16_t>(kLen, 0);
};

// What the four starts share, and what one start keeps while it drives the credit.
struct Shared {
  std::filesystem::path off_data, play_data, list_file, log_file;
  // start 22
  bool off_mode_off = false, off_connected = true, off_saw_over = false;
  long long off_over_value = -1;
  uint64_t off_over_frame = 0;
  size_t off_happened = 0, off_reported = 0;
  bool off_log_before = false;
  // start 23's credit
  uint64_t play_from = 0, coin = 0;
  uint64_t first_over = 0;                 // the frame of the first game over (continues after it)
  std::array<uint64_t, kStateSlots> saved_at{};  // the frame each slot was saved at (0: not used)
  uint64_t next_save = 0;
  HudText hud;                              // the game's texts, read each loop
  std::vector<std::pair<uint64_t, std::string>> stages;  // each change of the stage's name the game shows
  bool driving = false;
  bool fast = false;  // the fast-forward key pressed (held to the start's end)
  bool p2 = false;    // start 25: player 2's side played (Start 2), player 1's left alone
  int p2_last = 0;    // player 2's state before this frame
  bool p1_played = false, p2_played = false;  // each player seen in play in the credit
  int lives_last = 0;
  std::vector<uint64_t> lives_lost;  // the frames player 1's lives went down
  // start 25
  std::filesystem::path p2_data;
};
Shared g;
Presses g_presses;

}  // namespace

bool ach_play_held(ibara::Button b, uint64_t since_coin) { return g_presses.held(b, since_coin); }

void ach_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase) {
  std::error_code ec;
  g = Shared{};
  const size_t steps_before = log.steps.size();
  auto fresh = [&](const char *name) {
    const std::filesystem::path d = options.data / name;
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(game_dir(d, "ibara") / "cache", ec);
    for (const auto &f : std::filesystem::directory_iterator(game_dir(first, "ibara") / "cache", ec))
      std::filesystem::copy_file(f.path(), game_dir(d, "ibara") / "cache" / f.path().filename(), ec);
    Settings s;
    s.first_run_done = true;
    save_settings(d, s);
    return d;
  };
  auto run = [&](int phase, const std::filesystem::path &data) {
    Options o = options;
    o.selftest_phase = phase;
    o.log = &log;
    o.data = data;
    App app(std::move(o));
    app.run();
  };
  g.list_file = ach_list_file("ibara");
  g.off_data = options.data / "selftest-ach-off";
  // What start 22 saw of its credit's game over, for start 24 (another group) to hold its replay against.
  const std::filesystem::path off_over = g.off_data / "selftest-game-over.txt";
  std::vector<std::string> mine;
  set_env("RL_SESSION", "");
  set_env("RL_ACH_TEST", "");
  set_env("RL_ACH_TEST_LOG", "");

  if (phase == kAchOffSelftestPhase) {
    // 22: outside the launcher.
    mine = {"ach-outside-noop", "rank-story-saved"};
    g.off_data = fresh("selftest-ach-off");
    const std::filesystem::path default_log = std::filesystem::current_path(ec) / "rl_achievements_test.log";
    g.off_log_before = std::filesystem::exists(default_log, ec);
    run(kAchOffSelftestPhase, g.off_data);
    std::ofstream(off_over, std::ios::binary) << g.off_over_value << " " << g.off_over_frame << "\n";
    // After the start has ended (its credit kept, its scores saved): what it left.
    const bool no_records = !std::filesystem::exists(ach_records_file(g.off_data, "ibara"), ec);
    const bool no_log = std::filesystem::exists(default_log, ec) == g.off_log_before;
    const std::vector<ReplayEntry> reps = list_replays(replays_dir(g.off_data, "ibara"));
    const bool ok = g.off_mode_off && !g.off_connected && g.off_saw_over && g.off_over_value > 0 &&
                    g.off_happened > 0 && g.off_reported == 0 && no_records && no_log;
    log.steps.push_back(
        {"ach-outside-noop", ok, "",
         std::string("no RL_SESSION and no RL_ACH_TEST: ") + (g.off_mode_off ? "the program reports nothing" : "it REPORTS") +
             ", the library " + (g.off_connected ? "IS connected" : "is not connected") + "; the credit's game over at frame " +
             std::to_string(g.off_over_frame) + " with " + std::to_string(g.off_over_value) +
             (g.off_saw_over ? "" : " (NOT seen)") + ": the tracker saw " + std::to_string(g.off_happened) +
             " thing(s) a launcher would get, " + std::to_string(g.off_reported) + " reported; " +
             (no_records ? "no records.json" : "records.json WRITTEN") + ", " +
             (no_log ? "no test log" : "a test log WRITTEN") + "; " + std::to_string(reps.size()) +
             " replay kept (watched in start 24)"});
    // The rank's story the program wrote beside that credit's replay as it ended (rank_story.h).
    {
      RankStory told;
      const std::filesystem::path file = reps.size() == 1 ? rank_story_file(reps[0].file) : std::filesystem::path{};
      const std::string err = file.empty() ? "not one replay kept" : load_rank_story(file, told);
      const RankCredit *c = told.credits().size() == 1 ? &told.credits()[0] : nullptr;
      bool sums = c && !c->stages.empty() && c->sums.net() == static_cast<int64_t>(c->rank_to) - c->rank_from &&
                  c->stages.front().rank_from == c->rank_from && c->stages.back().rank_to == c->rank_to;
      for (size_t i = 0; sums && i < c->stages.size(); ++i) {
        const RankStage &s = c->stages[i];
        sums = s.sums.net() == static_cast<int64_t>(s.rank_to) - s.rank_from &&
               (i == 0 || (s.rank_from == c->stages[i - 1].rank_to && s.from == c->stages[i - 1].to + 1));
      }
      const bool covers = c && g.off_over_frame > 0 && c->from < static_cast<uint32_t>(g.off_over_frame) &&
                          c->to >= static_cast<uint32_t>(g.off_over_frame);
      const bool ok = err.empty() && told.game() == "ibara" && told.whole() && sums && covers &&
                      told.writes() > 0 && told.unknown_callers() == 0 && told.unseen_frames() == 0;
      std::string note;
      if (!err.empty()) {
        note = "no story beside the replay: " + err;
      } else {
        char rank[64] = "";
        if (c) std::snprintf(rank, sizeof rank, "%06X to %06X", c->rank_from, c->rank_to);
        std::error_code e2;
        note = path_to_utf8(file.filename()) + " (" + std::to_string(std::filesystem::file_size(file, e2)) +
               " bytes) beside the kept replay: game " + told.game() + ", " + std::to_string(told.credits().size()) +
               " credit(s)" +
               (c ? ", frames " + std::to_string(c->from) + "-" + std::to_string(c->to) + " (the game over at " +
                        std::to_string(g.off_over_frame) + (covers ? "" : ", NOT IN IT") + "), rank " + rank + ", " +
                        std::to_string(c->stages.size()) + " stage(s)"
                  : std::string()) +
               "; the causes " + (sums ? "add up to each stage's change" : "DO NOT add up to the rank's change") +
               "; " + std::to_string(told.writes()) + " writes, " + std::to_string(told.unknown_callers()) +
               " unknown caller(s), " + std::to_string(told.unseen_frames()) + " change(s) no store made" +
               (told.whole() ? "" : "; NOT the whole credit");
      }
      log.steps.push_back({"rank-story-saved", ok, "", note});
    }
  } else if (phase == kAchPlaySelftestPhase) {
    // 23: the library's Test Mode.
    mine = {"ach-list-valid", "ach-score-sent", "ach-stage-clear-fires", "ach-casual-silent"};
    g.play_data = fresh("selftest-ach");
    g.log_file = g.play_data / "rl-achievements-test.log";
    set_env("RL_ACH_TEST", path_to_utf8(g.list_file));
    set_env("RL_ACH_TEST_LOG", path_to_utf8(g.log_file));
    run(kAchPlaySelftestPhase, g.play_data);
  } else if (phase == kAchRecordsSelftestPhase) {
    // 24: Test Mode again, in a copy of start 23's folder (its records, its test log), with start 22's credit beside it.
    mine = {"records-page", "ach-replay-silent"};
    g.play_data = options.data / "selftest-ach-records";
    std::filesystem::remove_all(g.play_data, ec);
    std::filesystem::copy(options.data / "selftest-ach", g.play_data, std::filesystem::copy_options::recursive, ec);
    g.log_file = g.play_data / "rl-achievements-test.log";
    {
      std::ifstream in(off_over, std::ios::binary);
      if (!(in >> g.off_over_value >> g.off_over_frame)) g.off_over_value = -1;
    }
    const std::vector<ReplayEntry> reps = list_replays(replays_dir(g.off_data, "ibara"));
    std::filesystem::create_directories(replays_dir(g.play_data, "ibara"), ec);
    for (const ReplayEntry &r : reps) {
      const std::filesystem::path stem = r.file.stem();
      for (const auto &f : std::filesystem::directory_iterator(r.file.parent_path(), ec))
        if (f.path().stem() == stem)
          std::filesystem::copy_file(f.path(), replays_dir(g.play_data, "ibara") / ("off-" + path_to_utf8(f.path().filename())),
                                     std::filesystem::copy_options::overwrite_existing, ec);
    }
    set_env("RL_ACH_TEST", path_to_utf8(g.list_file));
    set_env("RL_ACH_TEST_LOG", path_to_utf8(g.log_file));
    run(kAchRecordsSelftestPhase, g.play_data);
  } else if (phase == kAchPlayer2SelftestPhase) {
    // 25: Test Mode, a fresh folder: a credit player 2 plays alone.
    mine = {"ach-player2-silent"};
    g.p2_data = fresh("selftest-ach-p2");
    g.log_file = g.p2_data / "rl-achievements-test.log";
    set_env("RL_ACH_TEST", path_to_utf8(g.list_file));
    set_env("RL_ACH_TEST_LOG", path_to_utf8(g.log_file));
    run(kAchPlayer2SelftestPhase, g.p2_data);
  }
  set_env("RL_ACH_TEST", "");
  set_env("RL_ACH_TEST_LOG", "");
  for (const std::string &s : mine) {
    bool seen = false;
    for (size_t i = steps_before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == s;
    if (!seen) log.steps.push_back({s, false, "", "the achievements' starts ended before this step"});
  }
}

namespace {
// The starts whose credit the self-test plays.
bool driven(int phase) {
  return phase == kAchOffSelftestPhase || phase == kAchPlaySelftestPhase || phase == kAchPlayer2SelftestPhase;
}
}  // namespace

void App::ach_inputs() {
  // Pressed before each board frame, by the frame alone (fast-forward runs three a loop), so a state loaded from
  // before a moment plays to it the same.
  if (!driven(opt_.selftest_phase)) return;
  if (!machine_ || !g.driving || mode_ != Mode::kGame || player_) return;
  if (g.play_from == 0) {
    g.play_from = machine_->frame();
    g.coin = g.play_from + kCoinAfter;
  }
  const AchTracker &tk = ach_.tracker();
  if (!g.first_over && !g.p2 && tk.game_overs() > 0) {
    g.first_over = tk.game_over_frame();
    st_->stop_loop = true;  // the loop ends here: ach_tick reads the game's texts frame by frame for a while
  }
  // Player 2's game over, in start 25: their state from play to 0 (findings.md: their block moves as player 1's).
  if (g.p2) {
    if (!g.first_over && tk.now().in_play(g.p2_last) && tk.now().p2_state == 0 && tk.now().in_credit())
      g.first_over = machine_->frame();
    g.p2_last = tk.now().p2_state;
  }
  // The frames player 1 lost a life in (a bomb built then is not one collected).
  if (tk.now().in_credit() && tk.now().lives < g.lives_last) g.lives_lost.push_back(machine_->frame());
  g.lives_last = tk.now().lives;
  const uint64_t f = machine_->frame() + 1;
  const uint64_t t = f >= g.coin ? f - g.coin : 0;
  using B = ibara::Button;
  // After the first game over the credit goes on: a coin and Start every 180 frames. Start 25 plays player 2's side.
  const bool go_on = g.first_over && f > g.first_over;
  constexpr B one[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right};
  constexpr B two[] = {B::coin1, B::start2, B::p2_b1, B::p2_b2, B::p2_up, B::p2_down, B::p2_left, B::p2_right};
  for (size_t i = 0; i < std::size(one); ++i) {
    bool down = f >= g.coin && g_presses.held(one[i], t);
    if (go_on && i == 0) down = down || (f % 180 >= 51 && f % 180 < 55);
    if (go_on && i == 1) down = down || (f % 180 >= 57 && f % 180 < 59);
    input_.press(g.p2 ? two[i] : one[i], down);
  }
}

void App::ach_tick() {
  if (!driven(opt_.selftest_phase)) return;
  if (!machine_ || !g.driving || mode_ != Mode::kGame || player_) return;
  st_->fast_frames = g.first_over && !g.p2 && machine_->frame() < g.first_over + 4 ? 1 : kFramesPerLoop;
  if (ach_.tracker().now().playing()) g.p1_played = true;
  if (ach_.tracker().now().p2_playing()) g.p2_played = true;
  // Fast-forward held while the credit is driven: three board frames a loop. It does not make a credit casual (only
  // a state loaded, slow motion and frame advance do), so the credit counts as a player's would.
  if (!g.fast) {
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    if (!b.keys.empty()) push_key(window_, SDL_GetScancodeFromName(b.keys[0].c_str()), true);
    g.fast = true;
  }
  // What the game shows: its stage's name, read each loop.
  g.hud = find_hud(machine_->work_ram());
  if (g.hud.found && !g.hud.stage.empty() && (g.stages.empty() || g.stages.back().second != g.hud.stage))
    g.stages.push_back({machine_->frame(), g.hud.stage});
  if (!g.first_over && !g.p2 && ach_.tracker().game_overs() > 0) g.first_over = ach_.tracker().game_over_frame();
  if (g.play_from == 0) return;
  const uint64_t t = machine_->frame() + 1 >= g.coin ? machine_->frame() + 1 - g.coin : 0;
  // Start 23 keeps states as it goes: slots 2 and 3 before the first game over, 0 and 1 after it.
  if (opt_.selftest_phase == kAchPlaySelftestPhase && rec_.credit && !rec_.casual && t >= 600 &&
      machine_->frame() >= g.next_save) {
    const int base = g.first_over ? 0 : 2;
    const int slot = g.saved_at[static_cast<size_t>(base)] <= g.saved_at[static_cast<size_t>(base + 1)] ? base : base + 1;
    save_state(slot);
    g.saved_at[static_cast<size_t>(slot)] = machine_->frame();
    g.next_save = machine_->frame() + kSaveEvery;
  }
}

void App::add_ach_steps() {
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
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(30));
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  const int phase = opt_.selftest_phase;

  if (phase == kAchPlaySelftestPhase) {
    // ach-list-valid: the list beside the program, read as the hub would check it, and against the tracker.
    S_.push_back([this, step] {
      std::string error;
      const std::string text = read_text(g.list_file);
      const std::optional<json::Value> doc = json::parse(text, error);
      std::vector<std::string> bad = doc ? ach_list_problems(*doc) : std::vector<std::string>{"not JSON: " + error};
      const AchList list = load_ach_list(g.list_file);
      const std::vector<std::string> events = ach_tracker_events("ibara");
      const std::vector<uint32_t> boards = ach_tracker_boards("ibara");
      for (const AchDef &a : list.achievements)
        if (std::find(events.begin(), events.end(), a.event) == events.end())
          bad.push_back("event `" + a.event + "` is never fired");
      for (const std::string &e : events)
        if (!list.by_event(e)) bad.push_back("the tracker fires `" + e + "`, which is not on the list");
      for (const BoardDef &b : list.boards)
        if (std::find(boards.begin(), boards.end(), b.id) == boards.end())
          bad.push_back("leaderboard " + std::to_string(b.id) + " is never sent");
      for (const uint32_t b : boards)
        if (!list.board(b)) bad.push_back("the tracker sends leaderboard " + std::to_string(b) + ", not on the list");
      int progression = 0, wins = 0;
      for (const AchDef &a : list.achievements) {
        progression += a.type == "progression";
        wins += a.type == "win";
      }
      const int n = static_cast<int>(list.achievements.size());
      if (n < 20 || n > 30) bad.push_back(std::to_string(n) + " achievements, not about 25");
      // The library's own reading of it, in Test Mode.
      const std::vector<std::string> lines = lines_of(read_text(g.log_file));
      // Its "leaderboards" are those it runs from memory rules (rl_achievements.c, load_list): none in an events
      // list, whose boards the program sends itself.
      const std::string want =
          "List: " + std::to_string(n) + " achievements, memory rules running: 0, leaderboards: 0";
      const bool lib = count_with(lines, want) == 1 && count_with(lines, "PROBLEM") == 0;
      if (!lib) bad.push_back("the library's test log does not say \"" + want + "\"");
      std::string note = path_to_utf8(g.list_file.filename()) + " (game `" + list.game + "`): " + std::to_string(n) +
                         " achievements (" + std::to_string(progression) + " progression, " + std::to_string(wins) +
                         " win), " + std::to_string(list.total_points()) + " points, " +
                         std::to_string(list.boards.size()) + " leaderboards; every event and leaderboard the tracker " +
                         "has is on it and the other way round; the library read it in Test Mode (\"" + want + "\")";
      for (const std::string &b : bad) note += "; " + b;
      step("ach-list-valid", bad.empty() && doc.has_value(), "", note);
      return true;
    });
  }
  if (driven(phase)) {
    select_entry(0);  // Play
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this] {
      if (mode_ != Mode::kGame) return false;
      // This start's credit from nothing (start 22's left its own here).
      g.play_from = g.coin = g.first_over = g.next_save = 0;
      g.saved_at = {};
      g.hud = HudText{};
      g.stages.clear();
      g.fast = false;
      g.p2 = opt_.selftest_phase == kAchPlayer2SelftestPhase;
      g.p2_last = 0;
      g.p1_played = g.p2_played = false;
      g.lives_last = 0;
      g.lives_lost.clear();
      g.driving = true;
      return true;
    });
  }

  if (phase == kAchOffSelftestPhase) {
    // To the credit's first game over and a second past it, then the start ends (ach_selftests checks the files).
    S_.push_back([this] {
      const uint64_t f = machine_->frame();
      if (!(g.first_over && f >= g.first_over + 60) && !(g.coin && f > g.coin + kGiveUp)) return false;
      g.off_mode_off = ach_.mode() == Achievements::Mode::kOff;
      g.off_connected = rl_ach_connected() != 0;
      for (const AchHappening &h : ach_.happened())
        if (h.event.empty() && h.board == 1) {
          g.off_saw_over = true;
          g.off_over_value = h.value;
          g.off_over_frame = h.frame;
        }
      g.off_happened = ach_.happened().size();
      g.off_reported = ach_.reported().size();
      g.driving = false;
      quit_ = true;
      return true;
    });
    return;
  }

  if (phase == kAchPlayer2SelftestPhase) {
    // ach-player2-silent: player 2 alone, continuing, to the end of stage 1. The tracker reads player 1's block, so
    // nothing is fired or sent for this credit: not the stage's clear, not its no-miss or one-credit awards, not a
    // score.
    S_.push_back([this, step] {
      const AchTracker &tk = ach_.tracker();
      const uint64_t f = machine_->frame();
      const bool ended = tk.stage_ends() > 0;
      if (!(ended && f >= tk.stage_end_frame() + 30) && !(g.coin && f > g.coin + kGiveUp)) return false;
      const std::vector<std::string> lines = lines_of(read_text(g.log_file));
      const bool no_records = !std::filesystem::exists(ach_records_file(opt_.data, "ibara"));
      const bool ok = ended && g.p2_played && !g.p1_played && !tk.counts() && ach_.happened().empty() &&
                      ach_.reported().empty() && count_with(lines, "Unlocked") == 0 &&
                      count_with(lines, "Leaderboard") == 0 && no_records;
      step("ach-player2-silent", ok, "",
           std::string("a credit started with Start 2: player 2 ") + (g.p2_played ? "played" : "was NOT seen in play") +
               ", player 1 " + (g.p1_played ? "WAS seen in play" : "did not") + "; player 2's first game over at frame " +
               std::to_string(g.first_over) + ", continued; stage 1 " +
               (ended ? "ended at frame " + std::to_string(tk.stage_end_frame()) : std::string("did NOT end")) +
               "; the tracker " + (tk.counts() ? "COUNTS it" : "does not count it") + ": " +
               std::to_string(ach_.happened().size()) + " thing(s) a launcher would get, " +
               std::to_string(ach_.reported().size()) + " reported, the test log " +
               std::to_string(count_with(lines, "Unlocked")) + " unlock(s) and " +
               std::to_string(count_with(lines, "Leaderboard")) + " score(s), " +
               (no_records ? "no records.json" : "records.json WRITTEN"));
      g.driving = false;
      quit_ = true;
      return true;
    });
    return;
  }

  if (phase == kAchPlaySelftestPhase) {
    // ach-score-sent: the first game over, no continue made.
    S_.push_back([this, step] {
      const uint64_t f = machine_->frame();
      if (!(g.first_over && f >= g.first_over + 2) && !(g.coin && f > g.coin + kGiveUp)) return false;
      const HudText hud = g.hud;
      const AchHappening *sent = nullptr;
      for (const AchHappening &h : ach_.reported())
        if (h.event.empty() && h.board == 1) sent = &h;
      const std::vector<std::string> lines = lines_of(read_text(g.log_file));
      const AchRecords rec = load_ach_records(ach_records_file(opt_.data, "ibara"));
      const long long v = sent ? sent->value : -1;
      const bool in_log = sent && count_with(lines, "Leaderboard #1: " + std::to_string(v)) == 1;
      const bool kept = sent && rec.best.count(1) && rec.best.at(1) == v;
      const bool shown = hud.found && hud.score1 == v;
      const bool ok = sent && sent->frame == g.first_over && v > 0 && v % 10 == 0 && in_log && kept && shown;
      step("ach-score-sent", ok, "",
           "the credit's first game over (player 1's state out of play with no life left) at frame " +
               std::to_string(g.first_over) + ": " +
               (sent ? "leaderboard 1 sent " + std::to_string(v) + " at frame " + std::to_string(sent->frame)
                     : std::string("NOTHING sent")) +
               "; the game shows " + (hud.found ? std::to_string(hud.score1) : std::string("no score")) +
               " (its last digit, the continues made: " + std::to_string(v % 10) + "); the test log " +
               (in_log ? "has" : "does NOT have") + " \"Leaderboard #1: " + std::to_string(v) + "\"; records.json " +
               (kept ? "keeps it as the best" : "does NOT keep it"));
      return true;
    });
    // ach-stage-clear-fires: the credit, continued, to the end of stage 1.
    S_.push_back([this, step] {
      const uint64_t f = machine_->frame();
      uint64_t clear = 0;
      for (const AchHappening &h : ach_.reported())
        if (h.event == "stage_1_clear") clear = h.frame;
      if (!(clear && f >= clear + 300) && !(g.coin && f > g.coin + kGiveUp)) return false;
      int fired = 0, seen = 0;
      uint64_t boss = 0;
      for (const AchHappening &h : ach_.reported()) fired += h.event == "stage_1_clear";
      for (const AchHappening &h : ach_.happened()) {
        seen += h.event == "stage_1_clear";
        if (h.event == "boss_1") boss = h.frame;
      }
      const std::vector<std::string> lines = lines_of(read_text(g.log_file));
      const int logged = count_with(lines, "Unlocked #1 \"Stage 1 Clear\" from event \"stage_1_clear\"");
      // The stage's name the game shows: the first stage's before the clear, another within 300 frames after it.
      std::string before, after;
      uint64_t after_at = 0;
      for (const auto &[at, name] : g.stages) {
        if (at < clear) before = name;
        if (at >= clear && at <= clear + 300 && after.empty() && name != before) {
          after = name;
          after_at = at;
        }
      }
      const bool named = !before.empty() && !after.empty();
      const bool order = !boss || (boss < clear && clear - boss < 1200);
      const AchRecords rec = load_ach_records(ach_records_file(opt_.data, "ibara"));
      const bool kept = rec.earned.count(1) == 1;
      // Each event once in the credit, however often its thing happens (bombs built, extends).
      std::vector<std::string> twice;
      for (size_t i = 0; i < ach_.reported().size(); ++i)
        for (size_t j = 0; j < i; ++j)
          if (!ach_.reported()[i].event.empty() && ach_.reported()[i].event == ach_.reported()[j].event)
            twice.push_back(ach_.reported()[i].event);
      // The continues the tracker counted, against the score's last digit (the game's own count, to 9).
      const int counted = ach_.tracker().continues();
      const int digit = static_cast<int>(ach_.tracker().now().score % 10);
      const bool continues_ok = std::min(counted, 9) == digit && counted > 0;
      // No bomb built reported in a frame a life was lost (coming back adds pieces; that is not collecting them).
      int built_dying = 0, built = 0;
      for (const AchHappening &h : ach_.reported())
        if (h.event == "bomb_built") {
          ++built;
          built_dying += std::count(g.lives_lost.begin(), g.lives_lost.end(), h.frame) > 0;
        }
      const bool ok = clear && fired == 1 && seen == 1 && logged == 1 && named && order && kept && twice.empty() &&
                      continues_ok && built_dying == 0 && !g.lives_lost.empty() &&
                      count_with(lines, "PROBLEM") == 0;
      std::string fired_list;
      for (const AchHappening &h : ach_.reported())
        fired_list += (fired_list.empty() ? "" : ", ") + (h.event.empty() ? "leaderboard " + std::to_string(h.board) + " " +
                                                                                std::to_string(h.value)
                                                                          : h.event) +
                      " (" + std::to_string(h.frame) + ")";
      step("ach-stage-clear-fires", ok, "",
           "stage 1's end (the stage counter, work RAM 0x0C392B08, from 2 to 3) at frame " + std::to_string(clear) +
               ": stage_1_clear fired " + std::to_string(fired) + " time(s), the tracker saw it " + std::to_string(seen) +
               ", the test log has " + std::to_string(logged) + " \"Unlocked #1 \\\"Stage 1 Clear\\\"\" line(s); the game " +
               "showed " + (before.empty() ? std::string("NO stage name") : before) + " before it and " +
               (after.empty() ? std::string("NO new name") : after + " from frame " + std::to_string(after_at)) +
               "; the boss " + (boss ? "beaten at frame " + std::to_string(boss) + " (its 100,000 in one frame)"
                                     : std::string("left without its bonus")) +
               "; records.json " + (kept ? "keeps it" : "does NOT keep it") + "; all reported: " + fired_list +
               (twice.empty() ? "; no event twice" : "; FIRED AGAIN: " + listed(twice)) + "; " +
               std::to_string(counted) + " continue(s) counted, the score ends in " + std::to_string(digit) +
               (continues_ok ? " (the same)" : " (NOT the same)") + "; " + std::to_string(g.lives_lost.size()) +
               " lives lost, " + std::to_string(built) + " bomb built reported, " + std::to_string(built_dying) +
               " of them as a life was lost");
      if (!clear) {
        // No clear: the casual step has nothing to run against.
        step("ach-casual-silent", false, "", "stage 1 was not cleared in the credit, so there was nothing to load");
        quit_ = true;
      }
      return true;
    });
    // ach-casual-silent: a state from before the clear, then one from before the game over.
    struct Casual {
      uint64_t clear = 0, load1 = 0, load2 = 0;
      size_t reported = 0, happened = 0, lines = 0;
      std::string records;
      int clears_seen = 0, overs_seen = 0;
      bool loaded1 = false, loaded2 = false;
      uint64_t over_again = 0;
    };
    auto c = std::make_shared<Casual>();
    S_.push_back([this, c] {
      for (const AchHappening &h : ach_.reported())
        if (h.event == "stage_1_clear") c->clear = h.frame;
      c->reported = ach_.reported().size();
      c->happened = ach_.happened().size();
      c->lines = lines_of(read_text(g.log_file)).size();
      c->records = read_text(ach_records_file(opt_.data, "ibara"));
      int slot = -1;
      for (int s = 0; s < 2; ++s)
        if (g.saved_at[static_cast<size_t>(s)] && g.saved_at[static_cast<size_t>(s)] < c->clear &&
            (slot < 0 || g.saved_at[static_cast<size_t>(s)] > g.saved_at[static_cast<size_t>(slot)]))
          slot = s;
      if (slot >= 0 && load_state(slot)) {
        c->loaded1 = true;
        c->load1 = machine_->frame();
      }
      return true;
    });
    S_.push_back([this, c] {
      if (c->loaded1 && machine_->frame() < c->clear + 30) return false;
      for (size_t i = c->happened; i < ach_.happened().size(); ++i)
        c->clears_seen += ach_.happened()[i].event == "stage_1_clear" && ach_.happened()[i].frame == c->clear;
      c->happened = ach_.happened().size();
      int slot = -1;
      for (int s = 2; s < 4; ++s)
        if (g.saved_at[static_cast<size_t>(s)] && g.saved_at[static_cast<size_t>(s)] < g.first_over &&
            (slot < 0 || g.saved_at[static_cast<size_t>(s)] > g.saved_at[static_cast<size_t>(slot)]))
          slot = s;
      if (slot >= 0 && load_state(slot)) {
        c->loaded2 = true;
        c->load2 = machine_->frame();
      }
      return true;
    });
    S_.push_back([this, c, step] {
      if (c->loaded2 && ach_.tracker().game_overs() == 0 && machine_->frame() < g.first_over + 200) return false;
      if (c->loaded2 && machine_->frame() < g.first_over + 30) return false;
      c->over_again = ach_.tracker().game_over_frame();
      const std::vector<std::string> lines = lines_of(read_text(g.log_file));
      const bool silent = ach_.reported().size() == c->reported && lines.size() == c->lines &&
                          read_text(ach_records_file(opt_.data, "ibara")) == c->records;
      const bool ok = c->loaded1 && c->loaded2 && c->clears_seen == 1 && c->over_again == g.first_over && silent &&
                      rec_.casual;
      step("ach-casual-silent", ok, "",
           std::string("a state saved before the clear ") + (c->loaded1 ? "loaded (frame " + std::to_string(c->load1) + ")"
                                                                        : "NOT loaded") +
               ": the tracker saw stage 1 end again at frame " + std::to_string(c->clear) + " " +
               std::to_string(c->clears_seen) + " time(s); one saved before the game over " +
               (c->loaded2 ? "loaded (frame " + std::to_string(c->load2) + ")" : std::string("NOT loaded")) +
               ": the game over came again at frame " + std::to_string(c->over_again) + " (first at " +
               std::to_string(g.first_over) + "); the credit " + (rec_.casual ? "is casual" : "is NOT casual") +
               "; since the loads " + std::to_string(ach_.reported().size() - c->reported) + " reported, the test log " +
               std::to_string(lines.size()) + " lines (" + std::to_string(c->lines) + " before), records.json " +
               (read_text(ach_records_file(opt_.data, "ibara")) == c->records ? "unchanged" : "CHANGED"));
      g.driving = false;
      quit_ = true;
      return true;
    });
    return;
  }

  // 24: the Records page from the title menu, then start 22's credit watched.
  S_.push_back(wait(20));
  select_entry(3);  // Collection
  for (const SDL_Scancode sc : {SDL_SCANCODE_RETURN, SDL_SCANCODE_Q}) {  // round to its last tab, Records
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(6));
  }
  S_.push_back(wait(48));
  S_.push_back([this, step] {
    const RecordsView v = ach_.view("ibara");
    const AchRecords rec = load_ach_records(ach_records_file(opt_.data, "ibara"));
    const bool page = ui_->page() == Page::kRecords;
    const bool best = !v.boards.empty() && rec.best.count(1) && v.boards[0].best == rec.best.at(1);
    const bool ok = page && v.has_list && v.reporting && v.achievements.size() == load_ach_list(g.list_file).achievements.size() &&
                    v.earned == static_cast<int>(rec.earned.size()) && v.earned >= 1 && best;
    std::string note = std::string(page ? "the Records page" : "NOT the Records page") + " from the title menu: " +
                       std::to_string(v.achievements.size()) + " achievements, " + std::to_string(v.earned) +
                       " earned in start 23 (records.json holds " + std::to_string(rec.earned.size()) + "), " +
                       std::to_string(v.points) + " of " + std::to_string(v.points_total) + " points; best score " +
                       (best ? std::to_string(v.boards[0].best) : std::string("NOT shown as kept"));
    const bool wrote = shoot("records-page.png", note);
    step("records-page", ok && wrote, "records-page.png", note);
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(10));
  struct Watch {
    size_t lines = 0;
    bool started = false;
    std::filesystem::path file;
  };
  auto w = std::make_shared<Watch>();
  S_.push_back([this, w] {
    for (const ReplayEntry &r : list_replays(replays_dir(opt_.data, "ibara")))
      if (path_to_utf8(r.file.filename()).rfind("off-", 0) == 0) w->file = r.file;
    w->lines = lines_of(read_text(g.log_file)).size();
    w->started = !w->file.empty() && watch_replay(w->file);
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];  // watched fast-forwarded
    if (w->started && !b.keys.empty()) push_key(window_, SDL_GetScancodeFromName(b.keys[0].c_str()), true);
    st_->fast_frames = kFramesPerLoop;
    return true;
  });
  S_.push_back([this, w, step] {
    if (w->started && !replay_done_ && st_->stage_frames < 20000) return false;
    const Binding &fb = settings_.controls.bind[bind_index(Sys::kFastForward)];
    if (!fb.keys.empty()) push_key(window_, SDL_GetScancodeFromName(fb.keys[0].c_str()), false);
    const std::vector<std::string> lines = lines_of(read_text(g.log_file));
    long long over = -1;
    uint64_t at = 0;
    for (const AchHappening &h : ach_.happened())
      if (h.event.empty() && h.board == 1) {
        over = h.value;
        at = h.frame;
      }
    const bool ok = w->started && replay_done_ && over == g.off_over_value && at == g.off_over_frame &&
                    ach_.reported().empty() && lines.size() == w->lines && count_with(lines, "Leaderboard") == 0;
    step("ach-replay-silent", ok, "",
         std::string("start 22's credit ") + (w->started ? "watched as a replay" : "NOT watched") + " to " +
             (replay_done_ ? "its end" : "NOT its end") + ": the tracker saw its game over at frame " +
             std::to_string(at) + " with " + std::to_string(over) + " (in play: frame " +
             std::to_string(g.off_over_frame) + ", " + std::to_string(g.off_over_value) + "); " +
             std::to_string(ach_.reported().size()) + " reported, the test log " + std::to_string(lines.size()) +
             " lines (" + std::to_string(w->lines) + " before)");
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct AchSteps;
}  // namespace

template <>
void App::group_steps<AchSteps>() {
  add_ach_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kAchOffSelftestPhase && p <= kAchPlayer2SelftestPhase; }, &App::group_steps<AchSteps>);
[[maybe_unused]] const bool kAchOffGroup = selftest_group("ach-off", 50, [](SelftestRun &r) {
  ach_selftests(r.log, r.options, r.art, kAchOffSelftestPhase);
});
[[maybe_unused]] const bool kAchPlayGroup = selftest_group("ach-play", 60, [](SelftestRun &r) {
  ach_selftests(r.log, r.options, r.art, kAchPlaySelftestPhase);
});
[[maybe_unused]] const bool kAchRecordsGroup = selftest_group("ach-records", 70, [](SelftestRun &r) {
  ach_selftests(r.log, r.options, r.art, kAchRecordsSelftestPhase);
});
[[maybe_unused]] const bool kAchP2Group = selftest_group("ach-p2", 80, [](SelftestRun &r) {
  ach_selftests(r.log, r.options, r.art, kAchPlayer2SelftestPhase);
});

}  // namespace

}  // namespace rg
