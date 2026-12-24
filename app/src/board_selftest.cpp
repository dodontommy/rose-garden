// The replay board's self-test (board.h, replay_check.h), the group `board`: no start of the program. The requests go
// over a stand-in transport inside the program (no network); the check plays each game's own credit on boards of its
// own, the three games side by side (Ibara's set is the self-test's; the others' zips are looked for in
// ROSEGARDEN_SELFTEST_ROMS), and once as the command line runs it, a process of this program's.
//
//   board-protocol   every answer the protocol has, for each request: what was asked (method, path, headers, the
//                    share's body and its replay, packed, without its `recorded` line) and what was read of each answer
//   board-session    the address: asked of board.json once, on first use, never before; ROSEGARDEN_BOARD's (plain HTTP
//                    to 127.0.0.1 alone); switched off with its message cut to plain text; a newer format; local
//                    refusals that send nothing; a request cancelled; one out of time
//   board-fuzz       thousands of answers cut short, changed at random or made up: each read as an answer the protocol
//                    gives, with every value bounded, or refused
//   board-unpack     a replay that unpacks past 4 MiB, damaged, cut, with something after it, too long in base64
//   board-strict     foreign and tampered replays refused by the strict reading, and given by the board
//   board-files      shared runs' codes and keys kept and dropped; a fetched run kept apart from the player's replays,
//                    under a name of the program's own
//   board-words      every problem in words of both languages, each its own
//   board-settings-<game>  each setting of Test Mode's settings page changed and saved: the EEPROM no longer factory;
//                    saved unchanged: still factory; the words the table names are those a fresh chip gets
//   board-check-<game>     the game's own credit checked by the command line (ok, the score the game showed, ranked,
//                    its fingerprint, nothing written to its data folder); the same with its score changed, a press
//                    changed (differs), begun from an EEPROM with a setting changed in Test Mode (not ranked); its
//                    file spelled otherwise (the same fingerprint)
//   board-check-cannot-judge  the command line given another game's set (exit 2), no set, a file that is no replay
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "ach_tracker.h"
#include "app.h"
#include "board.h"
#include "data_dir.h"
#include "hud.h"
#include "json.h"
#include "machine_engine.h"
#include "miniz.h"
#include "release_check.h"
#include "replay.h"
#include "replay_check.h"
#include "romset.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "strings.h"
#include "update.h"
#include "utf8.h"

namespace rg {
namespace {

using B = ibara::Button;
using Clock = std::chrono::steady_clock;
using Outcome = http::Response::Outcome;

const ibara::RtcTime kClock = {2026, 12, 18, 6, 12, 0, 0};  // the self-test's, so a run repeats

// ---------------------------------------------------------------------------------------------------------------
// What a step found

struct Tally {
  int checks = 0, failed = 0;
  std::string first_bad;
  void expect(bool ok, const std::string &what) {
    ++checks;
    if (!ok) {
      if (failed < 3) first_bad += (failed ? " | " : "") + what;
      ++failed;
    }
  }
  bool ok() const { return failed == 0 && checks > 0; }
  std::string summary(const std::string &note) const {
    return (failed ? std::to_string(failed) + " of " + std::to_string(checks) + " checks failed: " +
                         first_bad + "; "
                   : std::to_string(checks) + " checks; ") +
           note;
  }
};

http::Response answer(int status, std::string body) {
  http::Response r;
  r.outcome = Outcome::kAnswered;
  r.status = status;
  r.body = std::move(body);
  return r;
}

http::Response no_answer(Outcome o) {
  http::Response r;
  r.outcome = o;
  return r;
}

// The stand-in transport: answers from a function of the request; keeps every request it was given. What it holds is
// shared with the transport it gives, so a request still under way on its thread (one cancelled, out of time or
// dropped) outlives the stand-in safely.
struct Stand {
  struct Inner {
    std::mutex m;
    std::vector<http::Request> seen;
    std::function<http::Response(const http::Request &)> reply;
  };
  std::shared_ptr<Inner> in = std::make_shared<Inner>();
  // Set before the first request (its thread reads it).
  void answers(std::function<http::Response(const http::Request &)> f) {
    std::lock_guard<std::mutex> lock(in->m);
    in->reply = std::move(f);
  }
  http::Transport transport() {
    return [in = in](const http::Request &q) {
      std::function<http::Response(const http::Request &)> f;
      {
        std::lock_guard<std::mutex> lock(in->m);
        in->seen.push_back(q);
        in->seen.back().cancel = nullptr;
        f = in->reply;
      }
      // What the real transport would refuse before sending anything (http::fetch), refused here too: the board's
      // requests are checked to be ones it can send.
      if (!http::parse_url(q.url, q.allow_local_plain) ||
          (q.method != "GET" && q.method != "POST" && q.method != "DELETE"))
        return no_answer(Outcome::kBadUrl);
      return f ? f(q) : no_answer(Outcome::kOffline);
    };
  }
  size_t count() {
    std::lock_guard<std::mutex> lock(in->m);
    return in->seen.size();
  }
  http::Request last() {
    std::lock_guard<std::mutex> lock(in->m);
    return in->seen.empty() ? http::Request{} : in->seen.back();
  }
  void clear() {
    std::lock_guard<std::mutex> lock(in->m);
    in->seen.clear();
  }
};

BoardResult wait(BoardJob &job, int most_ms = 10000) {
  const auto until = Clock::now() + std::chrono::milliseconds(most_ms);
  while (Clock::now() < until) {
    if (std::optional<BoardResult> r = job.take()) return *r;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  BoardResult r;
  r.problem = BoardProblem::kTimedOut;
  r.status = -1;  // the self-test's own wait ran out
  return r;
}

std::string header(const http::Request &q, const std::string &name) {
  for (const auto &[n, v] : q.headers)
    if (n == name) return v;
  return {};
}

std::string name_of(BoardProblem p) { return board_problem_name(p); }

constexpr const char *kConfig = R"({"format": 1, "url": "https://board.test/base/", "message": ""})";
constexpr const char *kAddress = "https://board.test/base";

std::string run_json(const std::string &code, const std::string &game, const std::string &state,
                     const std::string &replay_packed, long long score = 123450) {
  const bool checked = state == "checked";
  std::string s = "{\"code\":\"" + code + "\",\"game\":\"" + game + "\",\"name\":\"Ro se-1\",\"state\":\"" + state +
                  "\",\"listed\":true,\"score\":" + (checked ? std::to_string(score) : "null") +
                  ",\"stage\":" + (checked ? "2" : "null") + ",\"continues\":" + (checked ? "1" : "null") +
                  ",\"frames\":" + (checked ? "6000" : "null") + ",\"shared\":\"2026-12-23\"";
  if (!replay_packed.empty()) s += ",\"replay\":\"" + replay_packed + "\"";
  return s + "}";
}

std::string list_json(const std::string &game, int n, bool more) {
  std::string s = "{\"runs\":[";
  for (int i = 0; i < n; ++i) {
    std::string code = "ABCDEFG";
    code += kBoardCodeAlphabet[i % 31];
    s += (i ? "," : "") + run_json(code, game, i % 3 == 0 ? "waiting" : i % 3 == 1 ? "checked" : "failed", "");
  }
  return s + "],\"more\":" + (more ? "true" : "false") + "}";
}

// ---------------------------------------------------------------------------------------------------------------
// Each game's credits

// How the game's Test Mode reaches its settings page and saves (findings.md, "Each game's settings in the EEPROM"):
// Test is held at `test_at`; `enter_downs` presses of down and the shot open the settings page; on it each setting is a
// row (down moves, right changes), `rows` of them, and the shot on `save_row` then Start twice saves.
struct TestMenu {
  const char *game;
  const char *short_name;
  uint64_t test_at;
  int enter_downs, rows, save_row;
  int credit_row;  // the setting changed for the credit begun from a changed EEPROM
};
constexpr TestMenu kMenus[] = {
    {"ibara", "ibara", 1300, 4, 11, 12, 6},     // difficulty1
    {"ibarablk", "blk", 1300, 4, 10, 11, 6},    // difficulty
    {"pinkswts", "pink", 1300, 1, 11, 12, 6},
};

constexpr uint64_t kCoinAt = 1500;
constexpr uint64_t kCreditFrames = 6000;  // from power-on: the first stage well under way

struct Taps {
  struct Tap {
    uint64_t frame;
    B button;
  };
  std::vector<Tap> taps;
  uint64_t at = 0;
  void tap(B b, uint64_t gap = 20) {
    at += gap;
    taps.push_back({at, b});
  }
};

// Runs the machine to frame `to`, pressing each tap for 4 frames.
void run_taps(ibara::Machine &m, const Taps &t, uint64_t to) {
  while (m.frame() < to) {
    const uint64_t f = m.frame() + 1;
    for (int i = 0; i < kButtons; ++i) m.set_button(static_cast<B>(i), false);
    for (const Taps::Tap &x : t.taps)
      if (f >= x.frame && f < x.frame + 4) m.set_button(x.button, true);
    m.run_frame();
  }
}

struct GameRun {
  const GameDesc *game = nullptr;
  const TestMenu *menu = nullptr;
  std::filesystem::path set, dir;
  std::string skipped, problem;
  std::unique_ptr<ibara::Roms> roms;
  // Settings.
  Tally settings;
  std::string settings_note;
  Eeprom changed{};  // the EEPROM Test Mode saved with credit_row's setting changed
  bool have_changed = false;
  // Credits and their checks.
  Replay plain;  // the game's own credit, as recorded
  std::filesystem::path plain_file;
  long long hud_plain = -1;  // the score the game showed at its end
  int cont_plain = 0;        // the continues the tracker saw as it was recorded
  Eeprom after_plain{};      // the EEPROM the credit left
  bool have_plain = false;
  std::promise<void> plain_ready;
  Tally check;
  std::string check_note;
};

std::unique_ptr<ibara::Roms> load_roms(const std::filesystem::path &set, const GameDesc &g, std::string &problem) {
  RomSetResult r = read_rom_set(set, &g);
  if (!r.problems.empty()) {
    problem = "its set could not be read: " + describe(r.problems);
    return nullptr;
  }
  const ibara::Game *mg = ibara::find_game(g.mame_set);
  if (!mg) {
    problem = "the machine does not know it";
    return nullptr;
  }
  try {
    return std::make_unique<ibara::Roms>(ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]),
                                                                 std::move(r.files.data[2]), r.files.data[3], *mg));
  } catch (const ibara::RomError &e) {
    problem = e.what();
    return nullptr;
  }
}

std::string words_note(const Eeprom &a, const Eeprom &b) {
  std::string s;
  for (size_t i = 0; i < a.size(); ++i)
    if (a[i] != b[i]) {
      char w[32];
      std::snprintf(w, sizeof w, "%s[%zu] %04x>%04x", s.empty() ? "" : " ", i, a[i], b[i]);
      s += w;
    }
  return s.empty() ? "nothing" : s;
}

// Every setting changed in Test Mode and saved, from one state on the settings page.
void test_settings(GameRun &g) {
  const TestMenu &menu = *g.menu;
  ibara::Machine m(*g.roms, kClock);
  m.set_cpu_timing(ibara::Machine::CpuTiming::cache);
  ibara::recomp::use_recompiler(m);
  Taps open;
  open.at = menu.test_at;
  open.taps.push_back({menu.test_at, B::test});
  open.at += 130;
  for (int i = 0; i < menu.enter_downs; ++i) open.tap(B::p1_down, 30);
  open.tap(B::p1_b1, 40);
  const uint64_t on_page = open.at + 100;
  run_taps(m, open, on_page);
  const Eeprom booted = m.eeprom();
  const std::vector<uint8_t> state = m.save_state();
  size_t first = 0, count = 0;
  const uint16_t *factory = nullptr;
  g.settings.expect(settings_words(g.game->id, first, count, factory), "the table knows the game's settings");
  if (!factory) return;
  bool table_same = true;
  for (size_t i = 0; i < count; ++i) table_same = table_same && booted[first + i] == factory[i];
  g.settings.expect(table_same, "the table's factory words are those a fresh chip gets");
  g.settings.expect(factory_settings(g.game->id, booted), "the booted EEPROM is factory");
  Eeprom fresh;
  fresh.fill(0xFFFF);
  g.settings.expect(factory_settings(g.game->id, fresh), "a fresh chip is factory");
  auto save_after = [&](int row, bool change) {
    m.load_state(state);
    Taps t;
    t.at = m.frame();
    for (int i = 0; i < row; ++i) t.tap(B::p1_down);
    if (change) t.tap(B::p1_right);
    for (int i = row; i < menu.save_row; ++i) t.tap(B::p1_down);
    t.tap(B::p1_b1, 30);
    t.tap(B::start1, 40);
    t.tap(B::start1, 40);
    run_taps(m, t, t.at + 200);
    return m.eeprom();
  };
  const Eeprom unchanged = save_after(0, false);
  g.settings.expect(factory_settings(g.game->id, unchanged), "saved unchanged, it is still factory");
  std::string note = "saved unchanged: " + words_note(booted, unchanged) + "; ";
  int caught = 0;
  for (int row = 0; row < menu.rows; ++row) {
    const Eeprom e = save_after(row, true);
    const bool written = e != booted;
    const bool seen = !factory_settings(g.game->id, e);
    g.settings.expect(written, "row " + std::to_string(row) + " changed and saved writes the EEPROM");
    g.settings.expect(seen, "row " + std::to_string(row) + " changed is no longer factory");
    caught += written && seen;
    note += "row " + std::to_string(row) + ": " + words_note(booted, e) + "; ";
    if (row == menu.credit_row) {
      g.changed = e;
      g.have_changed = written;
    }
  }
  g.settings_note = std::string(g.game->title_en) + ": " + std::to_string(caught) + " of " +
                    std::to_string(menu.rows) + " settings changed in Test Mode caught; " + note;
}

// A credit from power-on with the EEPROM `start`: the achievements' presses from the coin, a coin and Start every 180
// frames (a continue whenever it is offered), recorded as the program records one.
Replay record_credit(const ibara::Roms &roms, const std::string &game, const Eeprom &start, long long &hud_score,
                     int &continues_seen, Eeprom *after = nullptr) {
  ibara::Machine m(roms, kClock);
  m.set_cpu_timing(ibara::Machine::CpuTiming::cache);
  ibara::recomp::use_recompiler(m);
  m.set_eeprom(start);
  Replay rec;
  rec.begin(game, kClock, m.eeprom());
  rec.cpu_timing = m.cpu_timing();
  AchTracker tracker;
  tracker.reset(game);
  std::vector<AchHappening> happened;
  while (m.frame() < kCreditFrames) {
    const uint64_t f = m.frame() + 1;
    for (const B b : {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right}) {
      bool down = f >= kCoinAt && ach_play_held(b, f - kCoinAt);
      if (f >= kCoinAt && b == B::coin1) down = down || (f % 180 >= 51 && f % 180 < 55);
      if (f >= kCoinAt && b == B::start1) down = down || (f % 180 >= 57 && f % 180 < 59);
      m.set_button(b, down);
    }
    rec.note(m);
    m.run_frame();
    happened.clear();
    tracker.after_frame(m, happened);
  }
  continues_seen = tracker.continues();
  if (after) *after = m.eeprom();
  rec.recorded = "2026-12-18T06:12:00";
  const HudText hud = find_hud(m.work_ram());
  if (!hud.stage.empty()) rec.stage = hud.stage;
  rec.score = hud.found ? hud.score1 : -1;
  hud_score = rec.score;
  rec.end_ram = m.ram_crc();
  rec.end_picture = m.picture_crc();
  return rec;
}

// The check as the command line runs it: a process of this program's, its stdout and exit code; RECOMPLAUNCHER_DATA
// pointed at `data`, which the check must leave as it is.
int run_check(const std::filesystem::path &set, const std::filesystem::path &file, const std::filesystem::path &data,
              std::string &out, std::string &error) {
  out.clear();
  const std::string exe = path_to_utf8(this_program()), set_s = path_to_utf8(set), file_s = path_to_utf8(file),
                    data_s = path_to_utf8(data);
  const char *args[] = {exe.c_str(), "--game", set_s.c_str(), "--check-replay", file_s.c_str(), nullptr};
  SDL_Environment *env = SDL_CreateEnvironment(true);
  if (env) SDL_SetEnvironmentVariable(env, "RECOMPLAUNCHER_DATA", data_s.c_str(), true);
  SDL_PropertiesID p = SDL_CreateProperties();
  SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, const_cast<char **>(args));
  if (env) SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
  SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
  SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
  SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
  SDL_Process *proc = SDL_CreateProcessWithProperties(p);
  SDL_DestroyProperties(p);
  if (env) SDL_DestroyEnvironment(env);
  if (!proc) {
    error = std::string("the check could not be started: ") + SDL_GetError();
    return -1;
  }
  size_t size = 0;
  int code = -1;
  void *data_read = SDL_ReadProcess(proc, &size, &code);
  if (data_read) {
    out.assign(static_cast<const char *>(data_read), size);
    SDL_free(data_read);
  }
  SDL_DestroyProcess(proc);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return code;
}

bool folder_empty(const std::filesystem::path &d) {
  std::error_code ec;
  return std::filesystem::is_empty(d, ec) && !ec;
}

std::string text_of(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void write_text(const std::filesystem::path &p, const std::string &s) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << s;
}

// The file spelled otherwise: comments everywhere, its head's lines in reverse order, spaces about each `=`, hex in
// capitals, its [[input]] blocks in reverse order.
std::string respelled(const std::string &text) {
  std::vector<std::string> head;
  std::vector<std::string> blocks;
  std::istringstream in(text);
  std::string line, block;
  bool inputs = false;
  while (std::getline(in, line)) {
    if (line.rfind("#", 0) == 0) continue;
    if (line == "[[input]]") {
      if (inputs) blocks.push_back(block);
      inputs = true;
      block = "[[input]]\n# a press\n";
      continue;
    }
    const size_t eq = line.find(" = ");
    std::string spaced = eq == std::string::npos ? line : line.substr(0, eq) + "   =    " + line.substr(eq + 3);
    if (spaced.find("crc") != std::string::npos || spaced.rfind("eeprom", 0) == 0)
      for (char &c : spaced)
        if (c >= 'a' && c <= 'f' && spaced.find('=') < static_cast<size_t>(&c - spaced.data())) c = c - 'a' + 'A';
    if (inputs)
      block += spaced + "\n";
    else
      head.push_back(spaced);
  }
  if (inputs) blocks.push_back(block);
  std::string out = "# spelled otherwise\n";
  for (auto it = head.rbegin(); it != head.rend(); ++it) out += *it + "\n   # a comment\n";
  for (auto it = blocks.rbegin(); it != blocks.rend(); ++it) out += *it;
  return out;
}

// A press of the credit changed: its first coin made a move, which the attract screen ignores. The credit then begins
// a coin later, and every press after it meets the game three seconds later than it did: a run whose score and
// continues still match is as unlikely as a credit played twice the same way by hand. (A single move changed in play
// was tried first: the game often comes back to the same score, as a player's credit would, and the check rightly
// finds that ok; it proves nothing about the check.)
bool change_a_press(Replay &r) {
  for (ReplayInput &in : r.inputs)
    if (in.button == B::coin1 && in.frame >= kCoinAt) {
      in.button = B::p1_left;
      return true;
    }
  return false;
}

// The first `frames` of a run, its presses cut there, the end not yet known.
Replay cut_run(const Replay &r, uint64_t frames) {
  Replay out = r;
  out.frames = frames;
  out.inputs.clear();
  for (const ReplayInput &in : r.inputs) {
    if (in.frame >= frames) continue;
    ReplayInput c = in;
    c.hold = std::min<uint64_t>(c.hold, frames - c.frame);
    out.inputs.push_back(c);
  }
  return out;
}

// `r` judged with the end it plays to written in (as recording it would have): the verdict on a run that ends as it
// says, so what is judged is the rest (ranked).
ReplayVerdict judged_as_played(Replay r, const ibara::Roms &roms) {
  const ReplayVerdict first = judge_replay(r, roms);
  r.end_ram = first.end_ram;
  r.end_picture = first.end_picture;
  r.score = first.score;
  return judge_replay(r, roms);
}

// The game's own credit from a fresh chip, recorded and written as the program writes a replay.
void record_plain(GameRun &g) {
  Eeprom fresh;
  fresh.fill(0xFFFF);
  g.plain = record_credit(*g.roms, g.game->id, fresh, g.hud_plain, g.cont_plain, &g.after_plain);
  const std::vector<uint32_t> picture(static_cast<size_t>(240) * 320);
  if (std::string e = save_replay(g.dir, g.plain, picture, g.plain_file); !e.empty()) {
    g.problem = "the credit's replay could not be written: " + e;
    return;
  }
  g.have_plain = true;
}

// The credit checked: by the command line, and on boards of this process's changed, side by side.
void check_game(GameRun &g, const std::filesystem::path &root) {
  const std::string id = g.game->id;
  const Replay &plain = g.plain;
  std::string note = std::string(g.game->title_en) + ": a credit of " + std::to_string(plain.frames) +
                     " frames, the game showed " + std::to_string(g.hud_plain) + " and " +
                     std::to_string(g.cont_plain) + " continues; ";
  const std::filesystem::path untouched = root / ("data-" + std::string(g.menu->short_name));
  std::error_code ec;
  std::filesystem::create_directories(untouched, ec);
  // The command line, on the file the program wrote.
  std::string out, error;
  double seconds = 0;
  auto by_command = std::async(std::launch::async, [&] {
    const auto t0 = Clock::now();
    const int code = run_check(g.set, g.plain_file, untouched, out, error);
    seconds = std::chrono::duration<double>(Clock::now() - t0).count();
    return code;
  });
  // Its score changed; a press changed; marked Casual; begun from an EEPROM with a setting changed in Test Mode.
  Replay scored = plain, pressed = plain, casual = plain;
  scored.score += 10;
  const bool changed_press = change_a_press(pressed);
  casual.casual = true;
  auto judged = [&](const Replay &r) { return std::async(std::launch::async, [&r, &g] { return judge_replay(r, *g.roms); }); };
  auto f_scored = judged(scored), f_pressed = judged(pressed), f_casual = judged(casual);
  Replay set_changed;
  auto f_changed = std::async(std::launch::async, [&] {
    long long hud = -1;
    int cont = 0;
    if (!g.have_changed) return ReplayVerdict{};
    set_changed = record_credit(*g.roms, id, g.changed, hud, cont);
    return judge_replay(set_changed, *g.roms);
  });
  // Test pressed inside a run that begins from a fresh chip (Test Mode could change a setting there): the first half of
  // the credit, without and with a press of Test near its end. Once, on Ibara's credit: the rule is no game's own.
  constexpr uint64_t kHalf = kCreditFrames / 2;
  Replay half = cut_run(plain, kHalf), tested = half;
  tested.inputs.push_back({kHalf - 30, B::test, 4});
  const bool test_case = id == "ibara";
  auto f_half = std::async(std::launch::async, [&] { return test_case ? judged_as_played(half, *g.roms) : ReplayVerdict{}; });
  auto f_tested =
      std::async(std::launch::async, [&] { return test_case ? judged_as_played(tested, *g.roms) : ReplayVerdict{}; });
  const int code = by_command.get();
  std::string err;
  const std::optional<json::Value> v = json::parse(out, err);
  const json::Value *score = v ? v->get("score") : nullptr, *stage = v ? v->get("stage") : nullptr,
                    *cont = v ? v->get("continues") : nullptr, *frames = v ? v->get("frames") : nullptr,
                    *ranked = v ? v->get("ranked") : nullptr;
  g.check.expect(code == 0, "the check exits 0 on the credit (" + std::to_string(code) + error + ")");
  g.check.expect(out.find('\n') == std::string::npos && v && v->is(json::Value::Type::kObject),
                 "the check prints one line of JSON: " + out);
  g.check.expect(v && v->str("result") == "ok", "the check finds the credit ok: " + out);
  g.check.expect(score && score->number == static_cast<double>(g.hud_plain) && g.hud_plain > 0,
                 "the check's score is the one the game showed");
  g.check.expect(frames && frames->number == static_cast<double>(plain.frames), "the check's frames are the run's");
  g.check.expect(stage && stage->number >= 1, "the check's stage is at least the first");
  g.check.expect(cont && cont->number == g.cont_plain, "the check's continues are the credit's");
  g.check.expect(ranked && ranked->is(json::Value::Type::kBool) && ranked->boolean,
                 "a plain credit from a fresh chip is ranked");
  g.check.expect(v && v->str("fingerprint") == replay_fingerprint(plain) && v->str("fingerprint").size() == 64,
                 "the check's fingerprint is the run's");
  g.check.expect(folder_empty(untouched), "the check wrote nothing to its data folder");
  // The board's own EEPROM after a credit (scores, bookkeeping) still holds the factory settings: a run begun from a
  // player's saved EEPROM is ranked as one from a fresh chip.
  const bool still_factory = factory_settings(id, g.after_plain);
  g.check.expect(still_factory, "the EEPROM a credit leaves is still factory");
  Eeprom booted_words{};
  booted_words.fill(0xFFFF);
  note += std::string("the EEPROM the credit left ") + (still_factory ? "is" : "is NOT") + " factory (" +
          words_note(booted_words, g.after_plain).substr(0, 160) + "...); ";
  char took[32];
  std::snprintf(took, sizeof took, "%.1f", seconds);
  note += std::string("the command line in ") + took + " s: " + out + "; ";
  // The file spelled otherwise, and in the board's packed form: the same run.
  Replay back;
  const std::filesystem::path other_file = g.dir / "respelled.toml", packed_file = g.dir / "packed.txt";
  write_text(other_file, respelled(text_of(g.plain_file)));
  const std::string why = read_checked_replay(other_file, back);
  g.check.expect(why.empty() && replay_fingerprint(back) == replay_fingerprint(plain),
                 "the file spelled otherwise has the same fingerprint" + (why.empty() ? "" : ": " + why));
  const std::optional<std::string> packed = board_pack(board_shared_text(plain));
  write_text(packed_file, packed ? *packed + "\n" : "");
  const std::string why_packed = read_checked_replay(packed_file, back);
  g.check.expect(packed && why_packed.empty() && replay_fingerprint(back) == replay_fingerprint(plain),
                 "the board's packed form reads as the same run");
  const ReplayVerdict vs = f_scored.get();
  g.check.expect(vs.result == ReplayVerdict::Result::kDiffers, "a changed score differs: " + verdict_json(vs));
  g.check.expect(replay_fingerprint(scored) != replay_fingerprint(plain), "a changed score changes the fingerprint");
  const ReplayVerdict vp = f_pressed.get();
  g.check.expect(changed_press, "the credit has a move to change");
  g.check.expect(vp.result == ReplayVerdict::Result::kDiffers, "a changed press differs: " + verdict_json(vp));
  g.check.expect(replay_fingerprint(pressed) != replay_fingerprint(plain), "a changed press changes the fingerprint");
  const ReplayVerdict vcas = f_casual.get();
  g.check.expect(vcas.result == ReplayVerdict::Result::kOk && !vcas.ranked && vcas.p1_played && !vcas.p2_played,
                 "the credit marked Casual plays the same and is not ranked: " + verdict_json(vcas));
  g.check.expect(replay_fingerprint(casual) == replay_fingerprint(plain), "the Casual mark is not part of the run");
  const ReplayVerdict vc = f_changed.get();
  g.check.expect(g.have_changed, "Test Mode saved a changed setting to begin a credit from");
  if (g.have_changed)
    g.check.expect(vc.result == ReplayVerdict::Result::kOk && !vc.ranked && !vc.factory && vc.p1_played,
                   "a credit begun from a changed setting is ok, not ranked: " + verdict_json(vc));
  const ReplayVerdict vh = f_half.get(), vt = f_tested.get();
  if (test_case) {
    g.check.expect(vh.result == ReplayVerdict::Result::kOk && vh.ranked && vh.p1_played && !vh.test_pressed,
                   "the credit's first half is ok and ranked: " + verdict_json(vh));
    g.check.expect(vt.result == ReplayVerdict::Result::kOk && vt.test_pressed && vt.factory && !vt.ranked,
                   "the same half with Test pressed in it is ok, begun factory, and not ranked: " + verdict_json(vt));
  }
  note += "changed score: " + verdict_json(vs) + "; changed press: " + verdict_json(vp) + "; Casual: " +
          verdict_json(vcas) + "; begun from a changed setting: " + verdict_json(vc);
  if (test_case) note += "; half the credit: " + verdict_json(vh) + "; with Test pressed: " + verdict_json(vt);
  g.check_note = note;
}

// ---------------------------------------------------------------------------------------------------------------
// The requests

void protocol_steps(SelftestLog &log, const Replay &credit, const std::filesystem::path &root) {
  Tally proto, session, fuzz, unpack, strict, files, words;
  std::string proto_note, session_note, fuzz_note, unpack_note, strict_note, files_note, words_note_text;
  const std::string packed = board_pack(board_shared_text(credit)).value_or("");
  proto.expect(!packed.empty(), "the credit packs");
  Stand stand;
  // board.json, then the request's own answer.
  std::function<http::Response(const http::Request &)> own;
  stand.answers([&](const http::Request &q) {
    if (q.url == kBoardConfigUrl) return answer(200, kConfig);
    return own ? own(q) : no_answer(Outcome::kOffline);
  });
  Board board(stand.transport(), std::nullopt, false);
  // The environment of the gate may name a board: this Board was given none, so it asks board.json.
  session.expect(stand.count() == 0, "nothing is asked when the board is made");
  board.set_time_limit(std::chrono::milliseconds(5000));

  // Share: every answer.
  struct ShareCase {
    int status;
    std::string body;
    BoardProblem want;
  };
  const std::vector<ShareCase> shares = {
      {201, R"({"code":"ABCD2345","delete_key":"k3y_-Z9"})", BoardProblem::kNone},
      {400, R"({"error":"bad_request"})", BoardProblem::kBadRequest},
      {403, R"({"error":"name_blocked"})", BoardProblem::kNameBlocked},
      {409, R"({"error":"already_shared","code":"WXYZ6789"})", BoardProblem::kAlreadyShared},
      {413, R"({"error":"too_big"})", BoardProblem::kTooBig},
      {429, R"({"error":"too_many"})", BoardProblem::kTooMany},
      {503, R"({"error":"closed"})", BoardProblem::kClosed},
      {500, R"({"error":"exploded"})", BoardProblem::kServerError},
      {502, "<html>bad gateway</html>", BoardProblem::kServerError},
      {409, R"({"error":"already_shared"})", BoardProblem::kNonsense},  // no code with it
      {404, R"({"error":"too_big"})", BoardProblem::kNonsense},         // a word at another status
      {403, R"({"error":"wrong_key"})", BoardProblem::kNonsense},       // a word this request cannot have
      {201, R"({"code":"abcd2345","delete_key":"k"})", BoardProblem::kNonsense},  // a code not as the board writes it
      {201, R"({"code":"ABCD2345","delete_key":"a b"})", BoardProblem::kNonsense},
      {200, R"({"code":"ABCD2345","delete_key":"k"})", BoardProblem::kNonsense},  // 200 is not 201
      {302, "", BoardProblem::kNonsense},  // a redirect is not followed
  };
  for (const ShareCase &c : shares) {
    own = [&](const http::Request &) { return answer(c.status, c.body); };
    BoardJob job = board.share(credit.game, "Ro se-1", credit);
    const BoardResult r = wait(job);
    proto.expect(r.problem == c.want, "share answered " + std::to_string(c.status) + " " + c.body + " reads as " +
                                          name_of(r.problem) + ", not " + name_of(c.want));
    if (c.want == BoardProblem::kNone) proto.expect(r.code == "ABCD2345" && r.delete_key == "k3y_-Z9", "share's code and key");
    if (c.want == BoardProblem::kAlreadyShared) proto.expect(r.code == "WXYZ6789", "already_shared's code");
  }
  // What a share sends.
  {
    own = [&](const http::Request &) { return answer(201, R"({"code":"ABCD2345","delete_key":"k"})"); };
    stand.clear();
    BoardJob job = board.share(credit.game, "Ro se-1", credit);
    wait(job);
    const http::Request q = stand.last();
    proto.expect(stand.count() == 1, "a share is one request once the address is known");
    proto.expect(q.method == "POST" && q.url == std::string(kAddress) + "/v1/runs", "a share POSTs /v1/runs: " + q.url);
    proto.expect(!q.follow_redirects, "no redirects followed");
    proto.expect(header(q, "Content-Type").rfind("application/json", 0) == 0, "a share says it sends JSON");
    proto.expect(header(q, "Cookie").empty() && header(q, "Authorization").empty(), "no cookies, no credentials");
    std::string err;
    const std::optional<json::Value> body = json::parse(q.body, err);
    proto.expect(body && body->get("format") && body->get("format")->number == 1 && body->str("game") == credit.game &&
                     body->str("name") == "Ro se-1" && body->str("version") == program_version(),
                 "the share's body: format, game, name, version");
    std::string text;
    const BoardProblem up = body ? board_unpack(body->str("replay"), text) : BoardProblem::kBadReplay;
    proto.expect(up == BoardProblem::kNone && text == board_shared_text(credit), "the share's replay unpacks to the file's text");
    proto.expect(text.find("recorded") == std::string::npos && !credit.recorded.empty() &&
                     replay_text(credit, false).find("recorded") != std::string::npos,
                 "the shared text has no `recorded` line, the file has one");
    Replay back;
    proto.expect(strict_replay(text, back).empty() && replay_fingerprint(back) == replay_fingerprint(credit),
                 "the shared text is the same run");
    proto_note += "a share sends " + std::to_string(q.body.size()) + " bytes (the credit's text " +
                  std::to_string(text.size()) + "); ";
  }
  proto.expect(http::user_agent() == std::string("RoseGarden/") + program_version(), "the User-Agent");
  // Open: every answer.
  {
    struct OpenCase {
      int status;
      std::string body;
      BoardProblem want;
    };
    const std::vector<OpenCase> opens = {
        {200, run_json("ABCD2345", credit.game, "checked", packed), BoardProblem::kNone},
        {200, run_json("ABCD2345", credit.game, "waiting", packed), BoardProblem::kNone},
        {200, run_json("ABCD2345", credit.game, "failed", packed), BoardProblem::kNone},
        {404, R"({"error":"not_found"})", BoardProblem::kNotFound},
        {429, R"({"error":"too_many"})", BoardProblem::kTooMany},
        {200, run_json("ABCD2346", credit.game, "checked", packed), BoardProblem::kNonsense},  // another code
        {200, run_json("ABCD2345", credit.game == "ibara" ? "pinkswts" : "ibara", "checked", packed),
         BoardProblem::kOtherGame},
        {200, run_json("ABCD2345", credit.game, "checked", packed, -5), BoardProblem::kNonsense},
        {200, run_json("ABCD2345", credit.game, "checked", packed, 100000000000LL), BoardProblem::kNonsense},
        {200, run_json("ABCD2345", credit.game, "checked", "AAAA"), BoardProblem::kBadReplay},
        {200, run_json("ABCD2345", credit.game, "maybe", packed), BoardProblem::kNonsense},
        {200, "[]", BoardProblem::kNonsense},
        {200, "", BoardProblem::kNonsense},
    };
    for (const OpenCase &c : opens) {
      own = [&](const http::Request &) { return answer(c.status, c.body); };
      BoardJob job = board.open("abcd-2345");
      const BoardResult r = wait(job);
      proto.expect(r.problem == c.want, "open answered " + std::to_string(c.status) + " " + c.body.substr(0, 90) +
                                            " reads as " + name_of(r.problem) + ", not " + name_of(c.want));
      if (r.ok()) {
        const bool checked = r.run.state == "checked";
        proto.expect(r.run.code == "ABCD2345" && r.run.name == "Ro se-1" && r.run.shared == "2026-12-23" &&
                         r.run.listed && r.run.score.has_value() == checked && r.run.frames.has_value() == checked &&
                         (!checked || (*r.run.score == 123450 && *r.run.stage == 2 && *r.run.continues == 1)),
                     "open reads the run's fields (" + r.run.state + ")");
        proto.expect(replay_fingerprint(r.run.replay) == replay_fingerprint(credit), "open's replay is the run shared");
      }
    }
    own = [&](const http::Request &) { return answer(200, run_json("ABCD2345", credit.game, "checked", packed)); };
    stand.clear();
    BoardJob job = board.open(" ab cd-2345 ");
    wait(job);
    proto.expect(stand.last().method == "GET" && stand.last().url == std::string(kAddress) + "/v1/runs/ABCD2345",
                 "a code typed in lower case with spaces and dashes asks for it as the board writes it: " +
                     stand.last().url);
  }
  // Lists.
  {
    const std::vector<std::tuple<int, std::string, BoardProblem>> lists = {
        {200, list_json(credit.game, 20, true), BoardProblem::kNone},
        {200, list_json(credit.game, 0, false), BoardProblem::kNone},
        {200, list_json(credit.game, 21, true), BoardProblem::kNonsense},
        {200, list_json(credit.game == "ibara" ? "ibarablk" : "ibara", 3, false), BoardProblem::kOtherGame},
        {200, R"({"runs":[],"more":"yes"})", BoardProblem::kNonsense},
        {503, R"({"error":"closed"})", BoardProblem::kClosed},
    };
    for (const auto &[status, body, want] : lists) {
      own = [&, status = status, body = body](const http::Request &) { return answer(status, body); };
      for (const BoardList which : {BoardList::kTop, BoardList::kNew}) {
        stand.clear();
        BoardJob job = board.list(credit.game, which, 3);
        const BoardResult r = wait(job);
        proto.expect(r.problem == want, "a list answered " + std::to_string(status) + " " + body.substr(0, 60) +
                                            " reads as " + name_of(r.problem));
        const std::string path = std::string(kAddress) + "/v1/games/" + credit.game +
                                 (which == BoardList::kTop ? "/top" : "/new") + "?page=3";
        proto.expect(stand.last().url == path, "a list asks " + path + ", not " + stand.last().url);
        if (want == BoardProblem::kNone && body.find("\"more\":true") != std::string::npos)
          proto.expect(r.runs.size() == 20 && r.more && r.runs[1].score && !r.runs[0].score,
                       "a page of 20 runs, more after it");
      }
    }
  }
  // Remove.
  {
    const std::vector<std::tuple<int, std::string, BoardProblem>> removes = {
        {204, "", BoardProblem::kNone},
        {403, R"({"error":"wrong_key"})", BoardProblem::kWrongKey},
        {404, R"({"error":"not_found"})", BoardProblem::kNotFound},
        {403, R"({"error":"name_blocked"})", BoardProblem::kNonsense},
        {200, "", BoardProblem::kNonsense},
    };
    for (const auto &[status, body, want] : removes) {
      own = [&, status = status, body = body](const http::Request &) { return answer(status, body); };
      stand.clear();
      BoardJob job = board.remove("ABCD2345", "k3y_-Z9");
      const BoardResult r = wait(job);
      proto.expect(r.problem == want, "remove answered " + std::to_string(status) + " " + body + " reads as " +
                                          name_of(r.problem));
      proto.expect(stand.last().method == "DELETE" && stand.last().url == std::string(kAddress) + "/v1/runs/ABCD2345" &&
                       header(stand.last(), "X-Delete-Key") == "k3y_-Z9",
                   "remove DELETEs the run with its key");
    }
  }
  // Every way the request itself can end.
  for (const auto &[o, want] : std::vector<std::pair<Outcome, BoardProblem>>{
           {Outcome::kOffline, BoardProblem::kOffline},
           {Outcome::kNoTransport, BoardProblem::kNoTransport},
           {Outcome::kTimedOut, BoardProblem::kTimedOut},
           {Outcome::kTooBig, BoardProblem::kNonsense},
           {Outcome::kBadUrl, BoardProblem::kBadAddress}}) {
    own = [o = o](const http::Request &) { return no_answer(o); };
    BoardJob job = board.open("ABCD2345");
    proto.expect(wait(job).problem == want, std::string("a request ending ") + name_of(want));
  }
  proto_note += std::to_string(shares.size()) + " share answers, 13 open answers, 12 lists, 5 removes, 5 ends";

  // --- The session: the address.
  {
    Stand s;
    int config_asked = 0;
    std::string config = kConfig;
    s.answers([&](const http::Request &q) {
      if (q.url == kBoardConfigUrl) {
        ++config_asked;
        return answer(200, config);
      }
      return answer(404, R"({"error":"not_found"})");
    });
    Board b(s.transport(), std::nullopt, false);
    session.expect(s.count() == 0, "a board made asks nothing");
    for (int i = 0; i < 3; ++i) {
      BoardJob job = b.open("ABCD2345");
      wait(job);
    }
    session.expect(config_asked == 1, "board.json is asked once a session (" + std::to_string(config_asked) + ")");
    session.expect(b.address() == kAddress, "the address board.json gives: " + b.address());
    // Local refusals send nothing.
    s.clear();
    BoardJob bad_code = b.open("ABCD234");
    BoardJob bad_code2 = b.open("ABCD2340");  // 0 is not in the alphabet
    BoardJob bad_name = b.share(credit.game, " lead", credit);
    BoardJob bad_name2 = b.share(credit.game, "thirteen char", credit);
    BoardJob bad_key = b.remove("ABCD2345", "a\r\nX-Evil: 1");
    BoardJob bad_page = b.list(credit.game, BoardList::kTop, -1);
    session.expect(wait(bad_code).problem == BoardProblem::kBadCode && wait(bad_code2).problem == BoardProblem::kBadCode,
                   "a bad code is refused at home");
    session.expect(wait(bad_name).problem == BoardProblem::kBadName && wait(bad_name2).problem == BoardProblem::kBadName,
                   "a bad name is refused at home");
    session.expect(wait(bad_key).problem == BoardProblem::kWrongKey, "a key that could break a header is refused");
    session.expect(wait(bad_page).problem == BoardProblem::kBadRequest, "a page below 0 is refused");
    Replay huge = credit;
    huge.frames = kBoardMaxFrames;
    for (uint64_t f = 1; f + 1 < huge.frames && huge.inputs.size() < 200000; f += 3)
      huge.inputs.push_back({f, B::p2_b4, 1});
    BoardJob too_big = b.share(credit.game, "Rose", huge);
    session.expect(wait(too_big).problem == BoardProblem::kReplayTooBig, "a replay too long to share is refused");
    session.expect(s.count() == 0, "nothing was sent for those (" + std::to_string(s.count()) + ")");
    // Switched off, its message plain and cut; a newer format; a bad address; board.json missing.
    const std::string long_message = "Closed for the night.\n\x01<b>" + std::string(400, 'x');
    struct ConfigCase {
      std::string body;
      int status;
      BoardProblem want;
    };
    const std::vector<ConfigCase> configs = {
        {R"({"format": 1, "url": "", "message": ")" + std::string("Closed for the night.\\n\\u0001\\u202e") +
             std::string(400, 'x') + R"("})",
         200, BoardProblem::kSwitchedOff},
        {R"({"format": 2, "url": "https://b.test", "message": ""})", 200, BoardProblem::kNewerFormat},
        {R"({"format": 1, "url": "http://b.test", "message": ""})", 200, BoardProblem::kBadAddress},
        {R"({"format": 1, "url": "http://127.0.0.1:8080", "message": ""})", 200, BoardProblem::kBadAddress},
        {R"({"format": 1, "url": "https://user@b.test", "message": ""})", 200, BoardProblem::kBadAddress},
        {R"({"format": 1, "url": "javascript:alert", "message": ""})", 200, BoardProblem::kBadAddress},
        {R"({"format": 1, "url": "https://b.test/x?page=1", "message": ""})", 200, BoardProblem::kBadAddress},
        {R"({"format": 1})", 200, BoardProblem::kNonsense},
        {"not json", 200, BoardProblem::kNonsense},
        {"", 404, BoardProblem::kOffline},
        {"", 500, BoardProblem::kServerError},
    };
    for (const ConfigCase &c : configs) {
      Stand cs;
      cs.answers([&](const http::Request &) { return answer(c.status, c.body); });
      Board cb(cs.transport(), std::nullopt, false);
      BoardJob job = cb.open("ABCD2345");
      const BoardResult r = wait(job);
      session.expect(r.problem == c.want, "board.json " + c.body.substr(0, 60) + " reads as " + name_of(r.problem));
      session.expect(cs.count() == 1, "nothing is asked of a board whose address is not had");
      if (c.want == BoardProblem::kSwitchedOff) {
        size_t points = 0;
        for (size_t i = 0; i < r.message.size(); next_code_point(r.message, i)) ++points;
        bool plain = true;
        for (size_t i = 0; i < r.message.size();) {
          const char32_t cp = next_code_point(r.message, i);
          plain = plain && cp >= 0x20 && cp != 0x7f && cp != 0x202e && cp != 0xFFFD;
        }
        session.expect(points <= kBoardMaxMessage && plain && r.message.rfind("Closed for the night.", 0) == 0,
                       "the message is plain text cut to 200 characters: " + r.message.substr(0, 40));
        session_note += "switched off: \"" + r.message.substr(0, 30) + "...\" (" + std::to_string(points) +
                        " characters); ";
      }
    }
    // ROSEGARDEN_BOARD: its address, never board.json; plain HTTP to 127.0.0.1 alone, on a port named.
    {
      Stand es;
      es.answers([&](const http::Request &) { return answer(200, run_json("ABCD2345", credit.game, "checked", packed)); });
      Board eb(es.transport(), std::string("http://127.0.0.1:8123/"));
      BoardJob job = eb.open("ABCD2345");
      const BoardResult r = wait(job);
      session.expect(r.ok() && es.count() == 1 && es.last().url == "http://127.0.0.1:8123/v1/runs/ABCD2345" &&
                         es.last().allow_local_plain,
                     "ROSEGARDEN_BOARD's local address is asked, not board.json: " + es.last().url);
      for (const char *bad : {"http://example.com:8123", "http://127.0.0.1", "ftp://127.0.0.1:21", "http://127.0.0.2:80",
                              "https://a b", "https://b.test/x?page=1"}) {
        Stand bs;
        Board bb(bs.transport(), std::string(bad));
        BoardJob j = bb.open("ABCD2345");
        session.expect(wait(j).problem == BoardProblem::kBadAddress && bs.count() == 0,
                       std::string("ROSEGARDEN_BOARD ") + bad + " is refused");
      }
      session.expect(http::parse_url("https://b.test:8443/x", false).has_value() &&
                         !http::parse_url("http://127.0.0.1:8123", false).has_value() &&
                         http::parse_url("http://127.0.0.1:8123", true).has_value(),
                     "plain HTTP only where allowed");
      {
        // A list's address, query and all, is one the real transport sends; a query of anything else is not.
        const std::string list_url = "https://b.test:8443/v1/games/ibara/top?page=3";
        const std::optional<http::Url> lu = http::parse_url(list_url, false);
        session.expect(lu && lu->path == "/v1/games/ibara/top" && lu->query == "page=3" && http::url_text(*lu) == list_url,
                       "a list's address with its page is taken and written back the same");
        bool refused = true;
        for (const char *bad : {"https://b.test?page=3", "https://b.test/x?", "https://b.test/x?a=%2f", "https://b.test/x?a=b?c",
                                "https://b.test/x?a=<b>", "https://b.test/x?a=b#c", "https://b.test/x?a=b@c"})
          refused = refused && !http::parse_url(bad, false);
        session.expect(refused, "a query of other characters, or before the path, is refused");
      }
      // The real transport's own refusals, which ask nothing of the network.
      http::Request q;
      q.url = "http://example.com/";
      session.expect(http::fetch(q).outcome == Outcome::kBadUrl, "fetch refuses plain HTTP to another computer");
      q.url = "https://b.test/";
      q.headers = {{"X-Delete-Key", "a\r\nX: y"}};
      session.expect(http::fetch(q).outcome == Outcome::kBadUrl, "fetch refuses a header that would break the request");
    }
    // Cancelled; out of time.
    {
      Stand ws;
      ws.answers([&](const http::Request &q) {
        const auto until = Clock::now() + std::chrono::seconds(3);
        while (Clock::now() < until && !(q.cancel && q.cancel->load())) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (q.cancel && q.cancel->load()) return no_answer(Outcome::kCancelled);
        return answer(200, kConfig);
      });
      Board wb(ws.transport(), std::string("https://b.test"));
      wb.set_time_limit(std::chrono::milliseconds(20000));
      BoardJob job = wb.open("ABCD2345");
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      const bool was_running = job.running();
      const auto t = Clock::now();
      job.cancel();
      const BoardResult r = wait(job, 1000);
      const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t).count();
      session.expect(was_running && r.problem == BoardProblem::kCancelled && ms < 100,
                     "a request cancelled answers kCancelled at once (" + std::to_string(ms) + " ms)");
      wb.set_time_limit(std::chrono::milliseconds(300));
      BoardJob slow = wb.open("ABCD2345");
      const auto t2 = Clock::now();
      const BoardResult r2 = wait(slow, 2000);
      const double ms2 = std::chrono::duration<double, std::milli>(Clock::now() - t2).count();
      session.expect(r2.problem == BoardProblem::kTimedOut && r2.status != -1 && ms2 >= 290 && ms2 < 1000,
                     "a request out of its time limit answers kTimedOut (" + std::to_string(ms2) + " ms)");
      // A job dropped cancels its request.
      { BoardJob dropped = wb.open("ABCD2345"); }
      session_note += "cancelled in " + std::to_string(static_cast<int>(ms)) + " ms, out of time after " +
                      std::to_string(static_cast<int>(ms2)) + " ms of 300; ";
    }
    session_note += "board.json asked " + std::to_string(config_asked) + " time for 3 requests";
  }

  // --- Fuzz: answers cut short, changed at random, made up.
  {
    std::mt19937 rng(20261223);
    auto pick = [&](size_t n) { return static_cast<size_t>(rng() % n); };
    const std::vector<std::string> goods = {
        R"({"code":"ABCD2345","delete_key":"k3y_-Z9"})", run_json("ABCD2345", credit.game, "checked", packed),
        list_json(credit.game, 20, true), R"({"error":"already_shared","code":"WXYZ6789"})", kConfig};
    const char *keys[] = {"code", "game", "name", "state", "listed", "score", "stage", "continues", "frames",
                          "shared", "replay", "runs", "more", "error", "delete_key", "format", "url", "message"};
    std::function<std::string(int)> random_json = [&](int depth) -> std::string {
      switch (pick(depth > 2 ? 6 : 8)) {
        case 0: return "null";
        case 1: return pick(2) ? "true" : "false";
        case 2: {
          const char *nums[] = {"0", "-1", "1e300", "3.5", "99999999999", "100000000000", "-0", "2", "20", "1e-9"};
          return nums[pick(10)];
        }
        case 3: {
          const char *strs[] = {"\"\"", "\"ABCD2345\"", "\"ibara\"", "\"checked\"", "\"2026-12-23\"", "\"x\\u0000y\"",
                                "\"../../etc\"", "\"AAAA\"", "\"Rose\"", "\"waiting\""};
          return strs[pick(10)];
        }
        case 4: return "\"" + std::string(pick(3) == 0 ? 100000 : pick(40), 'A') + "\"";
        case 5: return "[" + std::string(pick(2) ? "" : "1,2") + "]";
        case 6: {
          std::string s = "[";
          for (size_t i = 0, n = pick(25); i < n; ++i) s += (i ? "," : "") + random_json(depth + 1);
          return s + "]";
        }
        default: {
          std::string s = "{";
          for (size_t i = 0, n = pick(12); i < n; ++i)
            s += (i ? ",\"" : "\"") + std::string(keys[pick(18)]) + "\":" + random_json(depth + 1);
          return s + "}";
        }
      }
    };
    const int statuses[] = {200, 201, 204, 400, 403, 404, 409, 413, 429, 500, 503, 302};
    int answers = 0, read_ok = 0, refused = 0;
    std::map<std::string, int> seen;
    auto try_all = [&](const http::Response &a) {
      ++answers;
      std::string address;
      const BoardResult rs[] = {board_read_config(a, address), board_read_share(a), board_read_run(a, "ABCD2345"),
                                board_read_list(a, credit.game), board_read_remove(a)};
      for (const BoardResult &r : rs) {
        ++seen[name_of(r.problem)];
        if (!r.ok()) {
          ++refused;
          continue;
        }
        ++read_ok;
        // What was read is bounded as the protocol says.
        bool bounded = r.runs.size() <= 20 && (r.code.empty() || board_code(r.code) == r.code) &&
                       r.delete_key.size() <= 128;
        for (const BoardRun *run : {&r.run}) {
          if (run->code.empty()) continue;
          bounded = bounded && board_code(run->code) == run->code && board_name_ok(run->name) &&
                    game_by_id(run->game) && (!run->score || (*run->score >= 0 && *run->score <= 99999999999LL));
        }
        for (const BoardRun &run : r.runs)
          bounded = bounded && board_code(run.code) == run.code && board_name_ok(run.name) && run.replay_text.empty();
        if (!address.empty()) bounded = bounded && http::parse_url(address, false).has_value();
        fuzz.expect(bounded, "an answer read as good holds only bounded values: " + a.body.substr(0, 80));
      }
    };
    // Cut short: every length of each good answer (the run's every 97th, it is long).
    int cuts = 0;
    for (const std::string &g : goods)
      for (size_t n = 0; n < g.size(); n += g.size() > 2000 ? 97 : 1) {
        try_all(answer(200, g.substr(0, n)));
        try_all(answer(201, g.substr(0, n)));
        ++cuts;
      }
    // Changed at random.
    for (int i = 0; i < 3000; ++i) {
      std::string g = goods[pick(goods.size())];
      for (size_t k = 0, n = 1 + pick(4); k < n && !g.empty(); ++k) {
        const size_t at = pick(g.size());
        switch (pick(3)) {
          case 0: g[at] = static_cast<char>(rng() & 0xFF); break;
          case 1: g.erase(at, 1 + pick(8)); break;
          default: g.insert(at, std::string(1 + pick(3), "\"{}[],:0aZ\\"[pick(11)])); break;
        }
      }
      try_all(answer(statuses[pick(12)], g));
    }
    // Made up.
    for (int i = 0; i < 3000; ++i) {
      if (i % 3 == 0) {
        std::string bytes(pick(300), '\0');
        for (char &c : bytes) c = static_cast<char>(rng() & 0xFF);
        try_all(answer(statuses[pick(12)], bytes));
      } else {
        try_all(answer(statuses[pick(12)], random_json(0)));
      }
    }
    // Replays changed at random inside a good answer: refused, or read strictly as a run.
    int replays_bad = 0, replays_good = 0;
    for (int i = 0; i < 400; ++i) {
      std::string text = board_shared_text(credit);
      for (size_t k = 0, n = 1 + pick(3); k < n; ++k) text[pick(text.size())] = static_cast<char>(rng() & 0xFF);
      const BoardResult r =
          board_read_run(answer(200, run_json("ABCD2345", credit.game, "checked", board_pack(text).value_or(""))),
                         "ABCD2345");
      if (r.ok()) {
        ++replays_good;
        Replay again;
        fuzz.expect(strict_replay(replay_text(r.run.replay, false), again).empty(), "a replay read is a strict one");
      } else {
        ++replays_bad;
        fuzz.expect(r.problem == BoardProblem::kBadReplay || r.problem == BoardProblem::kOtherGame,
                    "a damaged replay reads as bad_replay, not " + name_of(r.problem));
      }
    }
    fuzz.expect(answers > 6000, "thousands of answers");
    fuzz_note = std::to_string(answers) + " answers (" + std::to_string(cuts) + " cut short, 3000 changed, 3000 made "
                "up) through the five readers: " + std::to_string(read_ok) + " read, " + std::to_string(refused) +
                " refused (";
    for (const auto &[k, n] : seen) fuzz_note += k + " " + std::to_string(n) + ", ";
    fuzz_note += "); 400 replays damaged inside an answer: " + std::to_string(replays_bad) + " refused, " +
                 std::to_string(replays_good) + " still good replays";
  }

  // --- Unpacking.
  {
    auto deflate = [](const std::string &s) {
      mz_ulong size = mz_compressBound(static_cast<mz_ulong>(s.size()));
      std::vector<uint8_t> z(size);
      mz_compress2(z.data(), &size, reinterpret_cast<const unsigned char *>(s.data()), static_cast<mz_ulong>(s.size()), 9);
      z.resize(size);
      return z;
    };
    auto b64 = [](const std::vector<uint8_t> &d) {
      // The board's own packing, from bytes: board_pack makes it from text, so this is its own small copy.
      static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
      std::string o;
      for (size_t i = 0; i < d.size(); i += 3) {
        const uint32_t n = static_cast<uint32_t>(d[i]) << 16 | (i + 1 < d.size() ? d[i + 1] << 8 : 0) |
                           (i + 2 < d.size() ? d[i + 2] : 0);
        o += t[n >> 18 & 63];
        o += t[n >> 12 & 63];
        o += i + 1 < d.size() ? t[n >> 6 & 63] : '=';
        o += i + 2 < d.size() ? t[n & 63] : '=';
      }
      return o;
    };
    std::string text;
    // 64 MiB of one letter deflates to some 64 KiB: refused once 4 MiB are out, long before the rest.
    const std::vector<uint8_t> bomb = deflate(std::string(64u << 20, 'A'));
    const auto t = Clock::now();
    const BoardProblem pb = board_unpack(b64(bomb), text);
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t).count();
    unpack.expect(pb == BoardProblem::kBadReplay && text.empty(), "a replay unpacking to 64 MiB is refused");
    const std::string limit_text(kBoardMaxText, '#'), over_text(kBoardMaxText + 1, '#');
    unpack.expect(board_unpack(b64(deflate(limit_text)), text) == BoardProblem::kNone && text.size() == kBoardMaxText,
                  "4 MiB exactly unpacks");
    unpack.expect(board_unpack(b64(deflate(over_text)), text) == BoardProblem::kBadReplay, "a byte past 4 MiB is refused");
    unpack.expect(!board_pack(over_text) && board_pack(limit_text), "the program packs no more than 4 MiB");
    std::vector<uint8_t> good = deflate(board_shared_text(credit));
    unpack.expect(board_unpack(b64(good), text) == BoardProblem::kNone, "the credit unpacks");
    std::vector<uint8_t> cut(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(good.size() / 2));
    unpack.expect(board_unpack(b64(cut), text) == BoardProblem::kBadReplay, "a stream cut short is refused");
    std::vector<uint8_t> tail = good;
    tail.push_back(0);
    unpack.expect(board_unpack(b64(tail), text) == BoardProblem::kBadReplay, "something after the stream is refused");
    std::vector<uint8_t> sum = good;
    sum.back() ^= 1;
    unpack.expect(board_unpack(b64(sum), text) == BoardProblem::kBadReplay, "a checksum that does not hold is refused");
    unpack.expect(board_unpack(std::string((kBoardMaxDeflated + 2) / 3 * 4 + 4, 'A'), text) == BoardProblem::kBadReplay,
                  "base64 longer than 256 KiB deflated is refused before it is read");
    unpack.expect(board_unpack("QUJD\nRA==", text) == BoardProblem::kBadReplay &&
                      board_unpack("QUJ=RA==", text) == BoardProblem::kBadReplay,
                  "base64 with anything else in it is refused");
    // Over the board: the open request's answer holding the bomb.
    Stand bs;
    bs.answers([&](const http::Request &) { return answer(200, run_json("ABCD2345", credit.game, "checked", b64(bomb))); });
    Board bb(bs.transport(), std::string("https://b.test"));
    BoardJob job = bb.open("ABCD2345");
    unpack.expect(wait(job).problem == BoardProblem::kBadReplay, "the board's answer with it reads as bad_replay");
    unpack_note = "64 MiB deflated to " + std::to_string(bomb.size()) + " bytes refused in " +
                  std::to_string(static_cast<int>(ms)) + " ms; 4 MiB exactly read, a byte more refused; cut, trailing, "
                  "checksum, too long and foreign base64 refused";
  }

  // --- The strict reading: foreign and tampered replays.
  {
    const std::string good = board_shared_text(credit);
    Replay r;
    strict.expect(strict_replay(good, r).empty(), "the credit reads strictly");
    // The head's line for `key` set to `line` (added after `frames` when the file has none).
    auto keyed = [&](const std::string &key, const std::string &line) {
      std::string s = good;
      const size_t at = s.find("\n" + key + " = ");
      if (at != std::string::npos) {
        const size_t end = s.find('\n', at + 1);
        s.replace(at + 1, end - at - 1, line);
      } else {
        const size_t f = s.find("\nframes = ");
        s.insert(s.find('\n', f + 1) + 1, line + "\n");
      }
      return s;
    };
    auto with = [&](const std::string &from, const std::string &to) {
      std::string s = good;
      const size_t at = s.find(from);
      if (at != std::string::npos) s.replace(at, from.size(), to);
      return s;
    };
    // More presses than allowed, written as tightly as the format allows (still under 4 MiB): twenty buttons in turn,
    // each pressed a frame every other frame.
    std::string many;
    const char *pressed[] = {"p1_up", "p1_down", "p1_left", "p1_right", "p1_b1", "p1_b2", "p1_b3", "p1_b4", "p2_up",
                             "p2_down", "p2_left", "p2_right", "p2_b1", "p2_b2", "p2_b3", "p2_b4", "coin2", "start2",
                             "service1", "test"};
    for (size_t i = 0; i < kBoardMaxPresses + 1; ++i)
      many += "[[input]]\nframe=" + std::to_string(1 + i / 20 * 2) + "\nbutton=\"" + pressed[i % 20] + "\"\nhold=1\n";
    std::string pokes_many = "pokes = \"";
    for (size_t i = 0; i < kBoardMaxPokes + 1; ++i) pokes_many += (i ? " " : "") + std::to_string(1 + i) + ":0C000000:00";
    pokes_many += "\"\n";
    const std::string frames_line = "frames = " + std::to_string(credit.frames) + "\n";
    const std::vector<std::pair<std::string, std::string>> bad = {
        {"another program's game", with("game = \"" + credit.game + "\"", "game = \"ddonpach\"")},
        {"no game", with("game = \"" + credit.game + "\"", "")},
        {"no frames", with(frames_line, "frames = 0\n")},
        {"more than six hours", with(frames_line, "frames = " + std::to_string(kBoardMaxFrames + 1) + "\n")},
        {"a press past its end", good + "[[input]]\nframe = " + std::to_string(credit.frames + 5) +
                                     "\nbutton = \"p1_b1\"\nhold = 1\n"},
        {"a press never let go", good + "[[input]]\nframe = 10\nbutton = \"p2_up\"\nhold = 0\n"},
        {"a press running past its end",
         good + "[[input]]\nframe = " + std::to_string(credit.frames) + "\nbutton = \"p2_up\"\nhold = 9\n"},
        {"two presses of one button overlapping",
         good + "[[input]]\nframe = 10\nbutton = \"p2_up\"\nhold = 5\n[[input]]\nframe = 12\nbutton = \"p2_up\"\nhold = 1\n"},
        {"a press at frame 0", good + "[[input]]\nframe = 0\nbutton = \"p2_up\"\nhold = 1\n"},
        {"a button no board has", good + "[[input]]\nframe = 10\nbutton = \"p3_b1\"\nhold = 1\n"},
        {"more presses than a run can", keyed("frames", "frames = 20000").substr(0, keyed("frames", "frames = 20000").find("\n[[input]]") + 1) + many},
        {"a poke outside work RAM", keyed("pokes", "pokes = \"5:0C800000:00\"")},
        {"a poke into the program", keyed("pokes", "pokes = \"5:00000000:00\"")},
        {"a poke too long", keyed("pokes", "pokes = \"5:0C000000:" + std::string(2 * 1025, '0') + "\"")},
        {"a poke past the run's end", keyed("pokes", "pokes = \"" + std::to_string(credit.frames + 1) + ":0C000000:00\"")},
        {"too many pokes", keyed("pokes", pokes_many.substr(0, pokes_many.size() - 1))},
        {"a control character", keyed("stage", "stage = \"A\x07\"")},
        {"a stage name too long", keyed("stage", "stage = \"" + std::string(60, 'S') + "\"")},
        {"a clock before 2000", with("clock = \"2026-", "clock = \"1999-")},
        {"a score past bounds", keyed("score", "score = 100000000000")},
        {"an EEPROM cut short", with("eeprom = \"", "eeprom = \"ff")},
        {"a scenario, not a replay", "[game]\nname = \"ibara\"\n[[input]]\nframe = 1\nbutton = \"coin1\"\nhold = 3\n"},
        {"nothing", ""},
        {"text", "Hello, I am a replay."},
        {"longer than 4 MiB", good + std::string(kBoardMaxText, '#')},
    };
    int refused = 0;
    std::string reasons;
    for (const auto &[what, text] : bad) {
      Replay out;
      const std::string why = strict_replay(text, out);
      strict.expect(!why.empty(), "the strict reading refuses " + what);
      if (what == std::string("more presses than a run can"))
        strict.expect(text.size() < kBoardMaxText && why.find("presses") != std::string::npos,
                      "under 4 MiB, the presses' limit refuses it: " + why);
      refused += !why.empty();
      if (reasons.size() < 600) reasons += what + ": " + why + "; ";
      // And given by the board, the same.
      const std::optional<std::string> p = board_pack(text);
      if (p) {
        const BoardResult rr = board_read_run(answer(200, run_json("ABCD2345", credit.game, "checked", *p)), "ABCD2345");
        strict.expect(!rr.ok(), "the board's run holding " + what + " is refused");
      }
    }
    // A replay of another game than the board says.
    Replay other = credit;
    other.game = credit.game == "ibara" ? "pinkswts" : "ibara";
    const BoardResult ro = board_read_run(
        answer(200, run_json("ABCD2345", credit.game, "checked", board_pack(board_shared_text(other)).value_or(""))),
        "ABCD2345");
    strict.expect(ro.problem == BoardProblem::kOtherGame, "a run whose replay is another game's reads as other_game");
    strict_note = std::to_string(refused) + " of " + std::to_string(bad.size()) + " refused: " + reasons;
  }

  // --- The data folder.
  {
    const std::filesystem::path data = root / "data";
    std::error_code ec;
    std::filesystem::remove_all(data, ec);
    std::string why;
    files.expect(load_shared_runs(data, credit.game, why).empty() && why.empty(), "no shared runs at first");
    files.expect(remember_shared_run(data, credit.game, {"ABCD2345", "key-1", "Rose", "x.toml", "2026-12-23T10:00:00"}).empty() &&
                     remember_shared_run(data, credit.game, {"WXYZ6789", "key-2", "Rose", "y.toml", "2026-12-23T10:01:00"}).empty() &&
                     remember_shared_run(data, credit.game, {"ABCD2345", "key-3", "Rose", "x.toml", "2026-12-23T10:02:00"}).empty(),
                 "shared runs are kept");
    std::vector<SharedRun> runs = load_shared_runs(data, credit.game, why);
    files.expect(runs.size() == 2 && runs[1].code == "ABCD2345" && runs[1].delete_key == "key-3" &&
                     runs[0].delete_key == "key-2",
                 "the codes and keys read back, one a code");
    files.expect(forget_shared_run(data, credit.game, "WXYZ6789").empty() &&
                     load_shared_runs(data, credit.game, why).size() == 1,
                 "a run removed is forgotten");
    files.expect(shared_runs_file(data, credit.game) == data / credit.game / "board" / "shared.json",
                 "they are kept in <game>/board/shared.json");
    const std::string damaged =
        "{\"runs\": [{\"code\": \"ABCD2345\", \"delete_key\": \"key-3\"}, {\"code\": \"../../x\", \"delete_key\": \"k\"}";
    write_text(shared_runs_file(data, credit.game), damaged);
    files.expect(load_shared_runs(data, credit.game, why).empty() && !why.empty(), "a damaged file reads as none, said");
    // Its keys are not lost: forgetting leaves it be, remembering sets it aside whole before a file of its own.
    files.expect(!forget_shared_run(data, credit.game, "ABCD2345").empty() &&
                     text_of(shared_runs_file(data, credit.game)) == damaged,
                 "forgetting a run in a damaged file says so and leaves the file as it was");
    files.expect(remember_shared_run(data, credit.game, {"WXYZ6789", "key-4", "Rose", "z.toml", "2026-12-23T10:03:00"}).empty(),
                 "a run is remembered beside a damaged file");
    std::vector<std::filesystem::path> aside;
    for (const auto &f : std::filesystem::directory_iterator(board_dir(data, credit.game), ec))
      if (path_to_utf8(f.path().filename()).rfind("shared-damaged-", 0) == 0) aside.push_back(f.path());
    runs = load_shared_runs(data, credit.game, why);
    files.expect(aside.size() == 1 && text_of(aside[0]) == damaged,
                 "the damaged file is set aside whole, its keys kept: " +
                     (aside.empty() ? std::string("none") : path_to_utf8(aside[0].filename())));
    files.expect(why.empty() && runs.size() == 1 && runs[0].delete_key == "key-4",
                 "the new run's key is in a shared.json of its own");
    // A fetched run: apart from the player's replays, under a name of the program's own.
    BoardRun fetched;
    std::string text;
    board_unpack(packed, text);
    const BoardResult opened = board_read_run(answer(200, run_json("ABCD2345", credit.game, "checked", packed)), "ABCD2345");
    files.expect(opened.ok(), "the run opened");
    std::filesystem::path written;
    files.expect(keep_fetched_run(data, opened.run, written).empty(), "the fetched run is kept");
    const std::string name = path_to_utf8(written.filename());
    files.expect(written.parent_path() == fetched_runs_dir(data, credit.game) && name.rfind("run-", 0) == 0 &&
                     name.find("ABCD") == std::string::npos,
                 "kept in <game>/board/runs under the program's own name: " + name);
    files.expect(list_replays(replays_dir(data, credit.game)).empty(), "the player's replays do not hold it");
    const std::vector<FetchedRun> kept = list_fetched_runs(data, credit.game);
    files.expect(kept.size() == 1 && kept[0].problem.empty() && kept[0].run.code == "ABCD2345" &&
                     kept[0].run.score == 123450 && kept[0].file == written,
                 "the fetched runs list reads it back");
    Replay back;
    files.expect(load_replay(written, back).empty() && replay_fingerprint(back) == replay_fingerprint(credit),
                 "its replay file plays as the run");
    files_note = "shared.json kept, read back, a run forgotten, damage said and the damaged file set aside as " +
                 (aside.empty() ? std::string("nothing") : path_to_utf8(aside[0].filename())) +
                 ", never written over; a fetched run kept as " + name +
                 " beside its .json, the player's replays untouched";
  }

  // --- Words.
  {
    std::set<std::string> en, ja;
    for (int i = 1; i < kBoardProblems; ++i) {
      const auto p = static_cast<BoardProblem>(i);
      const std::string key = std::string("board_") + board_problem_name(p);
      S id = S::kCount;
      for (int s = 0; s < static_cast<int>(S::kCount); ++s)
        if (key_of(static_cast<S>(s)) == key) id = static_cast<S>(s);
      const char *e = id == S::kCount ? nullptr : tr_from("en", id);
      const char *j = id == S::kCount ? nullptr : tr_from("ja", id);
      words.expect(e && *e && j && *j, key + " has words in English and Japanese");
      words.expect(!board_problem_text(p).empty(), key + " is shown");
      if (e) en.insert(e);
      if (j) ja.insert(j);
    }
    words.expect(en.size() == static_cast<size_t>(kBoardProblems - 1) && ja.size() == en.size(),
                 "each problem's words are its own");
    words_note_text = std::to_string(en.size()) + " problems, each in English and Japanese";
  }

  log.steps.push_back({"board-protocol", proto.ok(), "", proto.summary(proto_note)});
  log.steps.push_back({"board-session", session.ok(), "", session.summary(session_note)});
  log.steps.push_back({"board-fuzz", fuzz.ok(), "", fuzz.summary(fuzz_note)});
  log.steps.push_back({"board-unpack", unpack.ok(), "", unpack.summary(unpack_note)});
  log.steps.push_back({"board-strict", strict.ok(), "", strict.summary(strict_note)});
  log.steps.push_back({"board-files", files.ok(), "", files.summary(files_note)});
  log.steps.push_back({"board-words", words.ok(), "", words.summary(words_note_text)});
}

}  // namespace

void board_selftests(SelftestLog &log, const Options &options) {
  if (!options.game) return;
  std::error_code ec;
  const std::filesystem::path root = options.data / "selftest-board";
  // The words (no start of the program loads them in this group).
  load_languages({program_dir() / "lang"});
  std::filesystem::remove_all(root, ec);
  std::filesystem::create_directories(root, ec);
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::vector<std::unique_ptr<GameRun>> all;
  for (const TestMenu &menu : kMenus) {
    auto g = std::make_unique<GameRun>();
    g->menu = &menu;
    g->game = game_by_id(menu.game);
    const bool given = g->game == &default_game();
    g->set = given ? *options.game
                   : roms && *roms ? path_from_utf8(roms) / (std::string(g->game->mame_set) + ".zip")
                                   : std::filesystem::path();
    g->dir = root / menu.short_name;
    std::filesystem::create_directories(g->dir, ec);
    if (g->set.empty())
      g->skipped = "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known";
    else if (!given && !std::filesystem::is_regular_file(g->set, ec))
      g->skipped = "skipped: there is no " + path_to_utf8(g->set.filename()) + " beside the self-test's set";
    all.push_back(std::move(g));
  }
  // Each game on a thread of its own: its own credit, its settings in Test Mode, then the credit's checks.
  std::vector<std::future<void>> running;
  for (auto &gp : all)
    if (gp->skipped.empty())
      running.push_back(std::async(std::launch::async, [&root, g = gp.get()] {
        g->roms = load_roms(g->set, *g->game, g->problem);
        if (g->roms) record_plain(*g);
        g->plain_ready.set_value();
        if (!g->have_plain) return;
        test_settings(*g);
        check_game(*g, root);
      }));
    else
      gp->plain_ready.set_value();
  // Meanwhile the requests, on Ibara's credit once it is recorded.
  all[0]->plain_ready.get_future().wait();
  const bool have_credit = all[0]->have_plain;
  const Replay &credit = all[0]->plain;
  if (have_credit) {
    protocol_steps(log, credit, root);
  } else {
    for (const char *n : {"board-protocol", "board-session", "board-fuzz", "board-unpack", "board-strict", "board-files",
                          "board-words"})
      log.steps.push_back({n, false, "", "Ibara's credit was not recorded: " + all[0]->problem});
  }
  for (auto &f : running) f.get();
  for (const auto &gp : all) {
    const GameRun &g = *gp;
    SelftestLog::Step settings{std::string("board-settings-") + g.menu->short_name, false, "", ""};
    SelftestLog::Step check{std::string("board-check-") + g.menu->short_name, false, "", ""};
    if (!g.skipped.empty()) {
      settings.ok = check.ok = true;
      settings.note = check.note = g.skipped;
    } else if (!g.problem.empty()) {
      settings.note = check.note = std::string(g.game->title_en) + ": " + g.problem;
    } else {
      settings.ok = g.settings.ok();
      settings.note = g.settings.summary(g.settings_note);
      check.ok = g.check.ok();
      check.note = g.check.summary(g.check_note);
    }
    log.steps.push_back(settings);
    log.steps.push_back(check);
  }
  // The command line when it cannot judge, or there is nothing to judge.
  {
    Tally t;
    std::string note;
    const std::filesystem::path data = root / "data-none";
    std::filesystem::create_directories(data, ec);
    std::string out, error;
    const std::filesystem::path ibara_file = have_credit ? root / "ibara-credit.toml" : std::filesystem::path();
    if (have_credit) write_text(ibara_file, replay_text(credit, false));
    // Ibara's replay with no set: exit 2, nothing printed.
    int code = run_check(root / "no-such-set.zip", ibara_file, data, out, error);
    t.expect(code == 2 && out.empty(), "no set: exit 2 and nothing on stdout (" + std::to_string(code) + " " + out + ")");
    note += "no set: exit " + std::to_string(code) + "; ";
    // Ibara's replay with another game's set.
    for (const auto &gp : all)
      if (gp->game->id != std::string("ibara") && gp->skipped.empty()) {
        code = run_check(gp->set, ibara_file, data, out, error);
        t.expect(code == 2 && out.empty(), "another game's set: exit 2 (" + std::to_string(code) + ")");
        note += std::string(gp->game->title_en) + "'s set: exit " + std::to_string(code) + "; ";
        break;
      }
    // Something that is no replay, and a file that is not there.
    const std::filesystem::path junk = root / "junk.toml";
    write_text(junk, "[game]\nname = \"ibara\"\n");
    code = run_check(*options.game, junk, data, out, error);
    t.expect(code == 0 && out == "{\"result\":\"not_a_replay\"}", "no replay: not_a_replay, exit 0 (" + out + ")");
    note += "no replay: " + out + "; ";
    code = run_check(*options.game, root / "absent.toml", data, out, error);
    t.expect(code == 0 && out == "{\"result\":\"not_a_replay\"}", "a missing file: not_a_replay (" + out + ")");
    t.expect(have_credit, "Ibara's credit was there to give");
    t.expect(folder_empty(data), "the check wrote nothing to its data folder");
    log.steps.push_back({"board-check-cannot-judge", t.ok(), "", t.summary(note)});
  }
}

namespace {

// The machine alone, no start.
[[maybe_unused]] const bool kBoardGroup = selftest_group("board", 364, [](SelftestRun &r) {
  board_selftests(r.log, r.options);
});

}  // namespace

}  // namespace rg
