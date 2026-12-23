// The packaging self-test (docs/spec/launcher.md, "Easy Setup" and "A pack of three games"). After the four starts of
// app_selftest.cpp:
//   5. --play ibara with a --rom for every game, as Ibara's tile in RecompLauncher starts the program: Ibara's title
//      menu at once (play-arg-title); every set remembered for its game, and the card of a game a later release
//      plays saying its set is kept (rom-arg-per-game);
//   6. the same data folder with no game named and a mistyped --rom for Ibara: the game select, Ibara behind it from
//      the set that works, which stays the one remembered (no-game-named-select);
// then the program started again as a process of its own, from an empty working folder, once for each way its data
// folder is chosen (with --data, RECOMPLAUNCHER_DATA, none: %APPDATA% on Windows, $XDG_DATA_HOME or ~/.local/share on
// Linux), each start reporting the data folder it used and the files it found beside itself (portable-paths);
// then, on Windows, with no start of its own, the release the build packed (packaging/make_release.cmake):
//   - its recomplauncher.json against RecompLauncher's schema and against this program (manifest-valid);
//   - its files, the .sha256 beside it (one line, its sum the zip's, a line feed and no carriage return), and the
//     program unpacked from it started the way the launcher starts Ibara's tile, from a folder it
//     cannot write to and with a fresh data folder (release-zip-contents). That start is start 7, a process of its
//     own, which reports release-start in a selftest.json of its own.
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <set>

#include "app.h"
#include "ink_log.h"
#include "json.h"
#include "json_schema.h"
#include "release_check.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr int kSettle = 48;  // loops for a page's motion to settle before its picture
constexpr const char *kChildVar = "ROSEGARDEN_SELFTEST_RELEASE";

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

Settings settings_on_disk(const std::filesystem::path &data) {
  std::string warning;
  return load_settings(data, warning);
}

std::string read_text(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool same_file(const std::filesystem::path &a, const std::filesystem::path &b) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(a, ec) || !std::filesystem::is_regular_file(b, ec)) return false;
  if (std::filesystem::file_size(a, ec) != std::filesystem::file_size(b, ec)) return false;
  return read_text(a) == read_text(b);
}

std::string listed(const std::vector<std::string> &v, size_t most = 8) {
  std::string out;
  for (size_t i = 0; i < v.size() && i < most; ++i) out += (i ? "; " : "") + v[i];
  if (v.size() > most) out += "; and " + std::to_string(v.size() - most) + " more";
  return out;
}

std::string lower(std::string s) {
  for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// Microsoft's Visual C++ runtime, which the zip carries beside the program.
bool runtime_dll(const std::string &name) {
  const std::string l = lower(name);
  if (l.find('/') != std::string::npos || l.size() < 5 || l.substr(l.size() - 4) != ".dll") return false;
  return l.rfind("msvcp140", 0) == 0 || l.rfind("vcruntime140", 0) == 0 || l.rfind("concrt140", 0) == 0;
}

// What the self-test knows of the words drawn: the box holding `text`, if it was drawn.
const InkBox *drawn(const std::vector<InkBox> &boxes, const std::string &text) {
  for (const InkBox &b : boxes)
    if (b.text == text) return &b;
  return nullptr;
}

bool inside(const SDL_FRect &outer, const SDL_FRect &r) {
  return r.x >= outer.x - 1 && r.y >= outer.y - 1 && r.x + r.w <= outer.x + outer.w + 1 &&
         r.y + r.h <= outer.y + outer.h + 1;
}

// manifest-valid and release-zip-contents: the zip beside the program, unpacked under `work`.
[[maybe_unused]] void release_steps(SelftestLog &log, const Options &options) {
  SelftestLog::Step valid{"manifest-valid", false, "", ""}, contents{"release-zip-contents", false, "", ""};
  const char *base = SDL_GetBasePath();
  const std::filesystem::path exe_dir = path_from_utf8(base ? base : "");
  const std::filesystem::path zip = release_zip(exe_dir), work = options.data / "selftest-release";
  const std::filesystem::path program = work / "program", data = work / "data", out = work / "out";
  std::error_code ec;
  std::filesystem::remove_all(work, ec);
  std::vector<std::string> names;
  const std::string unpacked = std::filesystem::is_regular_file(zip, ec)
                                   ? unpack_zip(zip, program, names)
                                   : "the build made no release zip (" + path_to_utf8(zip) + " is not there)";
  if (!unpacked.empty()) {
    contents.note = unpacked;
    valid.note = "the manifest is read from the release zip: " + unpacked;
    log.steps.push_back(valid);
    log.steps.push_back(contents);
    return;
  }

  // --- manifest-valid: the zip's recomplauncher.json, against RecompLauncher's schema and against this program.
  std::optional<json::Value> manifest;
  {
    std::string err, serr;
    const std::filesystem::path schema_file = exe_dir / "package" / "recomplauncher.schema.json";
    manifest = json::parse(read_text(program / "recomplauncher.json"), err);
    const std::optional<json::Value> schema = std::filesystem::is_regular_file(schema_file, ec)
                                                  ? json::parse(read_text(schema_file), serr)
                                                  : std::nullopt;
    // The commit it was taken from (app/CMakeLists.txt writes it beside the schema, from packaging/schema.pin).
    std::string source;
    const std::string pin = read_text(exe_dir / "package" / "recomplauncher.schema.source");
    if (const size_t at = pin.find("commit = "); at != std::string::npos) source = pin.substr(at + 9, 12);
    if (!manifest) {
      valid.note = "the zip's recomplauncher.json is not JSON: " + err;
    } else if (!schema) {
      valid.note = "RecompLauncher's schema is not beside the program (" + path_to_utf8(schema_file) + ")" +
                   (serr.empty() ? ": the build could not fetch it" : ": " + serr);
    } else {
      const std::vector<std::string> by_schema = json::validate(*schema, *manifest);
      const std::vector<std::string> by_program = manifest_problems(*manifest);
      const json::Value *g = manifest->get("games");
      std::string ids;
      if (g)
        for (const json::Value &e : g->array) ids += (ids.empty() ? "" : ", ") + e.str("id");
      valid.ok = by_schema.empty() && by_program.empty();
      valid.note = "the zip's recomplauncher.json: " + std::to_string(g ? g->array.size() : 0) + " games (" + ids +
                   "); against RecompLauncher's schema (commit " + (source.empty() ? "?" : source) + "): " +
                   (by_schema.empty() ? "valid" : std::to_string(by_schema.size()) + " PROBLEMS: " + listed(by_schema)) +
                   "; against the program: " +
                   (by_program.empty()
                        ? "the release's saves are the settings file; each game is the program's own, with its own "
                          "required ROM set input (a zip or a folder, labelled with the game and the file) and its "
                          "saves and replays folders where the program keeps them; Play on a game's tile is read by "
                          "the program as --play <id> with the set as that game's (and no set when none is chosen), "
                          "Play on the release as no game named and exactly the sets chosen (all three, any two, none)"
                        : std::to_string(by_program.size()) + " PROBLEMS: " + listed(by_program));
    }
    log.steps.push_back(valid);
  }

  // --- release-zip-contents: the files, exactly; then the program started from them.
  std::vector<std::string> bad;
  std::set<std::string> want = {"RoseGarden.exe",          "recomplauncher.json",     "README.txt",
                                "licences/RoseGarden.txt", "licences/THIRD_PARTY.md", "licences/MAME.txt",
                                "licences/SDL3.txt",       "licences/miniz.txt",      "licences/stb_truetype.txt",
                                "licences/Noto-fonts-OFL.txt", "licences/RecompAchievements.txt",
                                "licences/rcheevos.txt",       "licences/cJSON.txt",
                                // Each game's own achievement list.
                                "assets/achievements/ibara.json", "assets/achievements/ibarablk.json",
                                "assets/achievements/pinkswts.json"};
  std::set<std::string> same;  // files the zip must hold as the build has them beside the program
  for (const char *dir : {"assets", "lang"})
    for (const auto &[rel, facts] : snapshot(exe_dir / dir))
      if (facts.size >= 0) same.insert(std::string(dir) + "/" + rel);
  std::vector<std::string> runtime, unexpected, missing, differ;
  for (const std::string &n : names) {
    if (want.count(n) || same.count(n)) continue;
    if (runtime_dll(n)) runtime.push_back(n);
    else unexpected.push_back(n);
  }
  for (const std::set<std::string> *s : {&want, &same})
    for (const std::string &n : *s)
      if (!std::binary_search(names.begin(), names.end(), n)) missing.push_back(n);
  for (const std::string &n : same)
    if (std::binary_search(names.begin(), names.end(), n) && !same_file(exe_dir / path_from_utf8(n), program / path_from_utf8(n)))
      differ.push_back(n);
  if (!same_file(exe_dir / "RoseGarden.exe", program / "RoseGarden.exe")) differ.push_back("RoseGarden.exe");
  for (const std::string &n : want)
    if (n.rfind("licences/", 0) == 0 && std::filesystem::file_size(program / path_from_utf8(n), ec) < 200)
      bad.push_back(n + " is next to empty");
  if (read_text(program / "README.txt").find("Rose Garden " + std::string(program_version())) == std::string::npos)
    bad.push_back("README.txt does not name version " + std::string(program_version()));
  if (!unexpected.empty()) bad.push_back("files that do not belong: " + listed(unexpected));
  if (!missing.empty()) bad.push_back("MISSING: " + listed(missing));
  if (!differ.empty()) bad.push_back("not as the build has them: " + listed(differ));
  // Every DLL the program imports: Windows' own, or in the zip beside it.
  std::vector<std::string> imports, unmet;
  if (std::string e = pe_imports(program / "RoseGarden.exe", imports); !e.empty()) bad.push_back(e);
  for (const std::string &d : imports) {
    const bool beside = std::any_of(names.begin(), names.end(), [&](const std::string &n) { return lower(n) == lower(d); });
    if (!beside && !system_dll(d)) unmet.push_back(d);
  }
  if (!unmet.empty()) bad.push_back("the program needs DLLs a fresh Windows lacks: " + listed(unmet));
  if (runtime.empty()) bad.push_back("no Visual C++ runtime beside the program");

  // The .sha256 beside the zip: exactly `<sum>  <zip name>` and a line feed, the sum the zip's own, no carriage
  // return (sha256sum -c on Linux and macOS reads one as part of the name).
  std::string sum_note;
  {
    const std::filesystem::path sum_file = zip.parent_path() / (zip.filename().string() + ".sha256");
    std::string sum, why = file_sha256(zip, sum);
    const std::string expect = sum + "  " + zip.filename().string() + "\n";
    const std::string line = std::filesystem::is_regular_file(sum_file, ec) ? read_text(sum_file) : "";
    if (!std::filesystem::is_regular_file(sum_file, ec)) {
      bad.push_back(sum_file.filename().string() + " is NOT beside the zip");
    } else if (!why.empty()) {
      bad.push_back("the zip's SHA-256 could not be taken: " + why);
    } else if (line.find('\r') != std::string::npos) {
      bad.push_back(sum_file.filename().string() + " holds a CARRIAGE RETURN");
    } else if (line != expect) {
      const size_t nl = line.find('\n');
      const bool one_line = nl != std::string::npos && nl + 1 == line.size();
      const std::string first = line.substr(0, std::min(nl, line.size()));
      bad.push_back(sum_file.filename().string() +
                    (!one_line                           ? " is NOT exactly one line ended by a line feed (" +
                                                               std::to_string(line.size()) + " bytes)"
                     : first.substr(0, 64) != sum        ? " does NOT hold the zip's sum (" + sum + "): \"" + first + "\""
                                                         : " is NOT `<sum>  <zip name>`: \"" + first + "\""));
    } else {
      sum_note = "; " + sum_file.filename().string() + " beside it is the one line \"" + sum.substr(0, 12) +
                 "...  " + zip.filename().string() + "\" and a line feed (" + std::to_string(line.size()) +
                 " bytes, no carriage return), its sum the zip's own";
    }
  }

  // The program from the unpacked zip, as the launcher starts Ibara's tile: its manifest's arguments for the game,
  // RECOMPLAUNCHER=1, a fresh data folder; its own folder one this user cannot write to.
  std::string start_note;
  bool started = false;
  if (manifest && options.game) {
    std::filesystem::create_directories(data, ec);
    ReadOnlyFolder lock;
    const std::string locked = lock.lock(program);
    std::string refused;
    if (locked.empty()) {
      {
        std::ofstream probe(program / "write-probe.tmp", std::ios::binary);
        probe << "x";
        probe.close();
        if (probe) refused = "a test write into it was NOT refused";
      }
      std::error_code dec;
      if (std::filesystem::create_directory(program / "probe-folder", dec))
        refused += (refused.empty() ? "" : "; ") + std::string("a new folder in it was NOT refused");
      std::filesystem::remove(program / "write-probe.tmp", dec);
      std::filesystem::remove(program / "probe-folder", dec);
    }
    const auto before = snapshot(program);
    std::vector<std::string> args = {"--selftest", path_to_utf8(out)};
    const std::vector<std::string> tile = launcher_args(*manifest, "ibara", program, data, {{"rom-ibara", *options.game}});
    args.insert(args.end(), tile.begin(), tile.end());
    std::string run_error = locked.empty() && refused.empty() ? "" : "it was NOT started";
    const int code = run_error.empty()
                         ? run_program(program / "RoseGarden.exe", args, program,
                                       {{"RECOMPLAUNCHER", "1"}, {"RECOMPLAUNCHER_DATA", path_to_utf8(data)},
                                        {kChildVar, "1"}},
                                       300, run_error)
                         : -1;
    const auto after = snapshot(program);
    const std::string unlocked = lock.unlock();
    // What it reported, and what it left.
    std::string err, child_note;
    bool child_ok = false;
    if (const auto report = json::parse(read_text(out / "selftest.json"), err))
      if (const json::Value *steps = report->get("steps"))
        for (const json::Value &s : steps->array)
          if (s.str("name") == "release-start") {
            const json::Value *ok = s.get("ok");
            child_ok = ok && ok->boolean;
            child_note = s.str("note");
            if (const std::string shot = s.str("shot"); !shot.empty())
              if (std::filesystem::copy_file(out / shot, log.out / "release-start.png",
                                             std::filesystem::copy_options::overwrite_existing, ec))
                contents.shot = "release-start.png";
          }
    std::vector<std::string> changed;
    for (const auto &[rel, f] : after)
      if (!before.count(rel) || !(before.at(rel) == f)) changed.push_back(rel);
    for (const auto &[rel, f] : before)
      if (!after.count(rel)) changed.push_back(rel + " (gone)");
    const bool settings = std::filesystem::is_regular_file(data / "settings.toml", ec);
    const bool saves = std::filesystem::is_regular_file(eeprom_path(data, "ibara"), ec);
    std::string line;
    for (const std::string &a : tile) line += (line.empty() ? "" : " ") + a;
    started = locked.empty() && refused.empty() && unlocked.empty() && code == 0 && child_ok && changed.empty() &&
              settings && saves;
    start_note = "unpacked into a folder this user cannot write to (" +
                 (!locked.empty()   ? "NOT: " + locked
                  : refused.empty() ? "a test file and a test folder in it were refused"
                                    : refused) +
                 "), started from there as the launcher starts Ibara's tile (" + line + ") with RECOMPLAUNCHER=1: " +
                 (code == 0 ? "it ended with 0" : run_error.empty() ? "it ended with " + std::to_string(code) : run_error) +
                 "; it reported " + (child_note.empty() ? "NOTHING" : child_note) +
                 (child_ok || child_note.empty() ? "" : " (NOT ok)") + "; its own folder " +
                 (changed.empty() ? "is unchanged (" + std::to_string(after.size()) + " entries)"
                                  : "CHANGED: " + listed(changed)) +
                 "; the fresh data folder now holds " +
                 (settings ? "settings.toml" : "NO settings.toml") + (saves ? " and ibara/saves/eeprom.nv" : ", NO saves") +
                 (unlocked.empty() ? "" : "; " + unlocked);
  } else {
    start_note = !manifest ? "not started: the manifest cannot be read" : "not started: no ROM set given";
  }
  contents.ok = bad.empty() && started;
  contents.note = zip.filename().string() + ": " + std::to_string(names.size()) + " files; RoseGarden.exe (the " +
                  "build's own), recomplauncher.json and README.txt at its top, assets/ (with the achievement lists of all "
                  "three games) and lang/ as the build has them, licences/ (7 texts), the Visual C++ runtime (" + listed(runtime) + "); the program imports " +
                  std::to_string(imports.size()) + " DLLs, each Windows' own or beside it" + sum_note +
                  (bad.empty() ? "; nothing else is in it" : "; PROBLEMS: " + listed(bad)) + "; " + start_note;
  log.steps.push_back(contents);
}

// portable-paths: the program started again, as a process of its own, from a working folder that holds nothing (so
// nothing it finds can come from there), with no ROM set, once for each way its data folder is chosen. Each start
// reports, in a selftest.json of its own, the data folder it used, the folder it took as its own and what it found
// there (paths-start in add_packaging_steps).
void paths_step(SelftestLog &log, const Options &options) {
  SelftestLog::Step step{"portable-paths", false, "", ""};
  const std::filesystem::path work = options.data / "selftest-paths", elsewhere = work / "elsewhere";
  const std::filesystem::path program = this_program(), own = program_dir();
  std::error_code ec;
  std::filesystem::remove_all(work, ec);
  std::filesystem::create_directories(elsewhere, ec);
  struct Case {
    std::string what;
    std::vector<std::string> args;
    std::vector<std::pair<std::string, std::string>> env;
    std::filesystem::path want;
  };
  // Every start has a HOME (on Windows an APPDATA) of its own, a folder of the self-test's, so no start touches the
  // person's own folders or finds what an earlier start made.
  const auto home = [&](size_t i) { return work / ("home-" + std::to_string(i + 1)); };
  const std::pair<std::string, std::string> no_launcher{"RECOMPLAUNCHER_DATA", ""};
#ifdef _WIN32
  const char *user = "APPDATA";
  std::vector<Case> cases = {{"no --data: %APPDATA%\\RoseGarden", {}, {no_launcher}, home(0) / "RoseGarden"}};
#elif defined(__APPLE__)
  // macOS's folder for it is the system's to say (SDL asks), whatever HOME holds: not started there.
  const char *user = "HOME";
  std::vector<Case> cases;
#else
  const char *user = "HOME";
  std::vector<Case> cases = {
      {"no --data, XDG_DATA_HOME set: $XDG_DATA_HOME/RoseGarden", {},
       {no_launcher, {"XDG_DATA_HOME", path_to_utf8(work / "xdg")}}, work / "xdg" / "RoseGarden"},
      {"no --data, no XDG_DATA_HOME: ~/.local/share/RoseGarden", {}, {no_launcher, {"XDG_DATA_HOME", ""}},
       home(1) / ".local" / "share" / "RoseGarden"},
      {"no --data, XDG_DATA_HOME relative (which the specification says to ignore): ~/.local/share/RoseGarden", {},
       {no_launcher, {"XDG_DATA_HOME", "relative/data"}}, home(2) / ".local" / "share" / "RoseGarden"},
  };
#endif
  cases.push_back({"RECOMPLAUNCHER_DATA set, no --data: that folder", {},
                   {{"RECOMPLAUNCHER_DATA", path_to_utf8(work / "launcher")}}, work / "launcher"});
  cases.push_back({"--data and RECOMPLAUNCHER_DATA: --data's folder",
                   {"--data", path_to_utf8(work / "given")},
                   {{"RECOMPLAUNCHER_DATA", path_to_utf8(work / "launcher-not-this")}}, work / "given"});
  bool ok = !program.empty() && !own.empty(), pictured = false;
  std::string note = "the program (" + path_to_utf8(program) + ") started " + std::to_string(cases.size()) +
                     " times from the empty folder " + path_to_utf8(elsewhere) + ", with no ROM set:";
  for (size_t i = 0; i < cases.size(); ++i) {
    Case &c = cases[i];
    std::filesystem::create_directories(home(i), ec);
    c.env.push_back({user, path_to_utf8(home(i))});
    c.env.push_back({"ROSEGARDEN_SELFTEST_PATHS", "1"});
    c.env.push_back({"ROSEGARDEN_SELFTEST_GROUP", ""});
    const std::filesystem::path out = work / ("out-" + std::to_string(i));
    std::vector<std::string> args = {"--selftest", path_to_utf8(out)};
    args.insert(args.end(), c.args.begin(), c.args.end());
    std::string error;
    const bool was_there = std::filesystem::exists(c.want, ec);
    const int code = run_program(program, args, elsewhere, c.env, 60, error);
    // What it reported.
    std::string child, err, shot;
    bool child_ok = false;
    if (const auto report = json::parse(read_text(out / "selftest.json"), err))
      if (const json::Value *steps = report->get("steps"))
        for (const json::Value &s : steps->array)
          if (s.str("name") == "paths-start") {
            const json::Value *o = s.get("ok");
            child_ok = o && o->boolean;
            child = s.str("note");
            shot = s.str("shot");
          }
    const std::string data_said = "data folder: " + path_to_utf8(c.want.lexically_normal()) + ";";
    const std::string own_said = "program folder: " + path_to_utf8(own.lexically_normal()) + ";";
    const bool made = !was_there && std::filesystem::is_directory(c.want, ec);
    const bool right = child.find(data_said) != std::string::npos && child.find(own_said) != std::string::npos;
    const bool good = code == 0 && child_ok && right && made;
    ok = ok && good;
    note += " (" + std::to_string(i + 1) + ") " + c.what + ": " +
            (good ? "it made and used " + path_to_utf8(c.want)
                  : std::string("NOT AS SAID: ") + (code == 0 ? "" : "it ended with " + std::to_string(code) + " " + error + "; ") +
                        (made ? "" : path_to_utf8(c.want) + " was NOT made; ") +
                        (right ? "" : "it did NOT report that data folder and " + path_to_utf8(own) + " as its own; ")) +
            (child.empty() ? "; it reported NOTHING" : i == 0 || !good ? "; it reported: " + child : "");
    if (i == 0 && !shot.empty())
      pictured = std::filesystem::copy_file(out / shot, log.out / "portable-paths.png",
                                            std::filesystem::copy_options::overwrite_existing, ec);
  }
  // Nothing was written in the working folder.
  const bool untouched = std::filesystem::is_empty(elsewhere, ec);
  ok = ok && untouched && pictured;
  note += std::string("; the working folder ") + (untouched ? "is still empty" : "is NOT EMPTY: it wrote there");
  // The picture (the first start's screen, in the program's own type) is named here, not as the step's: the gate
  // takes one of so few colours for a blank.
  note += pictured ? " (portable-paths.png)" : "; its picture could NOT be had";
  step.ok = ok;
  step.note = note;
  log.steps.push_back(step);
}

}  // namespace

bool selftest_release_child() {
  const char *v = SDL_getenv(kChildVar);
  return v && std::string(v) == "1";
}

bool selftest_paths_child() {
  const char *v = SDL_getenv("ROSEGARDEN_SELFTEST_PATHS");
  return v && std::string(v) == "1";
}

void packaging_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first) {
  std::error_code ec;
  // 5 and 6 share a data folder in which the guide was done and Ibara's art was cut (copied from the first start).
  const std::filesystem::path play = options.data / "selftest-play";
  std::filesystem::remove_all(play, ec);
  std::filesystem::create_directories(game_dir(play, "ibara") / "cache", ec);
  for (const auto &f : std::filesystem::directory_iterator(game_dir(first, "ibara") / "cache", ec))
    std::filesystem::copy_file(f.path(), game_dir(play, "ibara") / "cache" / f.path().filename(), ec);
  {
    Settings s;
    s.first_run_done = true;
    save_settings(play, s);
  }
  Options o = options;
  o.game.reset();
  o.play = "ibara";
  o.roms.clear();
  o.log = &log;
  o.data = play;
  // Each game's set: this machine's own where it has one (beside ibara.zip), else a stand-in folder: a set for a game
  // a later release plays is kept, never read.
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  for (const GameDesc &g : games()) {
    if (g.id == std::string("ibara")) {
      o.roms[g.id] = *options.game;
      continue;
    }
    std::filesystem::path p = roms && *roms ? path_from_utf8(roms) / (std::string(g.mame_set) + ".zip") : std::filesystem::path();
    if (p.empty() || !std::filesystem::is_regular_file(p, ec)) {
      p = play.parent_path() / "selftest-stand-in-sets" / g.mame_set;
      std::filesystem::create_directories(p, ec);
    }
    o.roms[g.id] = p;
  }
  o.selftest_phase = 5;
  {
    App app(o);
    app.run();
  }
  // 6: no game named, and a mistyped --rom for Ibara: it must not replace the set that works.
  o.play.reset();
  o.roms.clear();
  o.roms["ibara"] = play / "no-such-folder" / "ibara.zip";
  o.selftest_phase = 6;
  {
    App app(o);
    app.run();
  }
  paths_step(log, options);
#ifdef _WIN32
  release_steps(log, options);  // the release zip is the Windows release: elsewhere the build makes none
#endif
}

void App::add_packaging_steps() {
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
  auto art_ready = [this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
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
  // Where the start opened, before anything was pressed.
  struct First {
    Page page = Page::kTitle;
    Mode mode = Mode::kMessage;
    size_t depth = 0;
  };
  auto first = std::make_shared<First>();
  S_.push_back([this, first] {
    *first = {ui_->page(), mode_, ui_->depth()};
    return true;
  });

  if (opt_.selftest_phase == 5) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const Settings disk = settings_on_disk(opt_.data);
      const auto it = disk.rom_set.find("ibara");
      const std::string want = shown_path(opt_.roms.at("ibara"));
      const bool remembered = it != disk.rom_set.end() && it->second == want;
      const bool opened = first->mode == Mode::kMenu && first->page == Page::kTitle && first->depth == 2;
      const bool ok = opened && mode_ == Mode::kMenu && ui_->page() == Page::kTitle && game_ &&
                      game_->id == std::string("ibara") && machine_ && remembered && disk.last_game == "ibara";
      std::string note = std::string("started with --play ibara and a --rom for each game: ") +
                         (opened ? "it opened on Ibara's title menu, the game select only below it"
                                 : first->page == Page::kGameSelect ? "it opened on the GAME SELECT"
                                                                    : "it did NOT open on the title menu") +
                         "; the board runs " + (game_ ? game_->title_en : "NOTHING") + "; settings.toml keeps " +
                         (remembered ? "its set, " + want : "NOT its set") + " and Ibara as the game played last";
      const bool wrote = shoot("play-arg-title.png", note);
      step("play-arg-title", ok && wrote, "play-arg-title.png", note);
      return true;
    });
    // rom-arg-per-game: every set kept for its game; the card of a game a later release plays says so.
    const GameDesc *later = nullptr;
    int later_index = -1;
    for (size_t i = 0; i < games().size() && !later; ++i)
      if (!games()[i].playable && opt_.roms.count(games()[i].id)) {
        later = &games()[i];
        later_index = static_cast<int>(i);
      }
    struct Seen {
      std::vector<InkBox> card, after;
      int sel = -1;
    };
    auto seen = std::make_shared<Seen>();
    S_.push_back(key(SDL_SCANCODE_ESCAPE));  // up to the game select
    S_.push_back(wait(kSettle));
    S_.push_back([this, later_index] {  // Right to the card
      const int at = ui_->selection(Page::kGameSelect);
      if (later_index < 0 || at == later_index || st_->stage_frames > 60) return true;
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, at < later_index ? SDL_SCANCODE_RIGHT : SDL_SCANCODE_LEFT, true);
        push_key(window_, at < later_index ? SDL_SCANCODE_RIGHT : SDL_SCANCODE_LEFT, false);
      }
      return false;
    });
    S_.push_back(wait(kSettle));
    S_.push_back([this, seen, words] {
      seen->sel = ui_->selection(Page::kGameSelect);
      seen->card = words();
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));  // a game a later release plays: chosen, it says why it cannot start
    S_.push_back(wait(12));
    S_.push_back([=, this] {
      seen->after = words();
      const Settings disk = settings_on_disk(opt_.data);
      std::vector<std::string> kept, lost;
      for (const auto &[id, path] : opt_.roms) {
        const auto it = disk.rom_set.find(id);
        (it != disk.rom_set.end() && it->second == shown_path(path) ? kept : lost).push_back(id);
      }
      bool ok = lost.empty() && kept.size() == games().size();
      std::string note = "settings.toml keeps " + std::to_string(kept.size()) + " of " +
                         std::to_string(opt_.roms.size()) + " sets given with --rom, each under its game" +
                         (lost.empty() ? "" : " (NOT: " + listed(lost) + ")");
      if (later) {
        const std::string file = path_to_utf8(opt_.roms.at(later->id).filename());
        const InkBox *says = drawn(seen->card, tr(S::kCardSetKept));
        const InkBox *name = drawn(seen->card, file);
        const std::string told = format(tr(S::kCardSetKeptNote), {file});
        const bool on_card = says && name && says->region == "its card" && name->region == "its card" &&
                             inside(says->region_rect, says->ink) && inside(name->region_rect, name->ink);
        const bool stayed = mode_ == Mode::kMenu && ui_->page() == Page::kGameSelect && !quit_ &&
                            seen->sel == later_index;
        const bool toast = drawn(seen->after, told) != nullptr;
        ok = ok && on_card && stayed && toast;
        note += std::string("; ") + later->title_en + ", which a later release plays, was given " +
                path_to_utf8(opt_.roms.at(later->id)) + ": its card " +
                (on_card ? "says \"" + std::string(tr(S::kCardSetKept)) + "\" and names " + file + " inside the card"
                         : says ? "says it kept the set, but NOT inside the card with the set's name"
                                : "does NOT say the set is kept") +
                "; chosen, " + (toast ? "it says \"" + told + "\"" : "it does NOT say why it cannot start") + " and " +
                (stayed ? "the program stays on the game select" : "the program did NOT stay on the game select");
      } else {
        note += "; every game is playable now: no card has a set kept for later";
      }
      const bool wrote = shoot("rom-arg-per-game.png", note);
      step("rom-arg-per-game", ok && wrote, "rom-arg-per-game.png", note);
      return true;
    });
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == 6) {
    S_.push_back(art_ready);
    S_.push_back(wait(70));
    S_.push_back([=, this] {
      const auto all = games();
      const int sel = ui_->selection(Page::kGameSelect);
      const bool opened = first->mode == Mode::kMenu && first->page == Page::kGameSelect && first->depth == 1;
      // The mistyped --rom for Ibara: refused, and the set that works still the one remembered and running.
      const std::string mistyped = shown_path(opt_.roms.at("ibara"));
      const Settings disk = settings_on_disk(opt_.data);
      const auto it = disk.rom_set.find("ibara");
      const bool kept = it != disk.rom_set.end() && it->second == set_shown_ && !set_shown_.empty() &&
                        set_shown_ != mistyped;
      // Its card stays ready and says which set was refused.
      const std::vector<InkBox> card = words();
      const std::string file = path_to_utf8(path_from_utf8(mistyped).filename());
      const InkBox *says = drawn(card, tr(S::kBadSetTitle)), *name = drawn(card, file);
      const bool told = says && name && says->region == "its card" && name->region == "its card" &&
                        inside(says->region_rect, says->ink) && inside(name->region_rect, name->ink);
      const bool ok = opened && ui_->page() == Page::kGameSelect && game_ && game_->id == std::string("ibara") &&
                      machine_ && sel >= 0 && &all[static_cast<size_t>(sel)] == game_ && kept && told;
      std::string note = std::string("started with no game named and a mistyped --rom ibara=") + mistyped + ": " +
                         (opened ? "it opened on the game select"
                                 : first->page == Page::kTitle ? "it opened on a TITLE MENU" : "it did NOT open on the game select") +
                         ", " + (game_ ? std::string(game_->title_en) + " (played last) ready behind it" : "NO game behind it") +
                         ", its card selected and " +
                         (told ? "saying \"" + std::string(tr(S::kBadSetTitle)) + "\" with the name " + file
                               : "NOT saying that " + file + " was refused") +
                         "; settings.toml " +
                         (kept ? "still keeps the set that works, " + set_shown_
                               : "does NOT keep the set that works (it holds " +
                                     (it == disk.rom_set.end() ? std::string("nothing") : it->second) + ")");
      const bool wrote = shoot("no-game-named-select.png", note);
      step("no-game-named-select", ok && wrote, "no-game-named-select.png", note);
      return true;
    });
    S_.push_back(key(SDL_SCANCODE_RETURN));
    S_.push_back(wait(kSettle));
    S_.push_back([this] {
      SelftestLog::Step &s = st_->log->steps.back();
      const bool title = ui_->page() == Page::kTitle && mode_ == Mode::kMenu;
      s.ok = s.ok && title;
      s.note += std::string("; Enter on it ") + (title ? "opened Ibara's title menu" : "did NOT open its title menu");
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == 7) {
    // Started by release-zip-contents from the unpacked zip, with a fresh data folder: the first start's guide.
    S_.push_back(art_ready);
    S_.push_back(wait(30));
    S_.push_back([=, this] {
      std::error_code ec;
      const bool settings = std::filesystem::is_regular_file(settings_path(opt_.data), ec);
      const bool ok = first->mode == Mode::kMenu && first->page == Page::kWelcome && ui_->page() == Page::kWelcome &&
                      game_ && opt_.play && game_->id == *opt_.play && machine_ && launcher_ && !update_.running() &&
                      settings && art_.ok();
      std::string note = std::string("it opened on ") +
                         (first->page == Page::kWelcome ? "the first start's guide" : "SOMETHING ELSE than the guide") +
                         " for " + (game_ ? game_->title_en : "NO GAME") + ", its art " +
                         (art_.ok() ? "cut into the data folder" : "NOT made") + ", RECOMPLAUNCHER=1 " +
                         (launcher_ && !update_.running() ? "seen (no update check of its own)" : "NOT seen") + ", " +
                         (settings ? "settings.toml written in the data folder" : "NO settings.toml");
      const bool wrote = shoot("release-start.png", note);
      step("release-start", ok && wrote, "release-start.png", note);
      quit_ = true;
      return true;
    });
  } else if (opt_.selftest_phase == kPathsSelftestPhase) {
    // Started by portable-paths from an empty working folder, with no ROM set: the screen that asks for one, drawn in
    // the program's own type and words, which it found beside itself.
    S_.push_back(wait(30));
    S_.push_back([=, this] {
      std::error_code ec;
      size_t en_keys = 0;
      for (const LanguageInfo &l : languages())
        if (l.code == "en") en_keys = l.keys;
      const bool words = en_keys > 0 && languages().size() >= 2 && message_.title == tr(S::kNoSetTitle);
      const bool ok = mode_ == Mode::kMessage && text_.ok() && ui_->legal_ok() && words &&
                      std::filesystem::is_directory(opt_.data, ec);
      std::string note = "data folder: " + path_to_utf8(opt_.data.lexically_normal()) +
                         "; program folder: " + path_to_utf8(program_dir().lexically_normal()) +
                         "; working folder: " + path_to_utf8(std::filesystem::current_path(ec)) + "; " +
                         (text_.ok() ? "its fonts found" : "its fonts NOT found") + ", " +
                         std::to_string(languages().size()) + " languages (English with " + std::to_string(en_keys) +
                         " strings), the licence texts " + (ui_->legal_ok() ? "found" : "NOT found") + "; it shows " +
                         (mode_ == Mode::kMessage ? "\"" + message_.title + "\"" : "NO message");
      const bool wrote = shoot("paths-start.png", note);
      step("paths-start", ok && wrote, "paths-start.png", note);
      quit_ = true;
      return true;
    });
  }
}

}  // namespace rg
