// The launcher's session (achievements.h): achievements go only to the game the launcher started. Four starts, where
// ROSEGARDEN_SELFTEST_ROMS holds Black Label's and Pink Sweets' sets (else their steps are reported skipped), each with a
// --rom for every game as the launcher gives them and RL_SESSION naming a pipe this file serves as RecompLauncher does
// (FakeLauncher: it answers hello with quiet and a list, as the library's own tests/fake_launcher.py does, and keeps
// every line the program sends). Each start stands alone, a group of the self-test of its own (session-ibara,
// session-blk, session-pink, session-none), so they run side by side.
//   42. --play ibara, as Ibara's tile starts the program: a credit of Black Label, one of Pink Sweets, then one of
//       Ibara, each game reached through the game select as a player reaches it. On reaching Black Label the note
//       that only Ibara counts is pictured in English and Japanese, and so is Black Label's Records page.
//   43. --play ibarablk: Ibara's credit, Pink Sweets', then Black Label's.
//   44. --play pinkswts: Ibara's, Black Label's, then Pink Sweets'.
//   45. RL_SESSION with no --play (the launcher's Play on the release itself): a credit of Ibara.
// Each credit is played with the achievements' presses (ach_selftest.cpp) to its first game over, with the ships in
// stock taken away and the score set a touch short of 1,000,000 once the ship is first in play: the next points fire
// score_1m, an event all three games' lists have (the 0.1.0 fault: one game's events unlocking another's), and the
// first life lost ends the credit, whose game over sends its score.
//   ach-session-ibara, ach-session-blk, ach-session-pink (42 to 44): the other games' credits: the tracker saw their
//                        game over, yet nothing reached the pipe while they were on the board (no line at all) and
//                        nothing was reported; the session game's credit: what it reported reached the pipe, event by
//                        event and score by score; every hello named the session game's list and rl_ach_set_info was
//                        given that id alone; the note shown on reaching the first other game only, never on the
//                        second nor on the session game's own menu.
//   ach-session-none (45): the pipe was never opened and nothing was reported or given to set_info; no note shown.
//   ach-other-game-said (42): the note, on reaching a game that is not the session's, pictured in both languages with
//                        every glyph in the faces and every line inside its panel; shown once a run (not again on
//                        reaching the second other game); the Records page of the other game saying the same.
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "app.h"
#include "gadgets.h"
#include "json.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

// After the program's headers: windows.h defines words they use (near, far).
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef near
#undef far
#else
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0  // macOS: no SIGPIPE flag on send; the program's end is seen by recv first
#endif
#endif

namespace rg {
namespace {

using namespace selftest;
using B = ibara::Button;

constexpr int kSessionIbara = kSessionSelftestFirst, kSessionBlk = kSessionIbara + 1, kSessionPink = kSessionIbara + 2,
              kSessionNone = kSessionIbara + 3;
static_assert(kSessionNone == kSessionSelftestLast);
constexpr uint64_t kCoinAfter = 10;  // the coin, frames after Play
constexpr uint64_t kGiveUp = 9000;   // frames after the coin: the first life lost comes well before
constexpr int kFramesPerLoop = 24;   // board frames to each drawing, fast-forwarded (no picture is taken in play)

bool ours(int phase) { return phase >= kSessionIbara && phase <= kSessionNone; }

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

// RecompLauncher's side of the channel, as its SPEC.md has it: a named pipe in byte mode that the library connects to
// (RL_SESSION); on Linux and macOS a Unix socket, whose path RL_SESSION gives (the library's conn_open). Every line the
// program sends is kept; a hello is answered with quiet and a list.
class FakeLauncher {
 public:
#ifdef _WIN32
  explicit FakeLauncher(const std::string &name) : path_("\\\\.\\pipe\\" + name) {
#else
  explicit FakeLauncher(const std::string &name)
      : path_(path_to_utf8(std::filesystem::temp_directory_path() / (name + ".sock"))) {
#endif
    thread_ = std::thread([this] { serve(); });
    while (!ready_) std::this_thread::yield();
  }
  ~FakeLauncher() { stop(); }
  FakeLauncher(const FakeLauncher &) = delete;
  FakeLauncher &operator=(const FakeLauncher &) = delete;

  const std::string &path() const { return path_; }
  bool failed() const { return failed_; }
  int connections() const { return connections_; }
  std::vector<std::string> lines() const {
    std::lock_guard<std::mutex> l(mu_);
    return lines_;
  }
  size_t count() const {
    std::lock_guard<std::mutex> l(mu_);
    return lines_.size();
  }
  void stop() {
#ifdef _WIN32
    if (!thread_.joinable()) return;
    stop_ = true;
    // A client of its own lets a wait for one end; tried until the thread has gone.
    while (!done_) {
      HANDLE h = CreateFileA(path_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
      if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
      Sleep(5);
    }
    thread_.join();
#else
    if (!thread_.joinable()) return;
    stop_ = true;  // the thread looks every few milliseconds
    thread_.join();
#endif
  }

 private:
  // The whole lines in `buf`, kept; a hello answered through `answer`.
  template <typename Answer>
  void take_lines(std::string &buf, Answer answer) {
    for (size_t nl; (nl = buf.find('\n')) != std::string::npos;) {
      std::string line = buf.substr(0, nl);
      buf.erase(0, nl + 1);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.find("\"t\":\"hello\"") != std::string::npos)
        answer(std::string("{\"t\":\"quiet\"}\n{\"t\":\"list\",\"achievements\":[],\"leaderboards\":[]}\n"));
      std::lock_guard<std::mutex> l(mu_);
      lines_.push_back(std::move(line));
    }
  }
#ifndef _WIN32
  void serve() {
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un sa{};
    sa.sun_family = AF_UNIX;
    unlink(path_.c_str());
    if (s < 0 || path_.size() >= sizeof sa.sun_path) {
      if (s >= 0) close(s);
      failed_ = true;
      ready_ = done_ = true;
      return;
    }
    std::memcpy(sa.sun_path, path_.c_str(), path_.size() + 1);
    if (bind(s, reinterpret_cast<sockaddr *>(&sa), sizeof sa) != 0 || listen(s, 4) != 0) {
      close(s);
      failed_ = true;
      ready_ = done_ = true;
      return;
    }
    ready_ = true;
    // One connection at a time, as the pipe above serves them, each read until the program lets go of it.
    while (!stop_) {
      pollfd wait_for{s, POLLIN, 0};
      if (poll(&wait_for, 1, 5) <= 0) continue;
      const int c = accept(s, nullptr, nullptr);
      if (c < 0) continue;
      ++connections_;
      std::string buf;
      char chunk[4096];
      for (;;) {  // on stop, what is still in the socket is read first
        pollfd in{c, POLLIN, 0};
        if (poll(&in, 1, 5) <= 0) {
          if (stop_) break;
          continue;
        }
        const ssize_t got = recv(c, chunk, sizeof chunk, 0);
        if (got <= 0) break;
        buf.append(chunk, static_cast<size_t>(got));
        take_lines(buf, [c](const std::string &answer) { send(c, answer.data(), answer.size(), MSG_NOSIGNAL); });
      }
      close(c);
    }
    close(s);
    unlink(path_.c_str());
    done_ = true;
  }
#else
  void serve() {
    while (!stop_) {
      HANDLE p = CreateNamedPipeA(path_.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                  PIPE_UNLIMITED_INSTANCES, 1 << 16, 1 << 16, 0, nullptr);
      if (p == INVALID_HANDLE_VALUE) {
        failed_ = true;
        break;
      }
      ready_ = true;
      const bool on = ConnectNamedPipe(p, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
      if (!on || stop_) {
        CloseHandle(p);
        continue;
      }
      ++connections_;
      std::string buf;
      char chunk[4096];
      DWORD got = 0;
      while (ReadFile(p, chunk, sizeof chunk, &got, nullptr) && got > 0) {
        buf.append(chunk, got);
        take_lines(buf, [p](const std::string &answer) {
          DWORD put = 0;
          WriteFile(p, answer.data(), static_cast<DWORD>(answer.size()), &put, nullptr);
        });
      }
      DisconnectNamedPipe(p);
      CloseHandle(p);
    }
    ready_ = true;
    done_ = true;
  }
#endif
  std::thread thread_;
  std::string path_;
  std::atomic<bool> ready_{false}, stop_{false}, done_{false}, failed_{false};
  std::atomic<int> connections_{0};
  mutable std::mutex mu_;
  std::vector<std::string> lines_;
};

// One credit of one game in a start.
struct Credit {
  std::string game;
  size_t from = 0, to = 0;  // the pipe's lines while its game was on the board: [from, to)
  std::vector<AchHappening> happened, reported;
  bool over = false;
  int32_t over_value = -1;
  float note = 0;  // the session note as drawn a moment after its title menu was reached
  std::string problem;
};

struct Start {
  int phase = 0;
  std::string session;  // --play, or empty
  std::vector<Credit> credits;
  std::vector<std::string> lines;
  std::vector<std::string> info_sent;
  int connections = 0;
  bool pipe_failed = false, ended = false;
};

struct Said {
  bool ok = false;
  std::string note, shot;
};

struct Shared {
  std::unique_ptr<FakeLauncher> launcher;
  Start *start = nullptr;
  std::vector<Start> starts;
  Said said;
  // The credit being driven.
  bool driving = false, fast = false, poked = false;
  uint64_t play_from = 0;
};
Shared g;

std::string list_game(const std::string &id) { return id.empty() ? std::string() : load_ach_list(ach_list_file(id)).game; }

const char *short_name(const std::string &id) {
  return id == "ibara" ? "Ibara" : id == "ibarablk" ? "Black Label" : id == "pinkswts" ? "Pink Sweets" : "?";
}

std::string what(const AchHappening &h) {
  return h.event.empty() ? "leaderboard " + std::to_string(h.board) + " " + std::to_string(h.value) : h.event;
}

}  // namespace

void session_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &art_from, int phase) {
  std::error_code ec;
  const std::pair<int, const char *> plan[] = {
      {kSessionIbara, "ibara"}, {kSessionBlk, "ibarablk"}, {kSessionPink, "pinkswts"}, {kSessionNone, ""}};
  const char *session = nullptr;
  for (const auto &[p, id] : plan)
    if (p == phase) session = id;
  if (!session) return;
  const std::string step = std::string("ach-session-") +
                           (phase == kSessionIbara ? "ibara" : phase == kSessionBlk ? "blk" : phase == kSessionPink ? "pink" : "none");
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::map<std::string, std::filesystem::path> sets;
  if (options.game) sets["ibara"] = *options.game;
  for (const char *id : {"ibarablk", "pinkswts"}) {
    const std::filesystem::path zip =
        roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(id)->mame_set) + ".zip") : std::filesystem::path();
    if (!zip.empty() && std::filesystem::is_regular_file(zip, ec)) sets[id] = zip;
  }
  if (sets.size() < 3) {
    const std::string why = !roms || !*roms ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so the other games' sets are not known"
                                            : std::string("skipped: ") + roms + " does not hold both ibarablk.zip and pinkswts.zip";
    log.steps.push_back({step, true, "", why});
    if (phase == kSessionIbara) log.steps.push_back({"ach-other-game-said", true, "", why});
    return;
  }
  g = Shared{};
  const size_t before = log.steps.size();
  // Each start in a folder of its own, the guide done, each game's art at hand where an earlier start cut it.
  auto fresh = [&](const std::string &name) {
    const std::filesystem::path d = options.data / name;
    std::filesystem::remove_all(d, ec);
    const std::pair<const char *, std::filesystem::path> art[] = {{"ibara", art_from},
                                                                  {"ibarablk", options.data / "selftest-blk"},
                                                                  {"pinkswts", options.data / "selftest-pink"}};
    for (const auto &[id, from] : art) {
      std::filesystem::create_directories(game_dir(d, id) / "cache", ec);
      for (const auto &f : std::filesystem::directory_iterator(game_dir(from, id) / "cache", ec))
        std::filesystem::copy_file(f.path(), game_dir(d, id) / "cache" / f.path().filename(), ec);
    }
    Settings s;
    s.first_run_done = true;
    save_settings(d, s);
    return d;
  };
  set_env("RL_ACH_TEST", "");
  set_env("RL_ACH_TEST_LOG", "");
  g.starts.reserve(1);
  {
    Start &s = g.starts.emplace_back();
    s.phase = phase;
    s.session = session;
    g.start = &s;
    g.launcher = std::make_unique<FakeLauncher>("RoseGarden-selftest-" + std::to_string(SDL_GetTicksNS()) + "-" +
                                                std::to_string(phase));
    s.pipe_failed = g.launcher->failed();
    set_env("RL_SESSION", g.launcher->path());
    {
      Options o = options;
      o.game.reset();
      o.play = s.session.empty() ? std::nullopt : std::optional<std::string>(s.session);
      o.roms = sets;
      o.selftest_phase = phase;
      o.log = &log;
      o.data = fresh("selftest-session-" + std::to_string(phase));
      App app(std::move(o));
      app.run();
    }  // the program has ended: the library has let go of the pipe
    g.launcher->stop();
    s.lines = g.launcher->lines();
    s.connections = g.launcher->connections();
    g.launcher.reset();
  }
  set_env("RL_SESSION", "");

  // ach-session-<game>, from what the start saw.
  bool ok = true;
  std::string note;
  for (const Start &s : g.starts) {
    std::string n = s.session.empty() ? "RL_SESSION and no --play" : std::string("--play ") + s.session;
    bool good = s.ended && !s.pipe_failed;
    if (s.pipe_failed) n += ": the pipe could NOT be made";
    if (!s.ended) n += ": the start did NOT reach its end";
    const std::string want = list_game(s.session);
    // What went down the pipe, line by line.
    int hellos = 0, wrong_hello = 0;
    std::vector<std::pair<std::string, std::pair<uint32_t, int32_t>>> sent;  // event, or "" and board, value; by line
    std::vector<size_t> sent_at;
    for (size_t i = 0; i < s.lines.size(); ++i) {
      std::string error;
      const std::optional<json::Value> m = json::parse(s.lines[i], error);
      const json::Value *t = m ? m->get("t") : nullptr;
      if (!t) continue;
      if (t->string == "hello") {
        ++hellos;
        const json::Value *gm = m->get("game");
        wrong_hello += !gm || gm->string != want;
      } else if (t->string == "event") {
        const json::Value *nm = m->get("name");
        sent.push_back({nm ? nm->string : "?", {0, 0}});
        sent_at.push_back(i);
      } else if (t->string == "lboard") {
        const json::Value *id = m->get("id");
        const json::Value *v = m->get("value");
        sent.push_back({"", {id ? static_cast<uint32_t>(id->number) : 0, v ? static_cast<int32_t>(v->number) : 0}});
        sent_at.push_back(i);
      }
    }
    bool info_ok = true;
    for (const std::string &i : s.info_sent) info_ok = info_ok && i == want;
    if (s.session.empty()) {
      // Nothing at all: the pipe never opened, set_info never called, nothing reported, though the tracker saw the
      // credit's game over.
      const Credit *c = s.credits.empty() ? nullptr : &s.credits[0];
      bool event = false;
      if (c)
        for (const AchHappening &h : c->happened) event = event || !h.event.empty();
      const bool quiet = s.connections == 0 && s.lines.empty() && s.info_sent.empty() && c && c->over && event &&
                         c->reported.empty();
      good = good && quiet;
      n += ": " + (c ? std::string(short_name(c->game)) + "'s credit, its game over " +
                           (c->over ? "seen (" + std::to_string(c->over_value) + ")" : std::string("NOT seen")) + ", " +
                           std::to_string(c->happened.size()) + " seen" + (event ? "" : " (NO event)") + ", " +
                           std::to_string(c->reported.size()) + " reported"
                     : std::string("NO credit played")) +
           "; the pipe " + (s.connections ? "WAS opened (" + std::to_string(s.lines.size()) + " lines)" : std::string("never opened")) +
           ", set_info " + (s.info_sent.empty() ? "never called" : "CALLED");
      if (c && !c->problem.empty()) n += " (" + c->problem + ")";
    } else {
      good = good && hellos >= 1 && wrong_hello == 0 && s.info_sent.size() == 1 && info_ok && s.credits.size() == 3;
      n += ": " + std::to_string(hellos) + " hello(s), " + (wrong_hello ? std::to_string(wrong_hello) + " NOT naming " : "all naming ") +
           want + "; set_info given " + (s.info_sent.empty() ? std::string("nothing") : listed(s.info_sent)) +
           (s.info_sent.size() == 1 && info_ok ? "" : " (NOT the session game's id alone)");
      for (const Credit &c : s.credits) {
        const bool own = c.game == s.session;
        n += "; " + std::string(short_name(c.game)) + "'s credit: game over " +
             (c.over ? "with " + std::to_string(c.over_value) : std::string("NOT seen")) + ", the tracker saw " +
             std::to_string(c.happened.size()) + ", " + std::to_string(c.reported.size()) + " reported, " +
             std::to_string(c.to - c.from) + " line(s) on the pipe meanwhile";
        if (!c.problem.empty()) n += " (" + c.problem + ")";
        // An event seen as well as the score (score_1m, the one every list has), so both kinds are tried.
        bool event = false;
        for (const AchHappening &h : c.happened) event = event || !h.event.empty();
        if (!event) n += " (NO event seen)";
        if (!own) {
          const bool quiet = c.reported.empty() && c.to == c.from;
          if (!quiet) n += " (SENT while another game was on the board)";
          good = good && quiet && c.over && event;
          continue;
        }
        // The session game's: each thing reported is on the pipe, in its window, and the pipe has nothing else.
        std::vector<std::pair<std::string, std::pair<uint32_t, int32_t>>> in, want_sent;
        for (size_t k = 0; k < sent.size(); ++k)
          if (sent_at[k] >= c.from && sent_at[k] < c.to) in.push_back(sent[k]);
        for (const AchHappening &h : c.reported)
          want_sent.push_back(h.event.empty() ? std::pair{std::string(), std::pair{h.board, h.value}}
                                              : std::pair{h.event, std::pair{uint32_t{0}, int32_t{0}}});
        std::sort(in.begin(), in.end());
        std::sort(want_sent.begin(), want_sent.end());
        bool board1 = false;
        for (const AchHappening &h : c.reported) board1 = board1 || (h.event.empty() && h.board == 1 && h.value == c.over_value);
        const bool same = in == want_sent && in.size() == sent.size();
        std::string list;
        for (const AchHappening &h : c.reported) list += (list.empty() ? "" : ", ") + what(h);
        n += same ? " (all on the pipe: " + list + ")" : " (the pipe has " + std::to_string(in.size()) + " of them and " +
                                                             std::to_string(sent.size()) + " in all: NOT the same)";
        good = good && c.over && event && board1 && same;
      }
    }
    ok = ok && good;
    note += (note.empty() ? "" : "; AND ") + n;
  }
  // The note once a run: on the first other game reached, not on the second, never on the session game's own menu,
  // and not with no game named (there is none to name; the Records page says how achievements count).
  bool once = true;
  std::string seen;
  for (const Start &s : g.starts) {
    for (size_t i = 0; i < s.credits.size(); ++i) {
      const Credit &c = s.credits[i];
      const bool want = !s.session.empty() && i == 0;
      once = once && (c.note > 0) == want;
      seen += std::string(" ") + short_name(c.game) + (c.note > 0 ? " shown" : " not shown") +
              ((c.note > 0) == want ? "" : " (WRONG)");
    }
    if (s.credits.empty()) once = false;
  }
  note += "; the note that only the session game counts, on reaching each game's title menu:" + seen;
  log.steps.push_back({step, ok && once, "", note});
  if (phase == kSessionIbara) {
    g.said.ok = g.said.ok && once;
    g.said.note += "; the note on reaching each game's title menu:" + seen;
    log.steps.push_back({"ach-other-game-said", g.said.ok, g.said.shot, g.said.note});
  }
  std::vector<std::string> mine = {step};
  if (phase == kSessionIbara) mine.push_back("ach-other-game-said");
  for (const std::string &name : mine) {
    bool there = false;
    for (size_t i = before; i < log.steps.size(); ++i) there = there || log.steps[i].name == name;
    if (!there) log.steps.push_back({name, false, "", "the session's start ended before this step"});
  }
}

// Before each board frame: the presses of the credit driven, and its ships in stock taken away once.
void App::session_inputs() {
  if (!ours(opt_.selftest_phase) || !machine_ || !g.driving || mode_ != Mode::kGame || player_) return;
  if (g.play_from == 0) g.play_from = std::max<uint64_t>(machine_->frame(), game_->coin_ready_frame);
  const uint64_t f = machine_->frame() + 1, coin = g.play_from + kCoinAfter;
  const uint64_t t = f >= coin ? f - coin : 0;
  const bool over = ach_.tracker().game_overs() > 0;
  constexpr B kUsed[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right};
  for (const B b : kUsed) input_.press(b, !over && f >= coin && ach_play_held(b, t));
  // Once the ship is in play: no ships in stock, and the score a touch short of 1,000,000, which all three games' lists
  // have an event for (score_1m): the next points scored fire it, the first life lost ends the credit.
  const GadgetMemory *mem = gadget_memory(game_->id);
  if (!g.poked && mem && mem->lives && mem->score && ach_.tracker().now().playing() && t >= 300) {
    machine_->poke_work_ram(mem->player + mem->lives, 0);
    constexpr uint32_t kNearly = 999000;
    for (uint32_t i = 0; i < 4; ++i)
      machine_->poke_work_ram(mem->player + mem->score + i, static_cast<uint8_t>(kNearly >> (8 * (3 - i))));
    g.poked = true;
  }
}

void App::add_session_steps() {
  auto &S_ = st_->script;
  const int phase = opt_.selftest_phase;
  Start &start = *g.start;
  st_->fast_frames = kFramesPerLoop;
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
  // The title menu of `id`, its art drawn. Its board may still be booting: the credit's presses wait for the frame
  // its coin is taken at, and the boot runs fast-forwarded in play (the note lasts its ten seconds from here).
  auto settled = [this](const std::string &id) {
    return game_ && game_->id == id && mode_ == Mode::kMenu && ui_->page() == Page::kTitle && machine_ && art_.ok();
  };
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(30));

  std::vector<std::string> order;
  if (phase == kSessionNone) {
    order = {"ibara"};
  } else {
    for (const char *id : {"ibara", "ibarablk", "pinkswts"})
      if (start.session != id) order.push_back(id);
    order.push_back(start.session);
  }
  const auto all = games();
  for (size_t gi = 0; gi < order.size(); ++gi) {
    const std::string id = order[gi];
    int card = 0;
    for (size_t i = 0; i < all.size(); ++i)
      if (all[i].id == id) card = static_cast<int>(i);
    // To its title menu through the game select, as a player goes: Back from a title menu to the cards, the card
    // chosen (its set checked, the game started from it).
    S_.push_back([this, id, card, settled] {
      if (settled(id)) return true;  // already there (the game the start opened on)
      if (ui_->page() == Page::kTitle) {
        push_key(window_, SDL_SCANCODE_ESCAPE, true);
        push_key(window_, SDL_SCANCODE_ESCAPE, false);
        return false;
      }
      if (ui_->page() != Page::kGameSelect) return st_->stage_waited(120);  // a game started on a thread's check
      ui_->set_selection(Page::kGameSelect, card);
      push_key(window_, SDL_SCANCODE_RETURN, true);
      push_key(window_, SDL_SCANCODE_RETURN, false);
      return true;
    });
    S_.push_back([this, id, settled] {
      if (settled(id)) return true;
      if (st_->spent_ns() > start_share_ns(renderer_, 200)) return true;  // the credit below says it never came
      return false;
    });
    S_.push_back([this, id] {
      Credit &c = g.start->credits.emplace_back();
      c.game = id;
      if (!game_ || game_->id != id) c.problem = "its title menu was NOT reached";
      return true;
    });
    // A moment on its title menu: the note, if any, eased in.
    S_.push_back(wait(45));
    S_.push_back([this] {
      Credit &c = g.start->credits.back();
      c.note = ui_->session_note_shown();
      c.from = g.launcher->count();
      return true;
    });
    if (phase == kSessionIbara && gi == 0) {
      // ach-other-game-said: the note over Black Label's title menu, then Black Label's Records page, each in both
      // languages. Each picture with the words drawn on it logged: every line inside its panel, none over another's.
      auto said = std::make_shared<std::string>();
      auto good = std::make_shared<bool>(true);
      auto inked = [this](const std::string &file, std::vector<InkBox> &boxes, std::string &note) {
        InkLog &log = ink_log();
        log.boxes.clear();
        log.regions.clear();
        log.on = true;
        const bool wrote = shoot(file, note);
        log.on = false;
        boxes = std::move(log.boxes);
        log.boxes.clear();
        return wrote;
      };
      // The words a language sets for the note, and the glyphs its faces lack for them.
      auto words = [](const std::string &lang, bool records) {
        const std::string keep = language();
        set_language(lang);
        const GameDesc *ibara = game_by_id("ibara"), *blk = game_by_id("ibarablk");
        const bool ja = japanese();
        std::string head = format(tr(S::kSessionOnlyFor), {ja ? ibara->title_ja : ibara->title_en});
        std::string body = format(tr(S::kSessionOtherTile), {ja ? blk->title_ja : blk->title_en});
        set_language(keep);
        return records ? head + (ja ? "" : " ") + body : head + "\n" + body;
      };
      S_.push_back([=, this] {
        // Fully in: wait for the ease.
        if (ui_->session_note_shown() < 0.99f && st_->stage_frames < 600) return false;
        for (const char *lang : {"en", "ja"}) {
          const std::string keep = language();
          set_language(lang);
          std::vector<InkBox> boxes;
          std::string n;
          const std::string file = std::string("ach-other-game-said-") + lang + ".png";
          const bool wrote = inked(file, boxes, n);
          const float shown = ui_->session_note_shown();
          const SDL_FRect panel = ui_->session_note_rect();
          std::string missing;
          for (const Weight w : {Weight::kBold, Weight::kRegular})
            missing += text_.missing_glyphs(words(lang, false), w) + text_.missing_glyphs(tr(S::kRecordsAchievements), w);
          set_language(keep);
          int lines = 0, out = 0, over = 0;
          std::string text;
          for (const InkBox &b : boxes) {
            const bool in_note = b.region == "the session note";
            const SDL_FRect &r = b.ink;
            const bool overlaps = r.x < panel.x + panel.w && r.x + r.w > panel.x && r.y < panel.y + panel.h && r.y + r.h > panel.y;
            if (in_note) {
              ++lines;
              text += b.text + "|";
              out += r.x < panel.x || r.y < panel.y || r.x + r.w > panel.x + panel.w || r.y + r.h > panel.y + panel.h;
            } else if (overlaps) {
              ++over;
            }
          }
          const std::string w = words(lang, false);
          const bool has_head = text.find(w.substr(0, std::min<size_t>(12, w.size()))) != std::string::npos;
          const bool fine = wrote && shown >= 0.99f && missing.empty() && lines >= 3 && out == 0 && over == 0 && has_head &&
                            panel.x >= 0 && panel.y >= 0 && panel.x + panel.w <= 1920 && panel.y + panel.h <= 1080;
          *good = *good && fine;
          *said += std::string(said->empty() ? "" : "; ") + (std::string(lang) == "en" ? "English" : "Japanese") +
                   " note over Black Label's title menu (" + file + "): " + std::to_string(lines) + " lines drawn in its panel" +
                   (out ? ", " + std::to_string(out) + " RUNNING OUT of it" : "") +
                   (over ? ", " + std::to_string(over) + " OTHER words under it" : "") +
                   (missing.empty() ? ", every glyph in the faces" : ", glyphs MISSING: " + missing) +
                   (has_head ? "" : ", its words NOT found") + (shown >= 0.99f ? "" : ", NOT fully shown") + n;
        }
        return true;
      });
      select_entry(3);  // Collection
      S_.push_back(key(SDL_SCANCODE_RETURN));
      S_.push_back(wait(6));
      S_.push_back(key(SDL_SCANCODE_Q));  // round to its last tab, Records
      S_.push_back(wait(60));
      S_.push_back([=, this] {
        const RecordsView v = ach_.view(game_id());
        bool page_ok = ui_->page() == Page::kRecords && v.only_for == "ibara";
        for (const char *lang : {"en", "ja"}) {
          const std::string keep = language();
          set_language(lang);
          std::vector<InkBox> boxes;
          std::string n;
          const std::string file = std::string("ach-other-game-said-records-") + lang + ".png";
          const bool wrote = inked(file, boxes, n);
          const std::string w = words(lang, true);
          const std::string missing = text_.missing_glyphs(w, Weight::kRegular);
          set_language(keep);
          // The note's lines, in order: what they set together is the words (spaces at the breaks aside; not
          // the games' names at the page's top).
          std::string joined;
          for (const InkBox &b : boxes)
            if (b.ink.y > 200 && b.text.size() > 6 && w.find(b.text) != std::string::npos) joined += b.text;
          auto bare = [](std::string s) {
            s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
            return s;
          };
          const bool said_here = bare(joined) == bare(w);
          const bool fine = wrote && said_here && missing.empty();
          page_ok = page_ok && fine;
          *said += std::string("; ") + (std::string(lang) == "en" ? "English" : "Japanese") + " Records page (" + file + ") " +
                   (said_here ? "says \"" + w + "\"" : "does NOT say \"" + w + "\" (drew \"" + joined + "\")") +
                   (missing.empty() ? "" : ", glyphs MISSING: " + missing) + n;
        }
        if (ui_->page() != Page::kRecords) *said += "; NOT on the Records page";
        if (v.only_for != "ibara") *said += "; the page's facts do NOT name Ibara as the session game";
        *good = *good && page_ok;
        g.said.ok = *good;
        g.said.note = *said;
        g.said.shot = "ach-other-game-said-en.png";
        return true;
      });
      S_.push_back(key(SDL_SCANCODE_ESCAPE));
      S_.push_back(wait(20));
    }
    // Play: the credit to its first game over.
    select_entry(0);
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this] {
      if (mode_ != Mode::kGame && st_->stage_frames < 600) return false;
      g.play_from = 0;
      g.poked = false;
      g.fast = false;
      g.driving = mode_ == Mode::kGame;
      ach_.clear_history();
      if (!g.driving) g.start->credits.back().problem = "play did NOT start";
      return true;
    });
    S_.push_back([this] {
      if (!g.driving) return true;
      if (!g.fast) {
        const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
        if (!b.keys.empty()) push_key(window_, SDL_GetScancodeFromName(b.keys[0].c_str()), true);
        g.fast = true;
      }
      const AchTracker &tk = ach_.tracker();
      const uint64_t f = machine_->frame();
      const bool over = tk.game_overs() > 0 && f >= tk.game_over_frame() + 60;
      const bool gave_up = g.play_from && f > g.play_from + kCoinAfter + kGiveUp;
      if (!over && !gave_up && st_->spent_ns() < start_share_ns(renderer_, 215)) return false;
      Credit &c = g.start->credits.back();
      c.happened = ach_.happened();
      c.reported = ach_.reported();
      for (const AchHappening &h : c.happened)
        if (h.event.empty() && h.board == 1 && !c.over) {
          c.over = true;
          c.over_value = h.value;
        }
      if (!over) c.problem += std::string(c.problem.empty() ? "" : ", ") + "no game over in time";
      g.driving = false;
      const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
      if (!b.keys.empty()) push_key(window_, SDL_GetScancodeFromName(b.keys[0].c_str()), false);
      return true;
    });
    // What was sent has reached the pipe: as many events and scores on it since the credit began as the credit reported
    // (the pipe's reader is a thread a busy computer may hold back), and at least 30 loops, for anything sent that should
    // not have been; given up on after a minute, which the step then reports as missing lines.
    S_.push_back([this] {
      if (st_->stage_frames < 30) return false;
      const Credit &c = g.start->credits.back();
      const std::vector<std::string> lines = g.launcher->lines();
      size_t sent = 0;
      for (size_t i = c.from; i < lines.size(); ++i) {
        std::string error;
        const std::optional<json::Value> m = json::parse(lines[i], error);
        const json::Value *t = m ? m->get("t") : nullptr;
        sent += t && (t->string == "event" || t->string == "lboard");
      }
      return sent >= c.reported.size() || st_->stage_waited(60);
    });
    S_.push_back([this] {
      g.start->credits.back().to = g.launcher->count();
      return true;
    });
    // Back to its title menu: the pause menu's Quit to menu.
    S_.push_back(key(SDL_SCANCODE_ESCAPE));
    S_.push_back(wait(6));
    select_entry(6);
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back([this] { return (mode_ == Mode::kMenu && ui_->page() == Page::kTitle) || st_->stage_frames > 600; });
    S_.push_back(wait(20));
  }
  S_.push_back([this] {
    g.start->info_sent = ach_.info_sent();
    g.start->ended = true;
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct SessionSteps;
}  // namespace

template <>
void App::group_steps<SessionSteps>() {
  add_session_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kSessionSelftestFirst && p <= kSessionSelftestLast; }, &App::group_steps<SessionSteps>);
[[maybe_unused]] const bool kSessionIbaraGroup = selftest_group("session-ibara", 230, [](SelftestRun &r) {
  session_selftests(r.log, r.options, r.art, kSessionSelftestFirst);
});
[[maybe_unused]] const bool kSessionBlkGroup = selftest_group("session-blk", 240, [](SelftestRun &r) {
  session_selftests(r.log, r.options, r.art, kSessionSelftestFirst + 1);
});
[[maybe_unused]] const bool kSessionPinkGroup = selftest_group("session-pink", 250, [](SelftestRun &r) {
  session_selftests(r.log, r.options, r.art, kSessionSelftestFirst + 2);
});
[[maybe_unused]] const bool kSessionNoneGroup = selftest_group("session-none", 260, [](SelftestRun &r) {
  session_selftests(r.log, r.options, r.art, kSessionSelftestFirst + 3);
});

}  // namespace

}  // namespace rg
