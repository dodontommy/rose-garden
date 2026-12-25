// The self-test's group `release` (selftest_groups.h), on its own, checks the release the build packed:
//   - on Windows the zip (packaging/make_release.cmake): its recomplauncher.json against RecompLauncher's schema and
//     against this program (manifest-valid); its files, the program the launcher runs from it, the .sha256 beside it
//     (one line, its sum the zip's, a line feed and no carriage return), and the program unpacked from it started the
//     way the launcher starts Ibara's tile, from a folder it cannot write to and with a fresh data folder
//     (release-zip-contents). That start is start 7, a process of its own, which reports release-start in a
//     selftest.json of its own;
//   - on Linux the tarball and the AppImage (packaging/linux/build.py --package), packed from one folder: the
//     manifest at the top of each (manifest-valid); each file's list, nothing else in it, its .sha256, every shared
//     library the program needs a stock system's or beside it, the program the launcher runs from each, and each
//     started where it was unpacked (the AppImage by --appimage-extract, then env -u APPIMAGE squashfs-root/AppRun)
//     from another working folder, writing nothing in its own (release-zip-contents);
//   - on macOS the two zips (make_release.cmake -DSYSTEM=macos), unpacked by ditto: the manifest beside the app in
//     each (manifest-valid); each zip's list, nothing else in it, its .sha256, the app's Info.plist values (plutil),
//     its ad-hoc signature (codesign --verify --strict), its one architecture as the name promises (lipo), macOS 13 as
//     its oldest (otool -l), every library it links macOS's own (otool -L); each app started where it was unpacked
//     from another working folder, where this Mac can run it (the Intel one on Apple Silicon through Rosetta 2), and
//     the native one again with no data folder given (release-zip-contents).
// With no ROM set (the CI workflow has none), each unpacked program is started as Play on the release with no set
// chosen, and reports paths-start: the screen asking for a set, the data folder it was given, its own folder.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>

#include "app.h"
#include "clip_codec.h"
#include "ink_log.h"
#include "json.h"
#include "json_schema.h"
#include "release_check.h"
#include "selftest_release.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "utf8.h"

#ifdef __APPLE__
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

namespace rg {

using namespace release_parts;

namespace {

bool same_file(const std::filesystem::path &a, const std::filesystem::path &b) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(a, ec) || !std::filesystem::is_regular_file(b, ec)) return false;
  if (std::filesystem::file_size(a, ec) != std::filesystem::file_size(b, ec)) return false;
  return read_text(a) == read_text(b);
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

// What each licence text in a release's licences/ must say to be that licence and no other: words of the text itself
// as its project ships it (its name or its copyright holders, and a clause of its licence), not of a file name.
struct LicenceText {
  const char *file;
  std::vector<const char *> words;
};
const std::vector<LicenceText> &licence_texts() {
  static const std::vector<LicenceText> texts = {
      {"licences/RoseGarden.txt", {"BSD 3-Clause License", "the Rose Garden authors"}},
      {"licences/MAME.txt", {"MAME 0.289", "BSD-3-Clause", "copyright"}},
      {"licences/SDL3.txt", {"Sam Lantinga", "This software is provided 'as-is'"}},
      {"licences/miniz.txt", {"Rich Geldreich", "Permission is hereby granted"}},
      {"licences/stb_truetype.txt", {"Sean Barrett", "Permission is hereby granted"}},
      {"licences/Noto-fonts-OFL.txt", {"SIL Open Font License", "Version 1.1"}},
      {"licences/RecompAchievements.txt", {"Recomp Achievements License", "Ripalda"}},
      {"licences/rcheevos.txt", {"RetroAchievements", "Permission is hereby granted"}},
      {"licences/cJSON.txt", {"Dave Gamble", "Permission is hereby granted"}},
      {"licences/SLJIT.txt", {"Stack-less Just-In-Time compiler", "Zoltan Herczeg", "Redistributions in binary form"}},
      // The free clip encoder's, where the program links it (Linux, a Mac program for one processor).
      {"licences/libvpx.txt",
       {"The WebM Project authors", "Redistributions in binary form", "Additional IP Rights Grant (Patents)"}},
      {"licences/libopus.txt", {"Xiph.Org", "Redistributions in binary form", "royalty-free patent licenses"}},
      // The AppImage's runtime and what it links (packaging/linux/package.py).
      {"licences/AppImage-runtime.txt", {"AppImage type-2 runtime", "musl", "libfuse", "squashfuse", "Zstandard", "zlib"}},
      // GCC's runtimes, linked statically into the Linux program (make_release.cmake): the exception's own words where
      // the build's system had GCC's copyright file, else at least its name and address.
      {"licences/GCC-runtime.txt", {"libstdc++", "libgcc", "GCC Runtime Library Exception", "gcc-exception-3.1"}},
  };
  return texts;
}

// The release's licences/ as unpacked in `dir`: each text `want` names there holds something (200 bytes at least) and
// is the licence its name says (licence_texts: SLJIT's, which the recompiler links into the program, its name and its
// author's; libvpx's with Google's patent grant; and so on), and no text of licences/ is one that table does not know;
// THIRD_PARTY.md there names every library this build links or ships. What is wrong goes into `bad`, each line led by
// `at`; the count of texts for the step's note.
size_t check_licences(const std::filesystem::path &dir, const std::set<std::string> &want, const std::string &at,
                      std::vector<std::string> &bad) {
  std::error_code ec;
  size_t texts = 0;
  for (const std::string &n : want) {
    if (n.rfind("licences/", 0) != 0) continue;
    ++texts;
    if (std::filesystem::file_size(dir / path_from_utf8(n), ec) < 200 || ec) bad.push_back(at + n + " is next to empty");
    if (n == "licences/THIRD_PARTY.md") continue;
    const auto known = std::find_if(licence_texts().begin(), licence_texts().end(),
                                    [&](const LicenceText &t) { return n == t.file; });
    if (known == licence_texts().end()) {
      bad.push_back(at + n + " is a licence the self-test does not know: add its words to licence_texts");
      continue;
    }
    const std::string text = read_text(dir / path_from_utf8(n));
    std::vector<std::string> lacking;
    for (const char *w : known->words)
      if (text.find(w) == std::string::npos) lacking.push_back(std::string("\"") + w + "\"");
    if (!lacking.empty()) bad.push_back(at + n + " is NOT the licence it is named for: no " + listed(lacking) + " in it");
  }
  if (!want.count("licences/SLJIT.txt")) bad.push_back(at + "licences/SLJIT.txt is not asked for");
  // Every library the program links or the release ships, by the name THIRD_PARTY.md gives it.
  std::vector<const char *> named = {"MAME",  "SDL 3",   "miniz",  "stb_truetype", "Noto Sans JP", "Noto Serif JP",
                                     "Recomp Achievements", "rcheevos", "cJSON", "SLJIT"};
#ifdef _WIN32
  named.insert(named.end(), {"WinHTTP", "Media Foundation", "Visual C++ runtime"});
#elif defined(__APPLE__)
  named.insert(named.end(), {"libcurl", "VideoToolbox", "AudioToolbox"});
#else
  named.insert(named.end(), {"libcurl", "AppImage type-2 runtime", "musl", "libfuse", "squashfuse", "Zstandard",
                             "libstdc++", "GCC Runtime Library Exception"});
#endif
  if (clip::free_encoder_built()) named.insert(named.end(), {"libvpx", "libopus"});
  const std::string third = read_text(dir / "licences" / "THIRD_PARTY.md");
  std::vector<std::string> unnamed;
  for (const char *w : named)
    if (third.find(w) == std::string::npos) unnamed.push_back(w);
  if (!unnamed.empty()) bad.push_back(at + "licences/THIRD_PARTY.md does NOT name " + listed(unnamed));
  return texts;
}

// The .sha256 beside a release file: exactly `<sum>  <file name>` and a line feed, the sum the file's own, no carriage
// return (sha256sum -c on Linux and macOS reads one as part of the name). What is wrong goes into `bad`; the words for
// the step's note when it is right.
std::string check_sum_file(const std::filesystem::path &file, std::vector<std::string> &bad) {
  std::error_code ec;
  const std::filesystem::path sum_file = file.parent_path() / (file.filename().string() + ".sha256");
  std::string sum, why = file_sha256(file, sum);
  const std::string expect = sum + "  " + file.filename().string() + "\n";
  const std::string line = std::filesystem::is_regular_file(sum_file, ec) ? read_text(sum_file) : "";
  if (!std::filesystem::is_regular_file(sum_file, ec)) {
    bad.push_back(sum_file.filename().string() + " is NOT beside " + file.filename().string());
  } else if (!why.empty()) {
    bad.push_back(file.filename().string() + "'s SHA-256 could not be taken: " + why);
  } else if (line.find('\r') != std::string::npos) {
    bad.push_back(sum_file.filename().string() + " holds a CARRIAGE RETURN");
  } else if (line != expect) {
    const size_t nl = line.find('\n');
    const bool one_line = nl != std::string::npos && nl + 1 == line.size();
    const std::string first = line.substr(0, std::min(nl, line.size()));
    bad.push_back(sum_file.filename().string() +
                  (!one_line                    ? " is NOT exactly one line ended by a line feed (" +
                                                      std::to_string(line.size()) + " bytes)"
                   : first.substr(0, 64) != sum ? " does NOT hold the file's sum (" + sum + "): \"" + first + "\""
                                                : " is NOT `<sum>  <file name>`: \"" + first + "\""));
  } else {
    return "; " + sum_file.filename().string() + " beside it is the one line \"" + sum.substr(0, 12) + "...  " +
           file.filename().string() + "\" and a line feed (" + std::to_string(line.size()) +
           " bytes, no carriage return), its sum the file's own";
  }
  return {};
}

// The program unpacked from a release, started as RecompLauncher starts it: `exe` (the program, or an AppImage's
// AppRun) from the working folder `cwd`, with the manifest's arguments ({install} the unpacked `folder`), RECOMPLAUNCHER=1
// and RECOMPLAUNCHER_DATA, and a fresh data folder `data`. With a ROM set, as Ibara's tile starts it: start 7, which
// reports release-start (the first start's guide). Without one, as Play on the release with no set chosen: the start
// portable-paths makes, which reports paths-start (the screen asking for a set, the data and program folders it used).
struct ReleaseStart {
  int code = -1;
  std::string error, line, child_note, data_note;
  bool child_ok = false, data_ok = false, cwd_untouched = true;
  std::vector<std::string> changed;  // what changed in `folder` while it ran
  std::string shot;                  // its picture, copied into the self-test's folder, or ""
  bool ok() const { return code == 0 && child_ok && data_ok && changed.empty() && cwd_untouched; }
  std::string said() const {
    return (code == 0 ? "it ended with 0" : error.empty() ? "it ended with " + std::to_string(code) : error) +
           "; it reported " + (child_note.empty() ? "NOTHING" : child_note) +
           (child_ok || child_note.empty() ? "" : " (NOT ok)") + "; its own folder " +
           (changed.empty() ? "is unchanged" : "CHANGED: " + listed(changed)) + "; " + data_note +
           (cwd_untouched ? "" : "; it WROTE in its working folder");
  }
};

// `own_dir`: the folder the program must take as its own when it is not `folder` (a Mac app's Contents/Resources);
// compared as the same folder by the file system, so a link in its path (macOS's /tmp, /var) does not matter.
ReleaseStart start_released(SelftestLog &log, const Options &options, const json::Value &manifest,
                            const std::filesystem::path &exe, const std::filesystem::path &folder,
                            const std::filesystem::path &cwd, const std::filesystem::path &data,
                            const std::filesystem::path &out, std::vector<std::pair<std::string, std::string>> env,
                            const std::string &shot_as, const std::filesystem::path &own_dir = {}) {
  ReleaseStart r;
  std::error_code ec;
  const bool with_game = options.game.has_value();
  std::filesystem::create_directories(data, ec);
  std::filesystem::create_directories(cwd, ec);
  const bool cwd_empty = cwd != folder && std::filesystem::is_empty(cwd, ec);
  std::map<std::string, std::filesystem::path> inputs;
  if (with_game) inputs["rom-ibara"] = *options.game;
  const std::vector<std::string> given = launcher_args(manifest, with_game ? "ibara" : "", folder, data, inputs);
  for (const std::string &a : given) r.line += (r.line.empty() ? "" : " ") + a;
  std::vector<std::string> args = {"--selftest", path_to_utf8(out)};
  args.insert(args.end(), given.begin(), given.end());
  env.push_back({"RECOMPLAUNCHER", "1"});
  env.push_back({"RECOMPLAUNCHER_DATA", path_to_utf8(data)});
  env.push_back({kChildVar, with_game ? "1" : ""});
  env.push_back({"ROSEGARDEN_SELFTEST_PATHS", with_game ? "" : "1"});
  env.push_back({"ROSEGARDEN_SELFTEST_GROUP", ""});
  const auto before = snapshot(folder);
  r.code = run_program(exe, args, cwd, env, 300, r.error);
  const auto after = snapshot(folder);
  for (const auto &[rel, f] : after)
    if (!before.count(rel) || !(before.at(rel) == f)) r.changed.push_back(rel);
  for (const auto &[rel, f] : before)
    if (!after.count(rel)) r.changed.push_back(rel + " (gone)");
  if (cwd_empty) r.cwd_untouched = std::filesystem::is_empty(cwd, ec);
  // What it reported.
  const std::string want = with_game ? "release-start" : "paths-start";
  std::string err;
  if (const auto report = json::parse(read_text(out / "selftest.json"), err))
    if (const json::Value *steps = report->get("steps"))
      for (const json::Value &s : steps->array)
        if (s.str("name") == want) {
          const json::Value *ok = s.get("ok");
          r.child_ok = ok && ok->boolean;
          r.child_note = s.str("note");
          if (const std::string shot = s.str("shot"); !shot.empty())
            if (std::filesystem::copy_file(out / shot, log.out / shot_as,
                                           std::filesystem::copy_options::overwrite_existing, ec))
              r.shot = shot_as;
        }
  if (with_game) {
    const bool settings = std::filesystem::is_regular_file(data / "settings.toml", ec);
    const bool saves = std::filesystem::is_regular_file(eeprom_path(data, "ibara"), ec);
    r.data_ok = settings && saves;
    r.data_note = std::string("the fresh data folder now holds ") + (settings ? "settings.toml" : "NO settings.toml") +
                  (saves ? " and ibara/saves/eeprom.nv" : ", NO saves");
  } else {
    // It took the data folder it was given and its own folder as the one it was unpacked to.
    const std::string data_said = "data folder: " + path_to_utf8(data.lexically_normal()) + ";";
    const std::string own_said = "program folder: " + path_to_utf8((folder / "").lexically_normal()) + ";";
    const bool used = r.child_note.find(data_said) != std::string::npos;
    bool own = r.child_note.find(own_said) != std::string::npos;
    if (!own_dir.empty()) {
      const size_t at = r.child_note.find("program folder: ");
      const size_t end = at == std::string::npos ? at : r.child_note.find(';', at);
      std::error_code eq;
      own = end != std::string::npos &&
            std::filesystem::equivalent(path_from_utf8(r.child_note.substr(at + 16, end - at - 16)), own_dir, eq);
    }
    r.data_ok = used && own && std::filesystem::is_directory(data, ec);
    r.data_note = std::string("it ") + (used ? "used the data folder it was given" : "did NOT use the data folder given") +
                  " and " +
                  (own ? std::string(own_dir.empty() ? "took the unpacked folder as its own"
                                                     : "took the unpacked app's Contents/Resources as its own")
                       : std::string(own_dir.empty() ? "did NOT take the unpacked folder as its own"
                                                     : "did NOT take the unpacked app's Contents/Resources as its own"));
  }
  return r;
}

// The entries of start.program, as written.
std::string programs_listed(const json::Value &manifest) {
  std::string out;
  if (const json::Value *start = manifest.get("start"))
    if (const json::Value *p = start->get("program"))
      for (const json::Value &v : p->array) out += (out.empty() ? "" : ", ") + v.string;
  return "[" + out + "]";
}

// manifest-valid's words on a manifest read from a release: against RecompLauncher's schema and against this program.
// `ok` says whether both found nothing wrong.
std::string manifest_note(const std::optional<json::Value> &manifest, const std::string &parse_error,
                          const std::filesystem::path &exe_dir, const std::string &from, bool &ok) {
  std::error_code ec;
  std::string serr;
  ok = false;
  const std::filesystem::path schema_file = exe_dir / "package" / "recomplauncher.schema.json";
  const std::optional<json::Value> schema = std::filesystem::is_regular_file(schema_file, ec)
                                                ? json::parse(read_text(schema_file), serr)
                                                : std::nullopt;
  // The commit it was taken from (app/CMakeLists.txt writes it beside the schema, from packaging/schema.pin).
  std::string source;
  const std::string pin = read_text(exe_dir / "package" / "recomplauncher.schema.source");
  if (const size_t at = pin.find("commit = "); at != std::string::npos) source = pin.substr(at + 9, 12);
  if (!manifest) return from + " is not JSON: " + parse_error;
  if (!schema)
    return "RecompLauncher's schema is not beside the program (" + path_to_utf8(schema_file) + ")" +
           (serr.empty() ? ": the build could not fetch it" : ": " + serr);
  const std::vector<std::string> by_schema = json::validate(*schema, *manifest);
  const std::vector<std::string> by_program = manifest_problems(*manifest);
  const json::Value *g = manifest->get("games");
  std::string ids;
  if (g)
    for (const json::Value &e : g->array) ids += (ids.empty() ? "" : ", ") + e.str("id");
  ok = by_schema.empty() && by_program.empty();
  return from + ": " + std::to_string(g ? g->array.size() : 0) + " games (" + ids +
         "); against RecompLauncher's schema (commit " + (source.empty() ? "?" : source) + "): " +
         (by_schema.empty() ? "valid" : std::to_string(by_schema.size()) + " PROBLEMS: " + listed(by_schema)) +
         "; against the program: " +
         (by_program.empty()
              ? "start.program " + programs_listed(*manifest) + " runs RoseGarden.exe from the Windows zip, "
                "RoseGarden.app from the Mac zips, the AppImage (its AppRun) from the Linux AppImage and RoseGarden "
                "from the Linux tarball; "
                "the release's saves are the settings file; each game is the program's own, with its own "
                "required ROM set input (a zip or a folder, labelled with the game and the file) and its "
                "saves and replays folders where the program keeps them; Play on a game's tile is read by "
                "the program as --play <id> with the set as that game's (and no set when none is chosen), "
                "Play on the release as no game named and exactly the sets chosen (all three, any two, none); "
                "the launcher's page edits settings.toml and offers the program's own settings, in its words, "
                "groups and order, each value read and written back by the program as offered, each slider's "
                "ends and each default the program's; each set's input names one known good zip"
              : std::to_string(by_program.size()) + " PROBLEMS: " + listed(by_program));
}

// manifest-valid and release-zip-contents on Windows: the zip beside the program, unpacked under `work`.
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
  std::string err;
  const std::optional<json::Value> manifest = json::parse(read_text(program / "recomplauncher.json"), err);
  valid.note = manifest_note(manifest, err, exe_dir, "the zip's recomplauncher.json", valid.ok);
  log.steps.push_back(valid);

  // --- release-zip-contents: the files, exactly; then the program started from them.
  std::vector<std::string> bad;
  std::set<std::string> want = {"RoseGarden.exe",          "recomplauncher.json",     "README.txt",
                                "licences/RoseGarden.txt", "licences/THIRD_PARTY.md", "licences/MAME.txt",
                                "licences/SDL3.txt",       "licences/miniz.txt",      "licences/stb_truetype.txt",
                                "licences/Noto-fonts-OFL.txt", "licences/RecompAchievements.txt",
                                "licences/rcheevos.txt",       "licences/cJSON.txt",      "licences/SLJIT.txt",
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
  const size_t licence_texts = check_licences(program, want, "", bad);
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
  // The program the launcher runs from this zip on Windows: the manifest's first entry, RoseGarden.exe.
  std::string runs;
  if (manifest) {
    runs = launcher_program(*manifest, names, true, false);
    const json::Value *p = manifest->get("start") ? manifest->get("start")->get("program") : nullptr;
    const bool first = p && !p->array.empty() && p->array[0].string == "RoseGarden.exe";
    if (runs != "RoseGarden.exe" || !first)
      bad.push_back("start.program " + programs_listed(*manifest) + " does NOT run RoseGarden.exe first on Windows" +
                    (runs.empty() ? "" : " (it runs " + runs + ")"));
  }
  const std::string sum_note = check_sum_file(zip, bad);

  // The program from the unpacked zip, as the launcher starts it (Ibara's tile with a set; Play on the release with
  // none), RECOMPLAUNCHER=1, a fresh data folder; its own folder one this user cannot write to.
  std::string start_note;
  bool started = false;
  if (manifest) {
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
    ReleaseStart r;
    if (locked.empty() && refused.empty())
      r = start_released(log, options, *manifest, program / "RoseGarden.exe", program, program, data, out, {},
                         "release-start.png");
    else
      r.error = "it was NOT started";
    const std::string unlocked = lock.unlock();
    contents.shot = r.shot;
    started = locked.empty() && refused.empty() && unlocked.empty() && r.ok();
    start_note = "unpacked into a folder this user cannot write to (" +
                 (!locked.empty()   ? "NOT: " + locked
                  : refused.empty() ? "a test file and a test folder in it were refused"
                                    : refused) +
                 "), started from there as the launcher starts " +
                 (options.game ? "Ibara's tile" : "the release with no ROM set chosen") + " (" + r.line +
                 ") with RECOMPLAUNCHER=1: " + r.said() + (unlocked.empty() ? "" : "; " + unlocked);
  } else {
    start_note = "not started: the manifest cannot be read";
  }
  contents.ok = bad.empty() && started;
  contents.note = zip.filename().string() + ": " + std::to_string(names.size()) + " files; RoseGarden.exe (the " +
                  "build's own), recomplauncher.json and README.txt at its top, assets/ (with the achievement lists of all "
                  "three games) and lang/ as the build has them, licences/ (" + std::to_string(licence_texts) +
                  " texts, each the licence it is named for, THIRD_PARTY.md naming every library), the Visual C++ runtime (" + listed(runtime) + "); the program imports " +
                  std::to_string(imports.size()) + " DLLs, each Windows' own or beside it; the launcher runs " +
                  (runs.empty() ? "NOTHING" : runs) + " of start.program " +
                  (manifest ? programs_listed(*manifest) : std::string("?")) + " from it" + sum_note +
                  (bad.empty() ? "; nothing else is in it" : "; PROBLEMS: " + listed(bad)) + "; " + start_note;
  log.steps.push_back(contents);
}

// Every file and link under `dir`, by its path from it ('/'), sorted; links not followed, their targets in `links`.
[[maybe_unused]] std::vector<std::string> tree_files(const std::filesystem::path &dir, std::map<std::string, std::string> &links) {
  std::vector<std::string> out;
  std::error_code ec;
  for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::end(it);
       it.increment(ec)) {
    // lexically: std::filesystem::relative would follow a link to what it names.
    const std::u8string g = it->path().lexically_relative(dir).generic_u8string();
    const std::string rel(reinterpret_cast<const char *>(g.data()), g.size());
    if (it->is_symlink(ec)) {
      links[rel] = path_to_utf8(std::filesystem::read_symlink(it->path(), ec));
      out.push_back(rel);
    } else if (it->is_regular_file(ec)) {
      out.push_back(rel);
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

// manifest-valid and release-zip-contents on Linux: the tarball and the AppImage beside the program, both packed from
// one folder (packaging/linux/package.py), unpacked under `work`; each program started from where it was unpacked.
[[maybe_unused]] void linux_release_steps(SelftestLog &log, const Options &options) {
  SelftestLog::Step valid{"manifest-valid", false, "", ""}, contents{"release-zip-contents", false, "", ""};
  const std::filesystem::path exe_dir = program_dir();
  const std::filesystem::path tgz = release_tarball(exe_dir), app = release_appimage(exe_dir);
  const std::filesystem::path work = options.data / "selftest-release";
  const std::filesystem::path tar_dir = work / "tarball", app_work = work / "appimage";
  const std::filesystem::path root = app_work / "squashfs-root";
  std::error_code ec;
  std::filesystem::remove_all(work, ec);
  std::filesystem::create_directories(app_work, ec);
  std::vector<std::string> bad;

  // The tarball, unpacked by the program's own reader: its files with their modes.
  std::vector<TarEntry> entries;
  const std::string untarred = std::filesystem::is_regular_file(tgz, ec)
                                   ? unpack_tar_gz(tgz, tar_dir, entries)
                                   : "the build made no tarball (" + path_to_utf8(tgz) + " is not there: " +
                                         "packaging/linux/build.py --package makes it)";
  // The AppImage, unpacked as RecompLauncher's guide says to try it: --appimage-extract, by its own runtime.
  std::string extracted;
  const std::filesystem::path app_copy = app_work / app.filename();
  if (!std::filesystem::is_regular_file(app, ec)) {
    extracted = "the build made no AppImage (" + path_to_utf8(app) + " is not there)";
  } else {
    std::filesystem::copy_file(app, app_copy, std::filesystem::copy_options::overwrite_existing, ec);
    std::filesystem::permissions(app_copy, std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
                                               std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
                                               std::filesystem::perms::others_exec,
                                 std::filesystem::perm_options::replace, ec);
    std::string error;
    const int code = run_program(app_copy, {"--appimage-extract"}, app_work, {{"APPIMAGE", ""}}, 120, error);
    if (code != 0 || !std::filesystem::is_directory(root, ec))
      extracted = app.filename().string() + " --appimage-extract " +
                  (code != 0 ? "ended with " + std::to_string(code) + (error.empty() ? "" : " (" + error + ")")
                             : "made no squashfs-root");
  }
  if (!untarred.empty() || !extracted.empty()) {
    const std::string why = untarred + (untarred.empty() || extracted.empty() ? "" : "; ") + extracted;
    valid.note = "the manifest is read from the Linux release: " + why;
    contents.note = why;
    log.steps.push_back(valid);
    log.steps.push_back(contents);
    return;
  }

  // --- manifest-valid: the tarball's recomplauncher.json, against RecompLauncher's schema and against this program;
  // the AppImage's at its root the same file.
  std::string err;
  const std::optional<json::Value> manifest = json::parse(read_text(tar_dir / "recomplauncher.json"), err);
  valid.note = manifest_note(manifest, err, exe_dir, "the tarball's recomplauncher.json", valid.ok);
  const bool same_manifest = same_file(tar_dir / "recomplauncher.json", root / "recomplauncher.json");
  valid.ok = valid.ok && same_manifest;
  valid.note += same_manifest ? "; the AppImage's, at its root, is the same file"
                              : "; the AppImage's recomplauncher.json is NOT the same file (or not at its root)";
  log.steps.push_back(valid);

  // --- release-zip-contents: both files' lists, exactly, and nothing else in them.
  std::vector<std::string> names, links_in_tar;
  std::string modes_bad;
  for (const TarEntry &e : entries) {
    if (e.type == '5') continue;
    names.push_back(e.name);
    if (e.type == '2') links_in_tar.push_back(e.name);
    const bool exec = (e.mode & 0111) != 0;
    if (e.name == "RoseGarden" ? (e.mode & 0755) != 0755 : exec)
      modes_bad += (modes_bad.empty() ? "" : "; ") + e.name + " has mode " + [&] {
        char b[8];
        std::snprintf(b, sizeof b, "%o", e.mode);
        return std::string(b);
      }();
  }
  std::sort(names.begin(), names.end());
  std::set<std::string> want = {"RoseGarden", "recomplauncher.json", "README.txt",
                                      "licences/RoseGarden.txt", "licences/THIRD_PARTY.md", "licences/MAME.txt",
                                      "licences/SDL3.txt", "licences/miniz.txt", "licences/stb_truetype.txt",
                                      "licences/Noto-fonts-OFL.txt", "licences/RecompAchievements.txt",
                                      "licences/rcheevos.txt", "licences/cJSON.txt", "licences/AppImage-runtime.txt",
                                      "licences/GCC-runtime.txt",
                                      "licences/SLJIT.txt", "assets/achievements/ibara.json", "assets/achievements/ibarablk.json",
                                      "assets/achievements/pinkswts.json"};
  if (clip::free_encoder_built()) want.insert({"licences/libvpx.txt", "licences/libopus.txt"});
  std::set<std::string> same;  // files the release must hold as the build has them beside the program
  for (const char *dir : {"assets", "lang"})
    for (const auto &[rel, facts] : snapshot(exe_dir / dir))
      if (facts.size >= 0) same.insert(std::string(dir) + "/" + rel);
  std::vector<std::string> unexpected, missing, differ;
  for (const std::string &n : names)
    if (!want.count(n) && !same.count(n)) unexpected.push_back(n);
  const std::set<std::string> *const lists[] = {&want, &same};
  for (const std::set<std::string> *s : lists)
    for (const std::string &n : *s)
      if (!std::binary_search(names.begin(), names.end(), n)) missing.push_back(n);
  for (const std::string &n : same)
    if (std::binary_search(names.begin(), names.end(), n) &&
        !same_file(exe_dir / path_from_utf8(n), tar_dir / path_from_utf8(n)))
      differ.push_back(n);
  if (!same_file(this_program(), tar_dir / "RoseGarden")) differ.push_back("RoseGarden");
  const size_t licence_texts = check_licences(tar_dir, want, "", bad);
  if (!unexpected.empty()) bad.push_back("files in the tarball that do not belong: " + listed(unexpected));
  if (!missing.empty()) bad.push_back("MISSING from the tarball: " + listed(missing));
  if (!differ.empty()) bad.push_back("not as the build has them: " + listed(differ));
  if (!links_in_tar.empty()) bad.push_back("links in the tarball: " + listed(links_in_tar));
  if (!modes_bad.empty()) bad.push_back("modes: " + modes_bad + " (the program 755, nothing else executable)");
  // README.txt: the version, and the Linux words (how to start it, where its files go), not Windows'.
  const std::string readme = read_text(tar_dir / "README.txt");
  std::vector<std::string> readme_lacks;
  for (const std::string &w : {"Rose Garden " + std::string(program_version()), std::string("./RoseGarden"),
                              std::string("~/.local/share/RoseGarden"), std::string("$XDG_DATA_HOME"),
                              std::string("AppImage"), std::string("--data")})
    if (readme.find(w) == std::string::npos) readme_lacks.push_back(w);
  for (const std::string w : {"RoseGarden.exe", "%APPDATA%", "\r"})
    if (readme.find(w) != std::string::npos) readme_lacks.push_back("no \"" + (w == "\r" ? "CR" : w) + "\"");
  if (!readme_lacks.empty()) bad.push_back("README.txt lacks: " + listed(readme_lacks));
  // What the program needs to start: libraries every Linux has, or beside it; glibc no newer than Ubuntu 22.04's.
  ElfNeeds needs;
  std::vector<std::string> unmet;
  if (std::string e = elf_needs(tar_dir / "RoseGarden", needs); !e.empty()) bad.push_back(e);
  for (const std::string &l : needs.libraries)
    if (!stock_library(l) && !std::binary_search(names.begin(), names.end(), l)) unmet.push_back(l);
  if (!unmet.empty()) bad.push_back("the program needs libraries a stock Linux lacks: " + listed(unmet));
  if (needs.interpreter != "/lib64/ld-linux-x86-64.so.2") bad.push_back("its loader is " + needs.interpreter);
  if (needs.newest_glibc.empty() || compare_glibc(needs.newest_glibc, "GLIBC_2.35") > 0)
    bad.push_back("it asks for " + (needs.newest_glibc.empty() ? "no glibc version" : needs.newest_glibc) +
                  ", newer than Ubuntu 22.04's GLIBC_2.35");

  // The AppImage: a type-2 image of the same folder, with what an AppImage adds at its root.
  std::map<std::string, std::string> links;
  const std::vector<std::string> app_names = tree_files(root, links);
  const std::set<std::string> extra = {"AppRun", "rose-garden.desktop", "rose-garden.png", ".DirIcon"};
  std::vector<std::string> app_unexpected, app_missing, app_differ;
  for (const std::string &n : app_names)
    if (!extra.count(n) && !std::binary_search(names.begin(), names.end(), n)) app_unexpected.push_back(n);
  for (const std::string &n : names)
    if (!std::binary_search(app_names.begin(), app_names.end(), n)) app_missing.push_back(n);
    else if (!same_file(tar_dir / path_from_utf8(n), root / path_from_utf8(n))) app_differ.push_back(n);
  for (const std::string &n : extra)
    if (!std::binary_search(app_names.begin(), app_names.end(), n)) app_missing.push_back(n);
  if (!app_unexpected.empty()) bad.push_back("files in the AppImage that do not belong: " + listed(app_unexpected));
  if (!app_missing.empty()) bad.push_back("MISSING from the AppImage: " + listed(app_missing));
  if (!app_differ.empty()) bad.push_back("the AppImage's differ from the tarball's: " + listed(app_differ));
  const bool apprun_link = links.count("AppRun") && links["AppRun"] == "RoseGarden";
  const bool diricon_link = links.count(".DirIcon") && links[".DirIcon"] == "rose-garden.png";
  if (!apprun_link || !diricon_link || links.size() != 2)
    bad.push_back("its links are not AppRun -> RoseGarden and .DirIcon -> rose-garden.png alone");
  const std::string desktop = read_text(root / "rose-garden.desktop");
  for (const char *w : {"[Desktop Entry]", "Name=Rose Garden", "Exec=RoseGarden", "Icon=rose-garden", "Type=Application"})
    if (desktop.find(w) == std::string::npos) bad.push_back("rose-garden.desktop has no " + std::string(w));
  const std::string head = read_text(app).substr(0, 11);
  const bool type2 = head.size() == 11 && head.compare(0, 4, "\x7f" "ELF") == 0 && head[8] == 'A' && head[9] == 'I' &&
                     head[10] == 2;
  if (!type2) bad.push_back(app.filename().string() + " is NOT a type-2 AppImage (no 'AI' 2 at byte 8)");
  // The program the launcher runs from each: the tarball's own program, the AppImage's AppRun.
  std::string from_tar, from_app;
  if (manifest) {
    from_tar = launcher_program(*manifest, names, false, false);
    from_app = launcher_program(*manifest, app_names, false, true);
    const std::string l = lower(from_app);
    if (from_tar != "RoseGarden")
      bad.push_back("from the tarball the launcher runs " + (from_tar.empty() ? "NOTHING" : from_tar) + " of " +
                    programs_listed(*manifest) + ", not RoseGarden");
    if (l.size() < 9 || l.substr(l.size() - 9) != ".appimage")
      bad.push_back("from the AppImage the launcher runs " + (from_app.empty() ? "NOTHING" : from_app) + " of " +
                    programs_listed(*manifest) + ", not the AppImage (its AppRun)");
  }
  const std::string sum_note = check_sum_file(tgz, bad) + check_sum_file(app, bad);

  // Each program started from where it was unpacked, from another working folder, as the launcher starts it: the
  // tarball's RoseGarden, and the AppImage's AppRun with APPIMAGE unset and APPDIR, OWD and ARGV0 as the launcher sets
  // them. Neither may write in its own folder.
  std::string start_note;
  bool started = false;
  if (manifest) {
    const std::filesystem::path elsewhere_tar = work / "elsewhere-tarball", elsewhere_app = work / "elsewhere-appimage";
    const ReleaseStart t = start_released(log, options, *manifest, tar_dir / "RoseGarden", tar_dir, elsewhere_tar,
                                          work / "data-tarball", work / "out-tarball", {}, "release-start.png");
    const ReleaseStart a =
        start_released(log, options, *manifest, root / "AppRun", root, elsewhere_app, work / "data-appimage",
                       work / "out-appimage", {{"APPIMAGE", ""}, {"APPDIR", path_to_utf8(root)},
                                               {"OWD", path_to_utf8(elsewhere_app)}, {"ARGV0", "AppRun"}},
                       "release-appimage-start.png");
    contents.shot = t.shot;
    started = t.ok() && a.ok();
    const std::string how = options.game ? "Ibara's tile" : "the release with no ROM set chosen";
    start_note = "the tarball's RoseGarden started from " + path_to_utf8(elsewhere_tar) + " as the launcher starts " +
                 how + " (" + t.line + ") with RECOMPLAUNCHER=1: " + t.said() +
                 "; the unpacked AppImage's AppRun started with env -u APPIMAGE from " + path_to_utf8(elsewhere_app) +
                 ", APPDIR its folder: " + a.said() + (a.shot.empty() ? "" : " (" + a.shot + ")");
  } else {
    start_note = "not started: the manifest cannot be read";
  }
  contents.ok = bad.empty() && started;
  contents.note =
      tgz.filename().string() + " (" + std::to_string(std::filesystem::file_size(tgz, ec)) + " bytes): " +
      std::to_string(names.size()) + " files; RoseGarden (the build's own, mode 755), recomplauncher.json and " +
      "README.txt (the Linux words) at its top, assets/ (with the achievement lists of all three games) and lang/ as " +
      "the build has them, licences/ (" + std::to_string(licence_texts) + " texts, each the licence it is named for, THIRD_PARTY.md naming every library); the program needs " + listed(needs.libraries) + " (each glibc's own" +
      (unmet.empty() ? "" : ", NOT all") + "), loader " + needs.interpreter + ", glibc symbols up to " +
      needs.newest_glibc + "; " + app.filename().string() + " (" + std::to_string(std::filesystem::file_size(app, ec)) +
      " bytes, " + (type2 ? "type 2" : "NOT type 2") + "): the same " + std::to_string(names.size()) +
      " files, byte for byte, and AppRun -> RoseGarden, .DirIcon -> rose-garden.png, rose-garden.desktop and " +
      "rose-garden.png at its root; the launcher runs " + (from_tar.empty() ? "NOTHING" : from_tar) +
      " from the tarball and " + (from_app.empty() ? "NOTHING" : from_app) + " (its AppRun) from the AppImage, of " +
      "start.program " + (manifest ? programs_listed(*manifest) : std::string("?")) + sum_note +
      (bad.empty() ? "; nothing else is in either" : "; PROBLEMS: " + listed(bad)) + "; " + start_note;
  log.steps.push_back(contents);
}

// --- The Mac release: macOS's own tools asked, each where every Mac (with Xcode's command line tools, which built
// the program) has it.
struct Tool {
  int code = -1;
  std::string out, error;
  std::string said() const { return error.empty() ? out : error; }
};
Tool ask(const char *tool, const std::vector<std::string> &args, int seconds = 120) {
  Tool t;
  t.code = program_output(path_from_utf8(tool), args, seconds, t.out, t.error);
  while (!t.out.empty() && (t.out.back() == '\n' || t.out.back() == '\r' || t.out.back() == ' ')) t.out.pop_back();
  return t;
}

// The libraries a Mac program links (otool -L): every line after the first, the path before " (compatibility".
std::vector<std::string> linked_libraries(const std::string &otool) {
  std::vector<std::string> out;
  size_t line_start = otool.find('\n');
  while (line_start != std::string::npos) {
    const size_t next = otool.find('\n', line_start + 1);
    std::string l = otool.substr(line_start + 1, next == std::string::npos ? std::string::npos : next - line_start - 1);
    line_start = next;
    const size_t from = l.find_first_not_of(" \t");
    if (from == std::string::npos) continue;
    l = l.substr(from, l.find(" (") == std::string::npos ? std::string::npos : l.find(" (") - from);
    if (!l.empty()) out.push_back(l);
  }
  return out;
}

// Whether every Mac has the library at `path`: macOS's own, in /usr/lib or a framework in /System/Library.
bool mac_system_library(const std::string &path) {
  return path.rfind("/usr/lib/", 0) == 0 || path.rfind("/System/Library/", 0) == 0;
}

// manifest-valid and release-zip-contents on macOS: the two zips beside the app (make_release.cmake -DSYSTEM=macos),
// RoseGarden-<version>-macos-arm64.zip and -macos-x64.zip, unpacked by ditto as a player's Mac unpacks them; each app
// checked with macOS's own tools and started from where it was unpacked, where this Mac can run it.
[[maybe_unused]] void mac_release_steps(SelftestLog &log, const Options &options) {
  SelftestLog::Step valid{"manifest-valid", false, "", ""}, contents{"release-zip-contents", false, "", ""};
  // The built app's Contents/Resources (this program's own folder) and Contents.
  std::filesystem::path res = program_dir().lexically_normal();
  if (res.filename().empty()) res = res.parent_path();
  const std::filesystem::path built = res.parent_path();
  const std::filesystem::path work = options.data / "selftest-release";
  std::error_code ec;
  std::filesystem::remove_all(work, ec);
  std::filesystem::create_directories(work, ec);
  struct Zip {
    std::string word, arch;  // the word in the file's name; Apple's name for the architecture (lipo's)
    std::filesystem::path file, dir;
    std::vector<std::string> names, links;
  };
  std::vector<Zip> zips = {{"arm64", "arm64", {}, {}, {}, {}}, {"x64", "x86_64", {}, {}, {}, {}}};
  std::string trouble;
  for (Zip &z : zips) {
    z.file = release_mac_zip(z.word);
    z.dir = work / z.word;
    if (!std::filesystem::is_regular_file(z.file, ec)) {
      trouble += (trouble.empty() ? "" : "; ") + std::string("the build made no ") + z.file.filename().string() + " (" +
                 path_to_utf8(z.file) + " is not there: build with -DCMAKE_OSX_ARCHITECTURES=arm64;x86_64)";
      continue;
    }
    if (std::string e = zip_names(z.file, z.names, z.links); !e.empty()) {
      trouble += (trouble.empty() ? "" : "; ") + e;
      continue;
    }
    std::filesystem::create_directories(z.dir, ec);
    const Tool t = ask("/usr/bin/ditto", {"-x", "-k", path_to_utf8(z.file), path_to_utf8(z.dir)});
    if (t.code != 0)
      trouble += (trouble.empty() ? "" : "; ") + std::string("ditto -x -k ") + z.file.filename().string() +
                 " ended with " + std::to_string(t.code) + ": " + t.said();
  }
  if (!trouble.empty()) {
    valid.note = "the manifest is read from the Mac release: " + trouble;
    contents.note = trouble;
    log.steps.push_back(valid);
    log.steps.push_back(contents);
    return;
  }

  // --- manifest-valid: the arm64 zip's recomplauncher.json, against RecompLauncher's schema and against this program;
  // the Intel zip's the same file.
  std::string err;
  const std::optional<json::Value> manifest = json::parse(read_text(zips[0].dir / "recomplauncher.json"), err);
  valid.note = manifest_note(manifest, err, package_dir().parent_path(), zips[0].file.filename().string() +
                             "'s recomplauncher.json", valid.ok);
  const bool same_manifest = same_file(zips[0].dir / "recomplauncher.json", zips[1].dir / "recomplauncher.json");
  valid.ok = valid.ok && same_manifest;
  valid.note += same_manifest ? "; " + zips[1].file.filename().string() + "'s is the same file"
                              : "; " + zips[1].file.filename().string() + "'s recomplauncher.json is NOT the same file";
  log.steps.push_back(valid);

  // --- release-zip-contents: each zip's files, exactly; the app's layout, its Info.plist, its signature, its one
  // architecture, the macOS it needs and the libraries it links.
  const std::string app = "RoseGarden.app/Contents/";
  std::set<std::string> want = {"recomplauncher.json", "README.txt", "licences/RoseGarden.txt",
                                "licences/THIRD_PARTY.md", "licences/MAME.txt", "licences/SDL3.txt", "licences/miniz.txt",
                                "licences/stb_truetype.txt", "licences/Noto-fonts-OFL.txt",
                                "licences/RecompAchievements.txt", "licences/rcheevos.txt", "licences/cJSON.txt",
                                "licences/SLJIT.txt", app + "MacOS/RoseGarden", app + "_CodeSignature/CodeResources",
                                app + "Resources/assets/achievements/ibara.json",
                                app + "Resources/assets/achievements/ibarablk.json",
                                app + "Resources/assets/achievements/pinkswts.json"};
  // The free clip encoder's, in a program built for one processor alone (make_release.cmake).
  if (clip::free_encoder_built()) want.insert({"licences/libvpx.txt", "licences/libopus.txt"});
  // As the build has them: Info.plist, the icon, and what the program reads in Resources.
  std::set<std::string> same = {app + "Info.plist", app + "Resources/RoseGarden.icns"};
  for (const char *dir : {"assets", "lang"})
    for (const auto &[rel, facts] : snapshot(res / dir))
      if (facts.size >= 0) same.insert(app + "Resources/" + dir + "/" + rel);
  const std::set<std::string> optional = {app + "PkgInfo"};  // the old type and creator codes, if the build writes them
  // Info.plist's values, as Apple's keys name them.
  const std::string version = program_version();
  const std::pair<const char *, std::string> plist[] = {
      {"CFBundleIdentifier", "io.github.dodontommy.rosegarden"}, {"CFBundleExecutable", "RoseGarden"},
      {"CFBundleName", "Rose Garden"}, {"CFBundlePackageType", "APPL"},
      {"CFBundleShortVersionString", version}, {"CFBundleVersion", version},
      {"CFBundleIconFile", "RoseGarden"}, {"LSMinimumSystemVersion", "13.0"},
      {"NSHighResolutionCapable", "true"}, {"LSApplicationCategoryType", "public.app-category.arcade-games"}};
  std::vector<std::string> bad;
  std::string facts;
  // What this Mac can start: its own processor's app, and on Apple Silicon the Intel app when Rosetta 2 is there.
  int arm64_mac = 0;
#ifdef __APPLE__
  size_t size = sizeof arm64_mac;
  if (sysctlbyname("hw.optional.arm64", &arm64_mac, &size, nullptr, 0) != 0) arm64_mac = 0;
#endif
  const bool rosetta = std::filesystem::exists("/Library/Apple/usr/libexec/oah/libRosettaRuntime", ec);
  for (const Zip &z : zips) {
    const std::string at = z.file.filename().string() + ": ";
    std::vector<std::string> unexpected, missing, differ;
    for (const std::string &n : z.names)
      if (!want.count(n) && !same.count(n) && !optional.count(n)) unexpected.push_back(n);
    for (const std::set<std::string> *s : {&want, &same})
      for (const std::string &n : *s)
        if (!std::binary_search(z.names.begin(), z.names.end(), n)) missing.push_back(n);
    for (const std::string &n : same)  // each under RoseGarden.app/Contents/, as the built app's Contents has it
      if (std::binary_search(z.names.begin(), z.names.end(), n) &&
          !same_file(built / path_from_utf8(n.substr(app.size())), z.dir / path_from_utf8(n)))
        differ.push_back(n);
    if (!unexpected.empty()) bad.push_back(at + "files that do not belong: " + listed(unexpected));
    if (!missing.empty()) bad.push_back(at + "MISSING: " + listed(missing));
    if (!differ.empty()) bad.push_back(at + "not as the build has them: " + listed(differ));
    if (!z.links.empty()) bad.push_back(at + "links, where the app has none: " + listed(z.links));
    const size_t licence_texts = check_licences(z.dir, want, at, bad);
    const std::filesystem::path bundle = z.dir / "RoseGarden.app", exe = bundle / "Contents" / "MacOS" / "RoseGarden";
    const std::string bundle_s = path_to_utf8(bundle), exe_s = path_to_utf8(exe);
    const std::string plist_s = path_to_utf8(bundle / "Contents" / "Info.plist");
    const auto perms = std::filesystem::status(exe, ec).permissions();
    if ((perms & std::filesystem::perms::owner_exec) == std::filesystem::perms::none)
      bad.push_back(at + "the program is NOT executable once unpacked");
    // Info.plist, read by plutil.
    std::vector<std::string> plist_wrong;
    for (const auto &[key, value] : plist) {
      const Tool t = ask("/usr/bin/plutil", {"-extract", key, "raw", "-o", "-", plist_s});
      if (t.code != 0 || t.out != value)
        plist_wrong.push_back(std::string(key) + " is " + (t.code == 0 ? "\"" + t.out + "\"" : "NOT there") + ", not \"" +
                              value + "\"");
    }
    if (!plist_wrong.empty()) bad.push_back(at + "Info.plist: " + listed(plist_wrong));
    // The signature: whole (codesign --verify --strict), ad hoc, for the bundle's identifier.
    const Tool verify = ask("/usr/bin/codesign", {"--verify", "--strict", "--verbose=2", bundle_s});
    if (verify.code != 0) bad.push_back(at + "codesign --verify --strict says: " + verify.said());
    const Tool shown = ask("/usr/bin/codesign", {"-dv", bundle_s});
    const bool adhoc = shown.out.find("Signature=adhoc") != std::string::npos;
    const bool ident = shown.out.find("Identifier=io.github.dodontommy.rosegarden") != std::string::npos;
    if (!adhoc || !ident)
      bad.push_back(at + "codesign -dv does NOT show an ad-hoc signature for io.github.dodontommy.rosegarden: " +
                    shown.said());
    // Its one architecture, the one its name promises.
    const Tool archs = ask("/usr/bin/lipo", {"-archs", exe_s});
    if (archs.code != 0 || archs.out != z.arch)
      bad.push_back(at + "the program holds " + (archs.code == 0 ? "\"" + archs.out + "\"" : "?: " + archs.said()) +
                    ", not " + z.arch + " alone");
    // The oldest macOS it starts on (LC_BUILD_VERSION's minos), Info.plist's 13.0.
    const Tool loads = ask("/usr/bin/otool", {"-l", exe_s});
    std::string minos;
    if (const size_t m = loads.out.find("minos "); m != std::string::npos)
      minos = loads.out.substr(m + 6, loads.out.find_first_of(" \n", m + 6) - m - 6);
    if (minos != "13.0")
      bad.push_back(at + "the program is built for macOS " + (minos.empty() ? "?" : minos) + ", not 13.0");
    // Every library it links: macOS's own.
    const Tool libs = ask("/usr/bin/otool", {"-L", exe_s});
    const std::vector<std::string> linked = linked_libraries(libs.out);
    std::vector<std::string> foreign;
    for (const std::string &l : linked)
      if (!mac_system_library(l)) foreign.push_back(l);
    if (libs.code != 0 || linked.empty()) bad.push_back(at + "otool -L could not list its libraries: " + libs.said());
    if (!foreign.empty()) bad.push_back(at + "it links libraries a Mac does not have: " + listed(foreign));
    // README.txt: the version and the Mac's words (opening an app that is not notarized, where files go), not Windows'.
    const std::string readme = read_text(z.dir / "README.txt");
    std::vector<std::string> readme_lacks;
    for (const std::string &w : {"Rose Garden " + version, std::string("RoseGarden.app"), std::string("choose Open"),
                                std::string("Open Anyway"), std::string("~/Library/Application Support/RoseGarden"),
                                std::string("--data")})
      if (readme.find(w) == std::string::npos) readme_lacks.push_back(w);
    for (const std::string w : {"RoseGarden.exe", "%APPDATA%", "\r"})
      if (readme.find(w) != std::string::npos) readme_lacks.push_back("no \"" + (w == "\r" ? "CR" : w) + "\"");
    if (!readme_lacks.empty()) bad.push_back(at + "README.txt lacks: " + listed(readme_lacks));
    // The program the launcher runs from this zip on a Mac: the app.
    std::string runs;
    if (manifest) {
      runs = launcher_program(*manifest, z.names, false, false);
      if (runs != "RoseGarden.app")
        bad.push_back(at + "the launcher runs " + (runs.empty() ? "NOTHING" : runs) + " of " + programs_listed(*manifest) +
                      ", not RoseGarden.app");
    }
    const std::string sum = check_sum_file(z.file, bad);
    facts += (facts.empty() ? "" : "; ") + z.file.filename().string() + " (" +
             std::to_string(std::filesystem::file_size(z.file, ec)) + " bytes): " + std::to_string(z.names.size()) +
             " files, no links; RoseGarden.app (" + (archs.code == 0 ? archs.out : std::string("?")) + ", macOS " +
             (minos.empty() ? "?" : minos) + " and newer, " + (adhoc ? "signed ad hoc" : "NOT signed ad hoc") +
             (verify.code == 0 ? ", codesign --verify --strict passes" : ", codesign --verify FAILS") +
             ", Info.plist's " + std::to_string(std::size(plist) - plist_wrong.size()) + " of " +
             std::to_string(std::size(plist)) + " values right, linking " + std::to_string(linked.size()) +
             " libraries, each macOS's own" + (foreign.empty() ? "" : " (NOT all)") + ") with recomplauncher.json, " +
             "README.txt (the Mac words) and licences/ (" + std::to_string(licence_texts) +
             " texts, each the licence it is named for, THIRD_PARTY.md naming every library) beside it; the launcher runs " +
             (runs.empty() ? "NOTHING" : runs) + " from it" + sum;
  }

  // Each app started where it was unpacked, from another working folder, as the launcher starts it (the program its
  // Info.plist names), where this Mac can run it; then the native app once more with no data folder given at all,
  // and a home folder of the self-test's: ~/Library/Application Support/RoseGarden.
  std::string start_note;
  bool started = manifest.has_value();
  if (manifest) {
    for (const Zip &z : zips) {
      const bool native = (z.arch == "arm64") == (arm64_mac != 0);
      const std::string name = z.file.filename().string();
      if (!native && !(arm64_mac && rosetta)) {
        start_note += (start_note.empty() ? "" : "; ") + name + "'s app NOT started: " +
                      (arm64_mac ? "Rosetta 2 is not installed on this Mac" : "an Intel Mac cannot run an arm64 app");
        continue;
      }
      const std::filesystem::path bundle = z.dir / "RoseGarden.app";
      const ReleaseStart r = start_released(
          log, options, *manifest, bundle / "Contents" / "MacOS" / "RoseGarden", z.dir, work / ("elsewhere-" + z.word),
          work / ("data-" + z.word), work / ("out-" + z.word), {},
          native ? "release-start.png" : "release-mac-" + z.word + "-start.png", bundle / "Contents" / "Resources");
      if (native) contents.shot = r.shot;
      started = started && r.ok();
      start_note += (start_note.empty() ? "" : "; ") + name + "'s RoseGarden.app" +
                    (native ? "" : " (through Rosetta 2)") + " started from " +
                    path_to_utf8(work / ("elsewhere-" + z.word)) + " as the launcher starts " +
                    (options.game ? "Ibara's tile" : "the release with no ROM set chosen") + " (" + r.line +
                    ") with RECOMPLAUNCHER=1: " + r.said() + (native || r.shot.empty() ? "" : " (" + r.shot + ")");
      if (!native) continue;
      // No --data and no RECOMPLAUNCHER_DATA: the Mac's own place for an app's files, under the home folder given.
      const std::filesystem::path home = work / "home", elsewhere = work / "elsewhere-home", out = work / "out-home";
      const std::filesystem::path want_data = home / "Library" / "Application Support" / "RoseGarden";
      std::filesystem::create_directories(home, ec);
      std::filesystem::create_directories(elsewhere, ec);
      std::string error;
      const int code =
          run_program(bundle / "Contents" / "MacOS" / "RoseGarden", {"--selftest", path_to_utf8(out)}, elsewhere,
                      {{"HOME", path_to_utf8(home)}, {"RECOMPLAUNCHER_DATA", ""}, {"RECOMPLAUNCHER", ""},
                       {kChildVar, ""}, {"ROSEGARDEN_SELFTEST_PATHS", "1"}, {"ROSEGARDEN_SELFTEST_GROUP", ""}},
                      120, error);
      std::string child;
      bool child_ok = false;
      if (const auto report = json::parse(read_text(out / "selftest.json"), err))
        if (const json::Value *steps = report->get("steps"))
          for (const json::Value &s : steps->array)
            if (s.str("name") == "paths-start") {
              const json::Value *o = s.get("ok");
              child_ok = o && o->boolean;
              child = s.str("note");
            }
      const std::string data_said = "data folder: " + path_to_utf8(want_data.lexically_normal()) + ";";
      const bool said = child.find(data_said) != std::string::npos;
      const bool made = std::filesystem::is_directory(want_data, ec);
      const bool good = code == 0 && child_ok && said && made;
      started = started && good;
      const std::string ended = code == 0 ? std::string() : "it ended with " + std::to_string(code) + " " + error + "; ";
      start_note += "; started again with no data folder given (no --data, no RECOMPLAUNCHER_DATA), HOME " +
                    path_to_utf8(home) + ": " +
                    (good ? std::string("it made and used ~/Library/Application Support/RoseGarden there")
                          : "NOT AS SAID: " + ended + (made ? "" : path_to_utf8(want_data) + " was NOT made; ") +
                                "it reported: " + (child.empty() ? "NOTHING" : child));
    }
  } else {
    start_note = "not started: the manifest cannot be read";
  }
  contents.ok = bad.empty() && started;
  contents.note = facts + (bad.empty() ? "; nothing else is in either" : "; PROBLEMS: " + listed(bad, 12)) + "; " +
                  start_note;
  log.steps.push_back(contents);
}

}  // namespace

bool selftest_release_child() {
  const char *v = SDL_getenv(kChildVar);
  return v && std::string(v) == "1";
}

void release_selftests(SelftestLog &log, const Options &options) {
#ifdef _WIN32
  release_steps(log, options);  // the zip
#elif defined(__APPLE__)
  mac_release_steps(log, options);  // the arm64 and the Intel zip
#else
  linux_release_steps(log, options);  // the tarball and the AppImage
#endif
}

// Its group, registered for run_selftest (selftest_groups.h).
namespace {

[[maybe_unused]] const bool kReleaseGroup = selftest_group("release", 120, [](SelftestRun &r) {
  release_selftests(r.log, r.options);
});

}  // namespace

}  // namespace rg
