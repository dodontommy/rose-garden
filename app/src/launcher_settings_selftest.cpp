// The game's page in RecompLauncher (launcher_page.h), the group `launcher-settings`: the manifest the build packs held
// against the program, settings.toml edited the launcher's way and read by the program, a start on a file the launcher
// made alone, and the ROM sets given against the manifest's known good zips.
//
// - launcher-settings-manifest: the build's recomplauncher.json against RecompLauncher's schema and against the
//   program's settings (launcher_page_problems: its config, every row's words, group, order, choices, slider limits and
//   default the program's own, each value read and written back by the program as offered).
// - launcher-settings-own-file: each choice of the manifest's page and both ends of each slider, written as the
//   launcher writes them (line by line, the value as given) into a settings.toml the program wrote, once with LF and
//   the comment after the old value kept, once with CRLF and the comment dropped; read by the program (load_settings)
//   and written again by it (save_settings): the key holds what was written, every other key what it held. One step
//   past each end of a slider is brought to that end, and a word the program does not know leaves its own value.
// - launcher-settings-empty-file: the same into an empty settings.toml, as the launcher makes one: the key as written,
//   every other key at its default, and the first-start guide still to come; then a file holding a value for every row
//   at once (CRLF, with a byte order mark), each read as meant.
// - launcher-settings-start: a start of the program on a data folder whose settings.toml the launcher made alone, with
//   CRLF, a few keys and one out of range, written while the program was not running: the first-start guide is
//   offered (pictured), the settings are those written (the one out of range at its end), the rest at their defaults;
//   the guide skipped, the program writes the file and keeps every one of them.
// - launcher-dumps: each ROM set given (--game, and the sets in ROSEGARDEN_SELFTEST_ROMS) that is a TorrentZip of the
//   set's own files, as MAME 0.289 names them, matches the manifest's known good zip for its game, size and CRC-32 of
//   the whole file, and the program's own check takes it; a set that is not one is said and not compared.
#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>

#include "app.h"
#include "json_schema.h"
#include "launcher_page.h"
#include "release_check.h"
#include "romset.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr int kLauncherStartPhase = 120;
constexpr int kSettle = 48;  // loops for a page's motion to settle before its picture (as app_selftest.cpp)

std::string read_file(const std::filesystem::path &p) {
  std::ifstream in(p, std::ios::binary);
  return in ? std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) : std::string();
}

bool write_file(const std::filesystem::path &p, const std::string &text) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  return static_cast<bool>(out);
}

std::string crlf(const std::string &text) {
  std::string out;
  for (const char c : text) {
    if (c == '\n' && (out.empty() || out.back() != '\r')) out += '\r';
    out += c;
  }
  return out;
}

// One write the launcher makes: a key, the value as it writes it, and what the program must then hold there.
struct Case {
  std::string row, key, value, want;
};

// The cases of the manifest's page: each choice, each slider's ends; and past them, one step beyond each end of a
// slider (brought to that end) and a word unknown to the program for each choice of words (`own`: the value the file
// held before, kept).
std::vector<Case> cases_of(const json::Value &manifest, const std::map<std::string, std::string> &own) {
  std::vector<Case> out;
  const json::Value *list = manifest.get("settings");
  if (!list) return out;
  for (const json::Value &row : list->array) {
    const std::string id = row.str("id");
    if (const json::Value *s = row.get("slider")) {
      const json::Value *lo = s->get("min"), *hi = s->get("max"), *step = s->get("step");
      if (!lo || !hi || !step) continue;
      const long a = static_cast<long>(lo->number), b = static_cast<long>(hi->number), d = static_cast<long>(step->number);
      const std::string key = s->str("key");
      out.push_back({id, key, std::to_string(a), std::to_string(a)});
      out.push_back({id, key, std::to_string(b), std::to_string(b)});
      out.push_back({id, key, std::to_string(a - d), std::to_string(a)});
      out.push_back({id, key, std::to_string(b + d), std::to_string(b)});
      continue;
    }
    const json::Value *choices = row.get("choices");
    if (!choices) continue;
    std::string key;
    bool words = false;
    for (const json::Value &c : choices->array)
      if (const json::Value *set = c.get("set"))
        for (const auto &[k, v] : set->object) {
          out.push_back({id, k, v.string, v.string});
          key = k;
          words = words || (!v.string.empty() && v.string[0] == '"');
        }
    if (words && !key.empty()) {
      const auto it = own.find(key);
      out.push_back({id, key, "\"no-such-choice\"", it == own.end() ? "(none)" : it->second});
    }
  }
  return out;
}

// The keys whose values differ between `a` and `b`, with both values.
std::string differences(const std::map<std::string, std::string> &a, const std::map<std::string, std::string> &b) {
  std::string out;
  int n = 0;
  std::set<std::string> keys;
  for (const auto &[k, v] : a) keys.insert(k);
  for (const auto &[k, v] : b) keys.insert(k);
  for (const std::string &k : keys) {
    const auto x = a.find(k), y = b.find(k);
    const std::string va = x == a.end() ? "(none)" : x->second, vb = y == b.end() ? "(none)" : y->second;
    if (va == vb) continue;
    if (++n <= 3) out += (out.empty() ? "" : ", ") + k + " " + vb + " where " + va + " was wanted";
  }
  if (n > 3) out += " and " + std::to_string(n - 3) + " more";
  return out;
}

// Each case written the launcher's way into `start` (a file's text) in `dir`, read by the program and written again by
// it: the values it then holds must be `before`'s with the case's key at what it wants. Each failure said in `bad`.
// `guide_left`: the file read must still leave the first-start guide to come. Returns the writes made.
int write_each(const std::filesystem::path &dir, const std::string &start, const std::vector<Case> &cases,
               const std::map<std::string, std::string> &before, bool guide_left, std::vector<std::string> &bad) {
  int made = 0;
  for (const Case &c : cases)
    for (const bool windows : {false, true}) {
      // LF with the old value's comment kept on its line; CRLF with it dropped.
      std::string text = launcher_edit(start, c.key, c.value, !windows);
      if (windows) text = crlf(text);
      const std::string as = c.row + ": " + c.key + " = " + c.value + (windows ? " (CRLF)" : " (LF)");
      if (!write_file(settings_path(dir), text)) {
        bad.push_back(as + ": settings.toml could not be written");
        continue;
      }
      ++made;
      std::string warning;
      const Settings s = load_settings(dir, warning);
      if (!warning.empty()) bad.push_back(as + ": the program could not read it: " + warning);
      if (guide_left && s.first_run_done) bad.push_back(as + ": the first-start guide is no longer to come");
      if (const std::string e = save_settings(dir, s); !e.empty()) {
        bad.push_back(as + ": the program could not write it again: " + e);
        continue;
      }
      std::map<std::string, std::string> want = before;
      want[c.key] = c.want;
      const std::map<std::string, std::string> got = launcher_values(read_file(settings_path(dir)));
      if (got != want) bad.push_back(as + ": written again as " + differences(want, got));
    }
  return made;
}

std::string listed_problems(const std::vector<std::string> &v, size_t most = 5) {
  std::string out;
  for (size_t i = 0; i < v.size() && i < most; ++i) out += (i ? "; " : "") + v[i];
  if (v.size() > most) out += "; and " + std::to_string(v.size() - most) + " more";
  return out;
}

// What the start on the launcher's file saw (App::group_steps<LauncherStart>), for its step.
struct StartProbe {
  bool ran = false, guide = false, read_ok = false, kept = false, back_to_title = false;
  std::string read_note, kept_note, shot;
};
StartProbe g_start;

// The settings the launcher's file for the start holds, as written, and what the program must hold for each.
struct Written {
  const char *key, *value, *want;
};
constexpr Written kStartFile[] = {
    {"display/window", "\"window\"", "\"window\""},       {"display/brightness", "400", "150"},
    {"display/filter", "\"crt\"", "\"crt\""},             {"display/filter_strength", "30", "30"},
    {"display/side_panels", "\"plain\"", "\"plain\""},    {"gadgets/layout", "\"compact\"", "\"compact\""},
    {"sound/master_volume", "35", "35"},                  {"controls/free_play", "true", "true"},
    {"game.ibara/volume", "130", "130"},                  {"game/ghost", "\"best\"", "\"best\""},
};

}  // namespace

namespace {
struct LauncherStart;
}  // namespace

template <>
void App::group_steps<LauncherStart>() {
  auto &S_ = st_->script;
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  // The first-start guide, over the game's menu: what a player sees first after setting the game up in the launcher.
  S_.push_back([this] { return ui_->page() == Page::kWelcome || st_->stage_frames > 900; });
  S_.push_back(wait(kSettle));
  S_.push_back([this] {
    StartProbe &P = g_start;
    P.ran = true;
    P.guide = ui_->page() == Page::kWelcome;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render();
    const bool read = read_canvas(rgb, w, h);
    present();
    if (read && write_png(st_->out / "launcher-settings-guide.png", rgb, w, h)) P.shot = "launcher-settings-guide.png";
    // What the program read: each written value, the rest at the defaults.
    const Settings &s = settings_;
    const Settings d;
    std::vector<std::string> wrong;
    auto need = [&](bool ok, const std::string &what) {
      if (!ok) wrong.push_back(what);
    };
    need(s.window == WindowMode::kWindowed, "the display mode is not Window");
    need(s.brightness == kBrightnessRange.hi, "brightness 400 is not read as " + std::to_string(kBrightnessRange.hi) +
                                                  " but " + std::to_string(s.brightness));
    need(s.filter == Filter::kCrt && s.filter_strength == 30, "the filter is not the arcade monitor's at 30%");
    need(s.side_panels == SidePanels::kPlain, "the side panels are not Plain");
    need(s.gadget_layout == GadgetLayout::kCompact, "the gadgets are not Compact");
    need(s.master_volume == 35, "the master volume is not 35");
    need(s.controls.free_play, "free play is not on");
    need(s.volume_of("ibara") == 130, "Ibara's volume is not 130");
    need(s.ghost == GhostChoice::kBest, "the ghost is not the best run");
    need(s.scaling == d.scaling && s.rotation == d.rotation && s.vsync == d.vsync && s.run_ahead == d.run_ahead &&
             s.cpu_cache_timing == d.cpu_cache_timing && s.cpu_engine_auto == d.cpu_engine_auto &&
             s.smoothing == d.smoothing && s.enemy_bullets == d.enemy_bullets && s.volume_of("ibarablk") == 100,
         "a setting the file does not name is not at its default");
    need(!s.first_run_done, "the first-start guide is marked done");
    P.read_ok = wrong.empty();
    P.read_note = wrong.empty() ? "the program holds each setting as written (brightness 400 at 150), the others at "
                                  "their defaults"
                                : listed_problems(wrong);
    return true;
  });
  // Skip the guide (Tab): the program marks it done and writes settings.toml.
  S_.push_back([this] {
    selftest::push_key(window_, SDL_SCANCODE_TAB, true);
    selftest::push_key(window_, SDL_SCANCODE_TAB, false);
    return true;
  });
  S_.push_back([this] { return ui_->page() == Page::kTitle || st_->stage_frames > 600; });
  S_.push_back(wait(10));
  S_.push_back([this] {
    StartProbe &P = g_start;
    P.back_to_title = ui_->page() == Page::kTitle;
    const std::map<std::string, std::string> v = launcher_values(read_file(settings_path(opt_.data)));
    std::vector<std::string> wrong;
    for (const Written &k : kStartFile) {
      const auto it = v.find(k.key);
      if (it == v.end() || it->second != k.want)
        wrong.push_back(std::string(k.key) + " is " + (it == v.end() ? "(none)" : it->second) + ", not " + k.want);
    }
    const auto done = v.find("general/first_run_done");
    if (done == v.end() || done->second != "true") wrong.push_back("first_run_done is not written true");
    P.kept = wrong.empty();
    P.kept_note = wrong.empty() ? "the guide skipped, the program wrote settings.toml with every value the launcher "
                                  "wrote (brightness at 150) and the guide done"
                                : listed_problems(wrong);
    quit_ = true;
    return true;
  });
}

namespace {

void launcher_settings_selftests(SelftestRun &r) {
  SelftestLog &log = r.log;
  // --- launcher-settings-manifest
  const std::filesystem::path pkg = package_dir();
  std::string err;
  const std::optional<json::Value> manifest = json::parse(read_file(pkg / "recomplauncher.json"), err);
  {
    SelftestLog::Step step{"launcher-settings-manifest", false, "", ""};
    std::string serr;
    const std::optional<json::Value> schema = json::parse(read_file(pkg / "recomplauncher.schema.json"), serr);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(pkg / "recomplauncher.json", ec)) {
      step.note = "the build put no recomplauncher.json in " + path_to_utf8(pkg) + " (app/CMakeLists.txt copies it there)";
    } else if (!manifest) {
      step.note = "the build's recomplauncher.json (" + path_to_utf8(pkg) + ") is not JSON: " + err;
    } else if (!schema) {
      step.note = "RecompLauncher's schema is not in " + path_to_utf8(pkg) + ": the build could not fetch it";
    } else {
      const std::vector<std::string> by_schema = json::validate(*schema, *manifest);
      const std::vector<std::string> by_program = launcher_page_problems(*manifest);
      const std::vector<LauncherRow> rows = launcher_rows();
      int sliders = 0, choices = 0, advanced = 0;
      std::vector<std::string> groups;
      for (const LauncherRow &row : rows) {
        sliders += row.slider;
        choices += row.slider ? 0 : static_cast<int>(row.values.size());
        advanced += row.advanced;
        if (groups.empty() || groups.back() != row.group) groups.push_back(row.group);
      }
      std::string group_list;
      for (const std::string &g : groups) group_list += (group_list.empty() ? "" : ", ") + g;
      step.ok = by_schema.empty() && by_program.empty();
      step.note = std::to_string(rows.size()) + " settings in " + group_list + " (" + std::to_string(advanced) +
                  " advanced): " + std::to_string(choices) + " choices and " + std::to_string(sliders) +
                  " sliders; against RecompLauncher's schema: " +
                  (by_schema.empty() ? "valid" : std::to_string(by_schema.size()) + " PROBLEMS: " + listed_problems(by_schema)) +
                  "; against the program: " +
                  (by_program.empty() ? "each row the program's, in its words, group and order, every value read "
                                        "and written back by the program as offered, each slider's ends and each "
                                        "default its own; config the one settings.toml; one known good zip a set"
                                      : std::to_string(by_program.size()) + " PROBLEMS: " + listed_problems(by_program));
    }
    log.steps.push_back(step);
  }

  // --- launcher-settings-own-file and launcher-settings-empty-file
  const std::filesystem::path dir = r.fresh("selftest-launcher-settings");
  {
    SelftestLog::Step step{"launcher-settings-own-file", false, "", ""};
    // A file the program wrote, as a player's: the guide done, a set chosen, one game's volume of its own.
    Settings own;
    own.first_run_done = true;
    own.rom_set["ibara"] = "D:/MAME roms/ibara.zip";
    own.game_volume["ibarablk"] = 120;
    own.brightness = 110;
    const std::string error = save_settings(dir, own);
    const std::string start = read_file(settings_path(dir));
    const std::map<std::string, std::string> before = launcher_values(start);
    const std::vector<Case> cases = manifest ? cases_of(*manifest, before) : std::vector<Case>{};
    std::vector<std::string> bad;
    const int made = error.empty() && !cases.empty() ? write_each(dir, start, cases, before, false, bad) : 0;
    step.ok = manifest && error.empty() && !cases.empty() && bad.empty() && made == static_cast<int>(cases.size()) * 2;
    step.note = !manifest      ? "no manifest to take the page's settings from"
                : !error.empty() ? "the program could not write its file: " + error
                : cases.empty()  ? "the manifest's page has no settings"
                                 : std::to_string(cases.size()) + " writes of the page (each choice, both ends of each "
                                   "slider, one step past each end, a word the program does not know) into a file "
                                   "the program wrote, " + std::to_string(made) + " in all with LF and the comment "
                                   "kept and with CRLF: " +
                                   (bad.empty() ? "each read by the program as meant and kept when it wrote the file "
                                                  "again, past an end at that end, an unknown word leaving its own, "
                                                  "every other key as it was"
                                                : std::to_string(bad.size()) + " WRONG: " + listed_problems(bad));
    log.steps.push_back(step);
  }
  {
    SelftestLog::Step step{"launcher-settings-empty-file", false, "", ""};
    const std::map<std::string, std::string> defaults = launcher_values(settings_text(Settings{}));
    const std::vector<Case> cases = manifest ? cases_of(*manifest, defaults) : std::vector<Case>{};
    std::vector<std::string> bad;
    const int made = cases.empty() ? 0 : write_each(dir, "", cases, defaults, true, bad);
    // A file the launcher made with a value for every row at once: each choice's last, each slider's top, in CRLF
    // after a byte order mark, as a Windows editor may leave it.
    std::string all;
    std::map<std::string, std::string> want = defaults;
    for (const Case &c : cases)
      if (c.value == c.want) {
        all = launcher_edit(all, c.key, c.value, false);
        want[c.key] = c.want;
      }
    bool all_ok = false;
    std::string all_note;
    if (!cases.empty() && write_file(settings_path(dir), "\xEF\xBB\xBF" + crlf(all))) {
      std::string warning;
      const Settings s = load_settings(dir, warning);
      save_settings(dir, s);
      const std::map<std::string, std::string> got = launcher_values(read_file(settings_path(dir)));
      all_ok = warning.empty() && !s.first_run_done && got == want;
      all_note = all_ok ? "a file with a value for every row at once (CRLF, a byte order mark) read as meant, the guide "
                          "still to come"
                        : "a file with a value for every row at once: " +
                              (warning.empty() ? differences(want, got) : "not read: " + warning) +
                              (s.first_run_done ? "; the guide no longer to come" : "");
    }
    step.ok = manifest && !cases.empty() && bad.empty() && made == static_cast<int>(cases.size()) * 2 && all_ok;
    step.note = !manifest     ? "no manifest to take the page's settings from"
                : cases.empty() ? "the manifest's page has no settings"
                                : std::to_string(made) + " writes of the page into an empty settings.toml, as the "
                                  "launcher makes one: " +
                                  (bad.empty() ? "each read as meant and kept when the program wrote the file, every "
                                                 "other key at its default, the first-start guide still to come"
                                               : std::to_string(bad.size()) + " WRONG: " + listed_problems(bad)) +
                                  "; " + all_note;
    log.steps.push_back(step);
  }

  // --- launcher-settings-start
  {
    SelftestLog::Step step{"launcher-settings-start", false, "", ""};
    g_start = StartProbe{};
    if (!r.options.game) {
      step.note = "no ROM set given";
    } else {
      const std::filesystem::path data = r.with_art_from(r.art, "selftest-launcher-start");
      std::string text;
      for (const Written &k : kStartFile) text = launcher_edit(text, k.key, k.value, false);
      write_file(settings_path(data), crlf(text));
      r.start(kLauncherStartPhase, data, true);
      const StartProbe &P = g_start;
      step.shot = P.shot;
      step.ok = P.ran && P.guide && P.read_ok && P.back_to_title && P.kept && !P.shot.empty();
      step.note = !P.ran ? "the start did NOT reach the guide"
                         : std::string(P.guide ? "the first-start guide offered" : "the first-start guide NOT offered") +
                               " on a settings.toml the launcher made alone (CRLF, " +
                               std::to_string(std::size(kStartFile)) + " keys, brightness 400); " + P.read_note +
                               "; " + (P.back_to_title ? P.kept_note : "Skip did NOT lead to the title menu") +
                               (P.shot.empty() ? "; the picture could not be written" : "");
    }
    log.steps.push_back(step);
  }

  // --- launcher-dumps
  {
    SelftestLog::Step step{"launcher-dumps", false, "", ""};
    std::vector<std::string> notes, wrong;
    // The manifest's dumps themselves (launcher_page_problems says what is wrong with them).
    if (!manifest) {
      wrong.push_back("no manifest");
    } else {
      for (const std::string &p : launcher_page_problems(*manifest))
        if (p.rfind("rom-", 0) == 0) wrong.push_back(p);
    }
    // The sets at hand: --game's, and those beside it in ROSEGARDEN_SELFTEST_ROMS, each by its file's name.
    std::map<std::string, std::filesystem::path> sets;
    const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
    for (const GameDesc &g : games()) {
      if (r.options.game && r.options.game->filename() == std::string(g.mame_set) + ".zip") sets[g.id] = *r.options.game;
      std::error_code ec;
      if (roms && *roms && !sets.count(g.id))
        if (const std::filesystem::path p = path_from_utf8(roms) / (std::string(g.mame_set) + ".zip");
            std::filesystem::is_regular_file(p, ec))
          sets[g.id] = p;
    }
    int compared = 0;
    for (const auto &[id, path] : sets) {
      const GameDesc *g = game_by_id(id);
      const ZipWhole z = zip_whole(path);
      const std::string name = path_to_utf8(path.filename());
      if (!z.error.empty()) {
        wrong.push_back(name + " " + z.error);
        continue;
      }
      if (!z.torrentzip) {
        notes.push_back(name + " is not a TorrentZip, so not compared");
        continue;
      }
      std::vector<std::string> files, links, want;
      zip_names(path, files, links);
      for (const RomFileSpec &f : g->files) want.push_back(f.name);
      std::sort(want.begin(), want.end());
      if (files != want) {
        notes.push_back(name + " is a TorrentZip holding other files than the set's own four, so not compared");
        continue;
      }
      ++compared;
      const json::Value *dump = nullptr;
      if (manifest)
        if (const json::Value *in = manifest->get("inputs"))
          for (const json::Value &i : in->array)
            if (i.str("id") == "rom-" + id && i.get("dumps") && !i.get("dumps")->array.empty())
              dump = &i.get("dumps")->array[0];
      const std::string got = std::to_string(z.size) + " bytes, " + selftest::hex32(z.crc);
      if (!dump) {
        wrong.push_back(name + " (" + got + "): the manifest has no known good zip for " + id);
        continue;
      }
      const json::Value *size = dump->get("size");
      const bool same = size && static_cast<uint64_t>(size->number) == z.size && dump->str("crc32") == selftest::hex32(z.crc);
      const RomSetResult rs = read_rom_set(path, g);
      if (!same)
        wrong.push_back(name + " (" + got + ") does NOT match the manifest's " + dump->str("name") + " (" +
                        (size ? std::to_string(static_cast<uint64_t>(size->number)) : std::string("?")) + " bytes, " +
                        dump->str("crc32") + ")");
      else if (!rs.problems.empty())
        wrong.push_back(name + " matches the manifest but the program's own check refuses it");
      else
        notes.push_back(name + " (" + got + ") matches the verified " + dump->str("name") +
                        ", and the program's own check takes it");
    }
    if (sets.empty()) notes.push_back("no ROM set at hand by its MAME name, so none compared");
    step.ok = wrong.empty();
    step.note = std::string(wrong.empty() ? "each ROM set input names one known good zip, well formed" : "WRONG: " + listed_problems(wrong)) +
                "; " + std::to_string(compared) + " of " + std::to_string(sets.size()) +
                " sets at hand compared as TorrentZips: " + listed_problems(notes);
    log.steps.push_back(step);
  }
}

[[maybe_unused]] const bool kGroupSteps =
    selftest_steps([](int p) { return p == kLauncherStartPhase; }, &App::group_steps<LauncherStart>);
[[maybe_unused]] const bool kGroup = selftest_group("launcher-settings", 396, launcher_settings_selftests);

}  // namespace

}  // namespace rg
