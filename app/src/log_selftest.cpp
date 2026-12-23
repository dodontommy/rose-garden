// The log file's self-test (run_log.h), in two groups:
//
// `log`:
//   log-start        a start of the program as a player's would be (a process of its own, from this program, with a
//                    home folder of its own and the data folder in its default place under it, the self-test's set
//                    given): its log holds the version and build, the system, processor and memory, the data folder,
//                    the arguments, each stage of the start in order, SDL, the displays, the renderer and the graphics
//                    card, the sound, the ROM check file by file, the game started, the first picture and a clean
//                    exit; the home folder only ever as ~, and the user's and the computer's names nowhere.
//   log-rom-refused  a start with the self-test's set with one byte of u23 changed: the log names u23, the CRC-32 it
//                    has and the one it should have, and that the set was refused.
//   log-kept         three starts in one folder: each keeps the start before's log as rose-garden.old.log, and no
//                    third file; then the log written past its limit stops at 1 MB with a line that says so, and a
//                    line said again and again is written once with its count.
//   log-no-folder    a start whose data folder cannot be written (Windows: a folder this user may not write in;
//                    elsewhere a file where the folder should be): the program runs to its first picture without a
//                    log, and says why.
// `log-crash`:
//   log-crash        three starts told by the hidden --selftest-child to crash at a stage (a write through a null
//                    pointer, std::terminate, an exception out of the start): each log ends on the crash line, with
//                    the stage reached, and for the fault its address in the program's module.
#include <cstdio>
#include <fstream>
#include <iterator>

#include "app.h"
#include "crc32.h"
#include "release_check.h"
#include "run_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "utf8.h"

#ifndef ROSEGARDEN_VERSION
#define ROSEGARDEN_VERSION "unknown"
#endif

namespace rg {
namespace {

std::string read_all(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<std::string> lines_of(const std::string &text) {
  std::vector<std::string> out;
  size_t at = 0;
  while (at < text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) nl = text.size();
    out.push_back(text.substr(at, nl - at));
    at = nl + 1;
  }
  return out;
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

std::string lowered(std::string s) {
  for (char &c : s) c = lower(c);
  return s;
}

bool word_char(char c) {
  const unsigned char u = static_cast<unsigned char>(c);
  return u >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// `name` in `text` as a whole word, the case of its letters aside.
bool has_word(const std::string &text, const std::string &name) {
  const std::string t = lowered(text), n = lowered(name);
  for (size_t at = t.find(n); at != std::string::npos; at = t.find(n, at + 1)) {
    const size_t after = at + n.size();
    if ((at == 0 || !word_char(t[at - 1])) && (after >= t.size() || !word_char(t[after]))) return true;
  }
  return false;
}

// Each line begins with the seconds since the start: "   12.345  ".
bool timed(const std::string &l) {
  if (l.size() < 11 || l[5] != '.' || l[9] != ' ' || l[10] != ' ') return false;
  for (int i = 0; i < 9; ++i)
    if (i != 5 && !(l[static_cast<size_t>(i)] == ' ' || (l[static_cast<size_t>(i)] >= '0' && l[static_cast<size_t>(i)] <= '9')))
      return false;
  return true;
}

// The last line that is not empty.
std::string last_line(const std::vector<std::string> &lines) {
  for (size_t i = lines.size(); i > 0; --i)
    if (!lines[i - 1].empty()) return lines[i - 1];
  return {};
}

// A line, cut short for a note.
std::string brief(std::string l) {
  if (l.size() > 11 && timed(l)) l.erase(0, 11);
  return l.size() > 160 ? l.substr(0, 157) + "..." : l;
}

void copy_out(const std::filesystem::path &from, const std::filesystem::path &to) {
  std::error_code ec;
  std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
}

// One in-process start (App::add_log_steps' script: its first picture, then it ends). Returns its exit code.
int start(SelftestLog &log, const Options &options, int phase, const std::filesystem::path &data,
          std::optional<std::filesystem::path> game) {
  Options o = options;
  o.selftest_phase = phase;
  o.log = &log;
  o.data = data;
  o.game = std::move(game);
  App app(std::move(o));
  return app.run();
}

// --- log-start ---

void log_start(SelftestLog &log, const Options &options, const std::filesystem::path &work) {
  SelftestLog::Step step{"log-start", false, "", ""};
  std::error_code ec;
  const std::filesystem::path home = work / "home", out = work / "out-start";
  std::filesystem::create_directories(home, ec);
  // A home folder of the self-test's own, with the data folder in its default place under it.
  std::vector<std::pair<std::string, std::string>> env = {{"RECOMPLAUNCHER", ""}, {"RECOMPLAUNCHER_DATA", ""}};
  std::vector<std::string> args = {"--selftest", path_to_utf8(out), "--game", path_to_utf8(*options.game),
                                   "--selftest-child", "log-start"};
#if defined(_WIN32)
  env.push_back({"USERPROFILE", path_to_utf8(home)});
  env.push_back({"APPDATA", path_to_utf8(home / "AppData" / "Roaming")});
  const std::filesystem::path data = home / "AppData" / "Roaming" / "RoseGarden";
#elif defined(__APPLE__)
  env.push_back({"HOME", path_to_utf8(home)});
  const std::filesystem::path data = home / "data";
  args.push_back("--data");
  args.push_back(path_to_utf8(data));
#else
  env.push_back({"HOME", path_to_utf8(home)});
  env.push_back({"XDG_DATA_HOME", ""});
  const std::filesystem::path data = home / ".local" / "share" / "RoseGarden";
#endif
  std::string error;
  const int code = run_program(this_program(), args, work, env, 120, error);
  const std::filesystem::path file = data / runlog::kFileName;
  const std::string text = read_all(file);
  const std::vector<std::string> lines = lines_of(text);
  copy_out(file, log.out / "log-start.txt");

  // What it must say, in this order.
  struct Want {
    std::string what, has, also;
  };
  std::vector<Want> wants = {
      {"the version and build", std::string("Rose Garden ") + ROSEGARDEN_VERSION + ", the ", "made with"},
      {"the system", "system: ", ""},
      {"the processor and its threads", "processor: ", " threads"},
      {"the memory", "memory: ", " MB"},
      {"the data folder under ~", "data folder: ~", ""},
      {"the arguments", "arguments: --selftest", "--selftest-child log-start"},
      {"the settings stage", "start: settings", ""},
      {"whether the launcher started it", "not started by RecompLauncher", ""},
      {"SDL's version and video driver", "SDL 3.", "video driver "},
      {"the displays", "display", ""},
      {"the window stage", "start: window made", ""},
      {"the renderer", "renderer: ", ""},
      {"the graphics card", "graphics card", ""},
      {"the renderer stage", "start: renderer ready", ""},
      {"the audio driver and format", "sound: audio driver ", ""},
      {"the sound stage", "start: sound", ""},
      {"the menus stage", "start: menus ready", ""},
      {"the ROM check", "ROM check of ", ""},
  };
  const GameDesc &g = default_game();
  for (const RomFileSpec &f : g.files)
    wants.push_back({std::string("the ROM check of ") + f.name, std::string("ROM check: ") + f.name + ": ",
                     "(expected " + grouped(f.size) + " bytes, CRC-32 " + hex8(f.crc) + "): good"});
  wants.push_back({"the ROM check's result", "ROM check: good, the set is " + std::string(g.title_en), ""});
  wants.push_back({"the game stage", "start: game started: " + std::string(g.title_en), ""});
  wants.push_back({"the first picture", "start: first picture shown", ""});
  wants.push_back({"a line the machine's way printed on stderr",
                   "printed on stderr: ibara-headless: the log's self-test: a line printed on stderr", ""});
  wants.push_back({"a clean exit", "exit: clean", ""});
  size_t at = 0;
  std::string missing;
  int found = 0;
  for (const Want &w : wants) {
    size_t i = at;
    while (i < lines.size() &&
           !(lines[i].find(w.has) != std::string::npos && (w.also.empty() || lines[i].find(w.also) != std::string::npos)))
      ++i;
    if (i >= lines.size()) {
      missing += (missing.empty() ? "" : ", ") + w.what;
      continue;
    }
    ++found;
    at = i + 1;
  }
  bool all_timed = !lines.empty();
  for (const std::string &l : lines) all_timed = all_timed && (l.empty() || timed(l));
  // Private things: the home folder (in any of its spellings) nowhere, the user's and the computer's names nowhere.
  std::string home_text = lowered(path_to_utf8(home));
  std::string home_fwd = home_text, home_back = home_text;
  for (char &c : home_fwd) c = c == '\\' ? '/' : c;
  for (char &c : home_back) c = c == '/' ? '\\' : c;
  const std::string low = lowered(text);
  const bool home_out = low.find(home_fwd) == std::string::npos && low.find(home_back) == std::string::npos;
  std::string names_in;
  const std::vector<std::string> names = runlog::private_names();
  for (const std::string &n : names)
    if (has_word(text, n)) names_in += (names_in.empty() ? "" : ", ") + std::string("one of them");
  std::string data_line;
  for (const std::string &l : lines)
    if (l.find("data folder: ") != std::string::npos) data_line = brief(l);
  step.ok = code == 0 && missing.empty() && all_timed && home_out && names_in.empty() && !names.empty();
  step.note = "a start with the self-test's set, a home folder of its own and its data folder in the default place " +
              std::string(code == 0 ? "ended cleanly" : "ended with " + std::to_string(code) + " " + error) + "; its log (" +
              std::to_string(lines.size()) + " lines, log-start.txt) holds " + std::to_string(found) + " of the " +
              std::to_string(wants.size()) + " things it must say, in order" +
              (missing.empty() ? "" : ": NOT " + missing) + "; " +
              (all_timed ? "each line begins with the seconds since the start" : "NOT every line begins with its time") +
              "; " + (data_line.empty() ? "NO data folder line" : "\"" + data_line + "\"") + "; the home folder " +
              (home_out ? "only ever as ~" : "IS IN IT in full") + "; the " + std::to_string(names.size()) +
              " user and computer names known " +
              (names.empty() ? "are NONE (nothing to look for)" : names_in.empty() ? "are nowhere in it" : "ARE IN IT");
  log.steps.push_back(step);
}

// --- log-rom-refused ---

void log_rom_refused(SelftestLog &log, const Options &options, const std::filesystem::path &work) {
  SelftestLog::Step step{"log-rom-refused", false, "", ""};
  std::error_code ec;
  const std::filesystem::path set = work / "damaged-set", data = work / "data-refused";
  std::filesystem::create_directories(set, ec);
  std::filesystem::create_directories(data, ec);
  RomSetResult good = read_rom_set(*options.game);
  if (!good.problems.empty() || !good.game) {
    step.note = "the self-test's own set is not good, so no damaged one could be made from it";
    log.steps.push_back(step);
    return;
  }
  // u23 with one byte changed: its size as it should be, its CRC-32 not.
  const size_t damaged = 2;
  const RomFileSpec spec = good.game->files[damaged];
  bool made = true;
  uint32_t crc = 0;
  for (size_t i = 0; i < 4 && made; ++i) {
    std::vector<uint8_t> &d = good.files.data[i];
    if (i == damaged) {
      if (d.size() > 0x777) d[0x777] ^= 0x10;
      crc = ibara::crc32(0, d.data(), d.size());
    }
    std::ofstream out(set / good.game->files[i].name, std::ios::binary);
    out.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
    made = static_cast<bool>(out);
  }
  good = RomSetResult{};
  const int code = made ? start(log, options, kLogSelftestPhase, data, set) : -1;
  const std::string last = runlog::last_stage();
  std::filesystem::remove_all(set, ec);
  const std::vector<std::string> lines = lines_of(read_all(data / runlog::kFileName));
  copy_out(data / runlog::kFileName, log.out / "log-rom-refused.txt");
  const std::string file_line_has = std::string("ROM check: ") + spec.name + ": " + grouped(spec.size) +
                                    " bytes, CRC-32 " + hex8(crc) + " (expected " + grouped(spec.size) +
                                    " bytes, CRC-32 " + hex8(spec.crc) + ")";
  std::string file_line;
  bool refused = false, warned = false, others_good = true;
  int said = 0;  // the warning's line for u23: once, not again as a line printed on stderr
  for (const std::string &l : lines) {
    said += l.find(std::string(spec.name) + ": is damaged or from another version") != std::string::npos;
    if (l.find(file_line_has) != std::string::npos) file_line = brief(l);
    refused = refused || l.find("ROM check: refused, 1 problem") != std::string::npos;
    warned = warned || (l.find("warning: the ROM set") != std::string::npos && l.find("cannot be played") != std::string::npos);
    for (size_t i = 0; i < 4; ++i)
      if (i != damaged && l.find(std::string("ROM check: ") + default_game().files[i].name + ": ") != std::string::npos)
        others_good = others_good && l.find("): good") != std::string::npos;
  }
  step.ok = made && code == 0 && !file_line.empty() && refused && warned && others_good && last == "picture" && said == 1;
  step.note = std::string(made ? "" : "the damaged set could NOT be written; ") + "a start with the set's " + spec.name +
              " changed by one byte (CRC-32 " + hex8(crc) + ", " + hex8(spec.crc) + " expected) " +
              (code == 0 ? "ran" : "ended with " + std::to_string(code)) + " to its stage \"" + last + "\"; its log (log-rom-refused.txt) " +
              (file_line.empty() ? "does NOT name the file with both sums" : "says \"" + file_line + "\"") + ", " +
              (refused ? "that the set was refused" : "NOT that the set was refused") + ", " +
              (warned ? "and the warning printed on stderr" : "but NOT the warning printed on stderr") +
              (said == 1 ? ", its line once" : ", its line " + std::to_string(said) + " times (want once)") +
              (others_good ? "" : "; another file is NOT said to be good");
  log.steps.push_back(step);
}

// --- log-kept ---

std::vector<std::filesystem::path> logs_in(const std::filesystem::path &dir) {
  std::vector<std::filesystem::path> out;
  std::error_code ec;
  for (const auto &e : std::filesystem::directory_iterator(dir, ec)) {
    const std::string n = path_to_utf8(e.path().filename());
    if (n.size() > 4 && n.substr(n.size() - 4) == ".log") out.push_back(e.path());
  }
  return out;
}

void log_kept(SelftestLog &log, const Options &options, const std::filesystem::path &work) {
  SelftestLog::Step step{"log-kept", false, "", ""};
  std::error_code ec;
  const std::filesystem::path data = work / "data-kept";
  std::filesystem::create_directories(data, ec);
  const std::filesystem::path now = data / runlog::kFileName, old = data / runlog::kOldFileName;
  std::string texts[3];
  bool ok = true;
  std::string note = "three starts in one folder, with no set:";
  for (int i = 0; i < 3; ++i) {
    const int code = start(log, options, kLogSelftestPhase, data, std::nullopt);
    texts[i] = read_all(now);
    const std::vector<std::filesystem::path> files = logs_in(data);
    const std::vector<std::string> lines = lines_of(texts[i]);
    const bool clean = last_line(lines).find("exit: clean") != std::string::npos;
    const bool fresh = !lines.empty() && lines[0].find("Rose Garden's log.") != std::string::npos;
    bool kept = true;
    if (i == 0) kept = files.size() == 1 && !std::filesystem::exists(old, ec);
    if (i > 0) kept = files.size() == 2 && read_all(old) == texts[i - 1] && texts[i] != texts[i - 1];
    if (i == 2) kept = kept && read_all(old) != texts[0];
    const bool good = code == 0 && clean && fresh && kept;
    ok = ok && good;
    note += " (" + std::to_string(i + 1) + ") " + std::to_string(files.size()) + " log file" + (files.size() == 1 ? "" : "s") +
            (i == 0 ? ", rose-garden.log alone" : kept ? ", rose-garden.old.log the start before's" : "") +
            (good ? "" : std::string(" NOT AS IT SHOULD BE:") + (code == 0 ? "" : " it ended with " + std::to_string(code)) +
                             (clean ? "" : " its log does not end on a clean exit") +
                             (fresh ? "" : " its log does not begin as a new one") +
                             (kept ? "" : " the files kept are not the start before's alone"));
  }
  // The limit, and a line said again and again: the log as the program writes it, in a folder of its own.
  const std::filesystem::path big = work / "data-limit";
  std::filesystem::create_directories(big, ec);
  runlog::open(big);
  for (int i = 0; i < 500; ++i) runlog::line("the same line, said again and again");
  runlog::line("the line after the repeats");
  // Written through as each line is said: in the file while it is still open.
  const bool through = read_all(big / runlog::kFileName).find("the line after the repeats") != std::string::npos;
  for (int i = 0; i < 40000; ++i)
    runlog::line("a line of its own, number " + std::to_string(i) + ", to fill the log past its limit");
  // An error that ends the program, said once the log is full (as App::run says one): still written.
  runlog::end_line("error: the program stops on an error: the self-test's, past the limit");
  runlog::close("exit: clean, the program ends normally");
  const uintmax_t size = std::filesystem::file_size(big / runlog::kFileName, ec);
  const std::string text = read_all(big / runlog::kFileName);
  const std::vector<std::string> lines = lines_of(text);
  int same = 0;
  bool counted = false, full = false, error_after = false;
  for (const std::string &l : lines) {
    error_after = error_after || (full && l.find("the self-test's, past the limit") != std::string::npos);
    same += l.find("the same line, said again and again") != std::string::npos;
    counted = counted || l.find("(the line above was said 499 more times") != std::string::npos;
    full = full || l.find("The log has reached its limit of 1 MB") != std::string::npos;
  }
  const bool ended = last_line(lines).find("exit: clean") != std::string::npos;
  const bool stopped = size <= runlog::kLimit && size + 16 * 1024 >= runlog::kLimit &&
                       text.find("number 39999,") == std::string::npos;
  std::filesystem::remove_all(big, ec);
  ok = ok && through && same == 1 && counted && full && ended && stopped && error_after;
  note += "; then 500 times the same line and 40,000 lines more (about 3 MB): the line is written " +
          std::to_string(same) + " time" + (same == 1 ? "" : "s") + (counted ? " with its count" : " and NOT counted") +
          ", lines are " + (through ? "in the file as they are said" : "NOT in the file while it is open") +
          ", the file stops at " + std::to_string(size) + " bytes (limit " + std::to_string(runlog::kLimit) + ") " +
          (stopped ? "" : "NOT AS IT SHOULD ") + (full ? "with a line that says so" : "WITHOUT a line that says so") +
          (error_after ? ", an error that ends the program still written after it" : ", an error that ends the program NOT written after it") +
          (ended ? ", and the exit still written last" : ", and the exit NOT written last");
  step.ok = ok;
  step.note = note;
  log.steps.push_back(step);
}

// --- log-no-folder ---

void log_no_folder(SelftestLog &log, const Options &options, const std::filesystem::path &work) {
  SelftestLog::Step step{"log-no-folder", false, "", ""};
  std::error_code ec;
#ifdef _WIN32
  // A data folder that is there, in which this user can write nothing.
  const std::filesystem::path data = work / "data-locked";
  std::filesystem::create_directories(data, ec);
  Settings guided;
  guided.first_run_done = true;
  save_settings(data, guided);
  ReadOnlyFolder lock;
  const std::string locked = lock.lock(data);
  const std::string how = "a data folder this user can write nothing in";
#else
  // A file where the data folder should be: the folder cannot be made.
  const std::filesystem::path data = work / "data-is-a-file";
  std::ofstream(data, std::ios::binary) << "not a folder\n";
  const std::string locked;
  const std::string how = "a file where the data folder should be";
#endif
  const int code = locked.empty() ? start(log, options, kLogNoFolderSelftestPhase, data, *options.game) : -1;
  const std::string problem = runlog::open_problem(), last = runlog::last_stage();
#ifdef _WIN32
  lock.unlock();
#endif
  const bool no_log = !std::filesystem::exists(data / runlog::kFileName, ec);
  step.ok = locked.empty() && code == 0 && !problem.empty() && last == "picture" && no_log;
  step.note = locked.empty()
                  ? "a start with the set and " + how + " " +
                        (code == 0 ? "ran" : "ended with " + std::to_string(code)) + " to its stage \"" + last +
                        "\" (picture: its first picture shown) " +
                        (problem.empty() ? "and did NOT say why it has no log"
                                         : "and said on stderr: no log file: " + problem) +
                        (no_log ? "" : "; a log file IS there")
                  : "the folder could NOT be made read-only: " + locked;
  log.steps.push_back(step);
}

// --- log-crash ---

void log_crash(SelftestLog &log, const Options &options, const std::filesystem::path &work) {
  SelftestLog::Step step{"log-crash", false, "", ""};
  struct Case {
    const char *kind, *stage, *what, *line;
  };
  const Case cases[] = {
      {"fault", "menus", "a write through a null pointer", "crash: "},
      {"terminate", "sound", "std::terminate", "crash: std::terminate was called"},
      {"exception", "window", "an exception out of the start", "error: the program stops on an error: the self-test's"},
  };
  const std::string exe = path_to_utf8(this_program().filename());
  bool ok = true;
  std::string note = "three starts of this program told by --selftest-child to crash:";
  for (const Case &c : cases) {
    std::error_code ec;
    const std::filesystem::path data = work / (std::string("data-") + c.kind), out = work / (std::string("out-") + c.kind);
    std::filesystem::create_directories(data, ec);
    std::string error;
    const int code = run_program(this_program(),
                                 {"--selftest", path_to_utf8(out), "--data", path_to_utf8(data), "--selftest-child",
                                  std::string("crash-") + c.kind},
                                 work, {{"RECOMPLAUNCHER", ""}, {"RECOMPLAUNCHER_DATA", ""}}, 120, error);
    const std::filesystem::path file = data / runlog::kFileName;
    copy_out(file, log.out / (std::string("log-crash-") + c.kind + ".txt"));
    const std::vector<std::string> lines = lines_of(read_all(file));
    const std::string last = last_line(lines);
    // The stage's own line, then the crash as the last line, naming that stage.
    size_t stage_at = lines.size(), crash_at = lines.size();
    for (size_t i = 0; i < lines.size(); ++i) {
      if (stage_at == lines.size() && lines[i].find("start: " + std::string(c.stage)) != std::string::npos) stage_at = i;
      if (lines[i].find(c.line) != std::string::npos) crash_at = i;
    }
    bool good = code != 0 && stage_at < crash_at && crash_at < lines.size();
    if (std::string(c.kind) == "exception") {
      good = good && last.find("error: the program stops") != std::string::npos;
    } else {
      good = good && last.find(c.line) != std::string::npos &&
             last.find("the start had reached: " + std::string(c.stage)) != std::string::npos;
    }
    if (std::string(c.kind) == "fault") good = good && last.find(exe + "+0x") != std::string::npos;
    for (const std::string &l : lines) good = good && l.find("exit: clean") == std::string::npos;
    ok = ok && good;
    note += std::string(" (") + c.what + " at the stage " + c.stage + ") it ended with " + std::to_string(code) +
            (error.empty() ? "" : " (" + error + ")") + "; its log (log-crash-" + c.kind + ".txt) ends: \"" + brief(last) +
            "\"" + (good ? "" : " NOT AS IT SHOULD: the stage's line, then the crash with that stage" +
                                    std::string(std::string(c.kind) == "fault" ? " and its place in " + exe : "") + ", last");
  }
  step.ok = ok;
  step.note = note;
  log.steps.push_back(step);
}

}  // namespace

void log_selftests(SelftestLog &log, const Options &options, bool crash) {
  std::error_code ec;
  const std::filesystem::path work = options.data / (crash ? "selftest-log-crash" : "selftest-log");
  std::filesystem::remove_all(work, ec);
  std::filesystem::create_directories(work, ec);
  if (crash) {
    log_crash(log, options, work);
    return;
  }
  log_start(log, options, work);
  log_rom_refused(log, options, work);
  log_kept(log, options, work);
  log_no_folder(log, options, work);
}

int log_selftest_child(SelftestLog &log, const Options &options) {
  const std::string &what = options.selftest_child;
  // crash-KIND: at the stage the log's self-test looks for (log_crash's cases).
  if (what == "crash-fault") runlog::arm_test_crash("fault", "menus");
  if (what == "crash-terminate") runlog::arm_test_crash("terminate", "sound");
  if (what == "crash-exception") runlog::arm_test_crash("exception", "window");
  return start(log, options, kLogSelftestPhase, options.data, options.game);
}

void App::add_log_steps() {
  auto &S_ = st_->script;
  // Its first picture shown, and a little more: then it ends as a player's start ends.
  S_.push_back([this] { return picture_logged_ && st_->stage_frames >= 20; });
  S_.push_back([this] {
    // A data folder that cannot be written: that settings.toml could not be written is what this start is about.
    if (opt_.selftest_phase == kLogNoFolderSelftestPhase) st_->settings_error.clear();
    // The machine prints its warnings on stderr (runner/, as "ibara-headless: ..."): one printed the same way.
    if (opt_.selftest_child == "log-start")
      std::fprintf(stderr, "ibara-headless: the log's self-test: a line printed on stderr as the machine prints one\n");
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct LogSteps;
}  // namespace

template <>
void App::group_steps<LogSteps>() {
  add_log_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p == kLogSelftestPhase || p == kLogNoFolderSelftestPhase; }, &App::group_steps<LogSteps>);
[[maybe_unused]] const bool kLogGroup = selftest_group("log", 340, [](SelftestRun &r) {
  log_selftests(r.log, r.options, false);
});
[[maybe_unused]] const bool kLogCrashGroup = selftest_group("log-crash", 350, [](SelftestRun &r) {
  log_selftests(r.log, r.options, true);
});

}  // namespace

}  // namespace rg
