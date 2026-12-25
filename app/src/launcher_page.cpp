#include "launcher_page.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

#include "data_dir.h"
#include "games.h"
#include "miniz.h"
#include "settings.h"
#include "strings.h"
#include "utf8.h"

namespace rg {
namespace {

std::string trim(const std::string &s) {
  const size_t a = s.find_first_not_of(" \t\r");
  const size_t b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// A table's name or a key as written, without the spaces round it and the quotes TOML allows about it.
std::string bare(const std::string &s) {
  std::string out;
  for (const char c : trim(s))
    if (c != '"' && c != '\'') out += c;
  return out;
}

// What follows a key's `=`: its value as written, and the comment after it ("" for none, else from its '#').
void split_value(const std::string &raw, std::string &value, std::string &comment) {
  const std::string t = trim(raw);
  size_t end = std::string::npos;
  if (!t.empty() && (t[0] == '"' || t[0] == '\'')) {
    for (size_t k = 1; k < t.size(); ++k) {
      if (t[0] == '"' && t[k] == '\\') {
        ++k;
        continue;
      }
      if (t[k] == t[0]) {
        end = k + 1;
        break;
      }
    }
  }
  if (end == std::string::npos) end = std::min(t.find('#'), t.size());
  value = trim(t.substr(0, end));
  const size_t hash = t.find('#', end);
  comment = hash == std::string::npos ? "" : trim(t.substr(hash));
}

// The program's settings.toml with `key` alone set, as the launcher writes it into an empty file: read by the program
// and written again by it. The value it then holds for `key`, or "(none)".
std::string written_back(const std::string &key, const std::string &value) {
  std::vector<int> bad;
  const std::map<std::string, std::string> back =
      launcher_values(settings_text(settings_from_text(launcher_edit("", key, value, false), bad)));
  const auto it = back.find(key);
  return it == back.end() ? "(none)" : it->second;
}

std::string quoted(const char *s) { return std::string("\"") + s + "\""; }

// A sentence of help on the launcher's page: one, plain, short, as its guide asks.
bool one_sentence(const std::string &h) {
  if (h.size() < 8 || h.size() > 160 || h.back() != '.' || h[0] < 'A' || h[0] > 'Z') return false;
  if (h.find(';') != std::string::npos) return false;
  for (size_t i = 0; i + 1 < h.size(); ++i)
    if ((h[i] == '.' || h[i] == '!' || h[i] == '?') && h[i + 1] == ' ') return false;
  return true;
}

std::string joined(const std::vector<std::string> &v) {
  std::string out;
  for (const std::string &s : v) out += (out.empty() ? "" : ", ") + s;
  return "[" + out + "]";
}

}  // namespace

std::map<std::string, std::string> launcher_values(const std::string &text) {
  std::map<std::string, std::string> out;
  std::istringstream in(text);
  std::string line, table;
  for (bool first = true; std::getline(in, line); first = false) {
    if (first && line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
    line = trim(line);
    if (line.empty() || line[0] == '#') continue;
    if (line[0] == '[') {
      const size_t close = line.find(']');
      table = close == std::string::npos ? "" : bare(line.substr(1, close - 1));
      continue;
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string value, comment;
    split_value(line.substr(eq + 1), value, comment);
    const std::string name = bare(line.substr(0, eq));
    out[table.empty() ? name : table + "/" + name] = value;
  }
  return out;
}

std::string launcher_edit(const std::string &text, const std::string &key, const std::string &value, bool keep_comment) {
  const size_t slash = key.rfind('/');
  const std::string table = slash == std::string::npos ? "" : key.substr(0, slash);
  const std::string name = slash == std::string::npos ? key : key.substr(slash + 1);
  const std::string eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
  std::vector<std::string> lines;
  {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      lines.push_back(line);
    }
  }
  std::string current;
  long last_of_table = -1;  // the table's last line (its header, or its last key)
  bool found_table = table.empty();
  for (size_t i = 0; i < lines.size(); ++i) {
    const std::string t = trim(lines[i]);
    if (!t.empty() && t[0] == '[') {
      const size_t close = t.find(']');
      current = close == std::string::npos ? "" : bare(t.substr(1, close - 1));
      if (current == table) {
        found_table = true;
        last_of_table = static_cast<long>(i);
      }
      continue;
    }
    if (current != table || t.empty() || t[0] == '#') continue;
    last_of_table = static_cast<long>(i);
    const size_t eq = t.find('=');
    if (eq == std::string::npos || bare(t.substr(0, eq)) != name) continue;
    std::string old, comment;
    split_value(t.substr(eq + 1), old, comment);
    const std::string indent = lines[i].substr(0, lines[i].find_first_not_of(" \t"));
    lines[i] = indent + name + " = " + value + (keep_comment && !comment.empty() ? "  " + comment : "");
    std::string out;
    for (const std::string &l : lines) out += l + eol;
    return out;
  }
  const std::string line = name + " = " + value;
  if (found_table && (last_of_table >= 0 || table.empty())) {
    lines.insert(lines.begin() + (last_of_table + 1), line);
  } else {
    if (!lines.empty() && !trim(lines.back()).empty()) lines.push_back("");
    lines.push_back("[" + table + "]");
    lines.push_back(line);
  }
  std::string out;
  for (const std::string &l : lines) out += l + eol;
  return out;
}

std::vector<LauncherRow> launcher_rows() {
  if (languages().empty()) load_languages({program_dir() / "lang"});
  const std::map<std::string, std::string> defaults = launcher_values(settings_text(Settings{}));
  auto fallback = [&](const std::string &key) {
    const auto it = defaults.find(key);
    return it == defaults.end() ? std::string("(none)") : it->second;
  };
  std::vector<LauncherRow> rows;
  // A choice among the program's words for it (`names`, in its order); the last `left_out` need a file picked.
  auto words = [&](const char *id, const char *key, S label, S group, const char *const *names, size_t n,
                   std::vector<std::string> labels, size_t left_out = 0, bool advanced = false) {
    LauncherRow r;
    r.id = id;
    r.key = key;
    r.label = tr_en(label);
    r.group = tr_en(group);
    r.advanced = advanced;
    for (size_t i = 0; i + left_out < n; ++i) r.values.push_back(quoted(names[i]));
    r.labels = std::move(labels);
    r.fallback = fallback(key);
    rows.push_back(r);
  };
  auto en = [](std::initializer_list<S> list) {
    std::vector<std::string> out;
    for (const S s : list) out.push_back(tr_en(s));
    return out;
  };
  // A switch: Off, then On.
  auto toggle = [&](const char *id, const char *key, S label, S group) {
    LauncherRow r;
    r.id = id;
    r.key = key;
    r.label = tr_en(label);
    r.group = tr_en(group);
    r.values = {"false", "true"};
    r.labels = en({S::kOff, S::kOn});
    r.fallback = fallback(key);
    rows.push_back(r);
  };
  // A whole number among those the program keeps: every number from -1000 to 1000 written into a file of its own, the
  // program's answers are its values, from the least.
  auto numbers = [&](const char *id, const char *key, S label, S group, std::vector<std::string> labels) {
    LauncherRow r;
    r.id = id;
    r.key = key;
    r.label = tr_en(label);
    r.group = tr_en(group);
    std::set<long> kept;
    for (int v = -1000; v <= 1000; ++v) {
      const std::string back = written_back(key, std::to_string(v));
      char *end = nullptr;
      const long n = std::strtol(back.c_str(), &end, 10);
      if (end && *end == 0 && !back.empty()) kept.insert(n);
    }
    for (const long v : kept) r.values.push_back(std::to_string(v));
    r.labels = std::move(labels);
    r.fallback = fallback(key);
    rows.push_back(r);
  };
  auto slider = [&](const char *id, const std::string &key, const std::string &label, S group, const SettingRange &range,
                    const std::string &def) {
    LauncherRow r;
    r.id = id;
    r.key = key;
    r.label = label;
    r.group = tr_en(group);
    r.slider = true;
    r.lo = range.lo;
    r.hi = range.hi;
    r.step = range.step;
    r.fallback = def;
    rows.push_back(r);
  };
  // Display, in the order of its page (the Screen row and the screenshot key are not offered: a screen is found by its
  // name and place, a key is pressed).
  numbers("orientation", "display/rotation", S::kOrientation, S::kTabDisplay,
          en({S::kRot0, S::kRot90, S::kRot180, S::kRot270}));
  words("scaling", "display/scaling", S::kScaling, S::kTabDisplay, kScalingValues, 3,
        en({S::kScaleFit, S::kScaleInteger, S::kScaleStretch}));
  toggle("smoothing", "display/smoothing", S::kSmoothing, S::kTabDisplay);
  words("filter", "display/filter", S::kScanlines, S::kTabDisplay, kFilterValues, 3,
        en({S::kFilterOff, S::kFilterScanlines, S::kFilterCrt}));
  slider("filter_strength", "display/filter_strength", tr_en(S::kFilterStrength), S::kTabDisplay, kFilterStrengthRange,
         fallback("display/filter_strength"));
  slider("brightness", "display/brightness", tr_en(S::kBrightness), S::kTabDisplay, kBrightnessRange,
         fallback("display/brightness"));
  words("side_panels", "display/side_panels", S::kSidePanels, S::kTabDisplay, kPanelValues, 3,
        en({S::kPanelsOff, S::kPanelsPlain, S::kPanelsArt}));
  words("window", "display/window", S::kWindowMode, S::kTabDisplay, kWindowValues, 3,
        en({S::kWindowed, S::kBorderless, S::kExclusive}));
  toggle("vsync", "display/vsync", S::kVsync, S::kTabDisplay);
  words("enemy_bullets", "display/enemy_bullets", S::kEnemyBullets, S::kTabDisplay, kBulletValues, 3,
        en({S::kOff, S::kBulletsOutline, S::kBulletsColour}));
  // Sound: the master volume, then each game's own (the page shows one game's; the launcher's, all three).
  slider("master_volume", "sound/master_volume", tr_en(S::kMasterVolume), S::kTabSound, kMasterVolumeRange,
         fallback("sound/master_volume"));
  for (const GameDesc &g : games()) {
    slider("", "game." + std::string(g.id) + "/volume", std::string(tr_en(S::kGameVolume)) + " (" + g.title_en + ")",
           S::kTabSound, kGameVolumeRange, std::to_string(Settings{}.volume_of(g.id)));
    rows.back().id = "volume_" + std::string(g.id);
  }
  // Controls: free play (the bindings are the program's own page).
  toggle("free_play", "controls/free_play", S::kFreePlay, S::kTabControls);
  // Game: CPU timing and the engine for those who know them, run-ahead, and the ghost (off or the best run: a ghost
  // file must be picked, which the program's page does).
  {
    LauncherRow r;
    r.id = "cpu_timing";
    r.key = "game/cpu_timing";
    r.label = tr_en(S::kCpuTiming);
    r.group = tr_en(S::kTabGame);
    r.advanced = true;
    r.values = {quoted(kCpuTimingValues[0]), quoted(kCpuTimingValues[1])};  // as the page's switch: off, on
    r.labels = en({S::kOff, S::kOn});
    r.fallback = fallback(r.key);
    rows.push_back(r);
  }
  {
    // No row on the program's page (About says which runs); its words are the file's comment's.
    LauncherRow r;
    r.id = "cpu_engine";
    r.key = "game/cpu_engine";
    r.label = "CPU engine";
    r.group = tr_en(S::kTabGame);
    r.advanced = true;
    r.values = {quoted(kCpuEngineValues[1]), quoted(kCpuEngineValues[0])};  // auto (the recompiler), interpreter
    r.labels = {"Recompiler", "Interpreter"};
    r.fallback = fallback(r.key);
    rows.push_back(r);
  }
  numbers("run_ahead", "game/run_ahead", S::kRunAhead, S::kTabGame, en({S::kOff, S::kRunAheadOne, S::kRunAheadTwo}));
  words("ghost", "game/ghost", S::kGhost, S::kTabGame, kGhostValues, 3, en({S::kOff, S::kGhostBest}), 1);
  // Gadgets: their layout (each gadget's place is the program's own page, which shows them).
  words("gadget_layout", "gadgets/layout", S::kGadgetLayout, S::kTabGadgets, kLayoutValues, 3,
        en({S::kOff, S::kGadgetCompact, S::kGadgetFull}));
  return rows;
}

std::vector<std::string> launcher_page_problems(const json::Value &m) {
  using T = json::Value::Type;
  std::vector<std::string> out;
  // --- config: the one settings file, TOML, in the data folder.
  {
    const json::Value *config = m.get("config");
    const json::Value *c = config && config->is(T::kArray) && config->array.size() == 1 ? &config->array[0] : nullptr;
    const json::Value *file = c ? c->get("file") : nullptr;
    const std::string data = "C:/Games/Rose Garden/recompdata";
    std::string path = file && file->is(T::kArray) && file->array.size() == 1 ? file->array[0].str("path") : "";
    if (path.rfind("{data}", 0) == 0) path.replace(0, 6, data);
    if (!c || c->str("id", "main") != "main" || c->str("format") != "toml")
      out.push_back("`config` is not one TOML file with the id main");
    else if (path.empty() || path_from_utf8(path).lexically_normal() != settings_path(path_from_utf8(data)).lexically_normal())
      out.push_back("`config`'s file is not {data}/settings.toml, where the program keeps its settings");
    else if (c->get("game_path") || c->get("ensure") || c->get("always") || c->get("new") ||
             file->array[0].get("if"))
      out.push_back("`config` asks the launcher to write the file on its own (game_path, ensure, always, new or if)");
  }
  // --- settings: the program's, row by row.
  const std::vector<LauncherRow> rows = launcher_rows();
  const json::Value *list = m.get("settings");
  if (!list || !list->is(T::kArray)) {
    out.push_back("there is no `settings`: the launcher's page would offer none of the program's settings");
  } else {
    std::vector<std::string> want, got;
    for (const LauncherRow &r : rows) want.push_back(r.id);
    for (const json::Value &e : list->array) got.push_back(e.str("id"));
    if (want != got)
      out.push_back("`settings` lists " + joined(got) + "; the program offers " + joined(want) + ", in that order");
    for (size_t i = 0; i < rows.size() && i < list->array.size(); ++i) {
      const LauncherRow &r = rows[i];
      const json::Value &e = list->array[i];
      if (e.str("id") != r.id) continue;
      const std::string where = "setting " + r.id;
      if (e.str("label") != r.label) out.push_back(where + ": its label is not the program's \"" + r.label + "\"");
      if (!one_sentence(e.str("help")))
        out.push_back(where + ": its help \"" + e.str("help") + "\" is not one plain sentence");
      if (e.str("group") != r.group) out.push_back(where + ": its group is not \"" + r.group + "\", its page's");
      const json::Value *adv = e.get("advanced");
      if (!adv || !adv->is(T::kBool) || adv->boolean != r.advanced)
        out.push_back(where + ": `advanced` is not " + (r.advanced ? "true" : "false"));
      if (e.str("in", "main") != "main") out.push_back(where + ": it is not in the settings file (main)");
      if (e.get("args") || e.get("bindings")) out.push_back(where + ": it has args or bindings");
      // Its default: the program's, for the one key it sets.
      const json::Value *def = e.get("defaults");
      if (!def || def->object.size() != 1 || def->object[0].first != r.key || def->object[0].second.string != r.fallback)
        out.push_back(where + ": its defaults are not {\"" + r.key + "\": " + r.fallback + "}, the program's");
      if (const json::Value *when = e.get("when"))
        for (const auto &[k, v] : when->object) {
          bool known = false;
          for (const LauncherRow &o : rows)
            if (o.key == k && std::find(o.values.begin(), o.values.end(), v.string) != o.values.end()) known = true;
          if (!known) out.push_back(where + ": its `when` names " + k + " = " + v.string + ", which no choice sets");
        }
      if (r.slider) {
        const json::Value *s = e.get("slider");
        auto num = [&](const char *k) {
          const json::Value *v = s ? s->get(k) : nullptr;
          return v && v->is(T::kNumber) ? v->number : -1e9;
        };
        if (!s || e.get("choices") || s->str("key") != r.key)
          out.push_back(where + ": it is not a slider setting " + r.key);
        else if (num("min") != r.lo || num("max") != r.hi || num("step") != r.step)
          out.push_back(where + ": its slider is not the program's " + std::to_string(r.lo) + " to " +
                        std::to_string(r.hi) + " in steps of " + std::to_string(r.step));
        else if (s->str("format") != "%d")
          out.push_back(where + ": its slider's format is not \"%d\" (the program reads whole numbers)");
        // Both ends kept as written, and one step past each brought back to it: the program's own ends.
        const std::string lo = std::to_string(r.lo), hi = std::to_string(r.hi);
        if (written_back(r.key, lo) != lo || written_back(r.key, hi) != hi)
          out.push_back(where + ": the program does not keep " + lo + " and " + hi + " as written");
        if (written_back(r.key, std::to_string(r.lo - r.step)) != lo ||
            written_back(r.key, std::to_string(r.hi + r.step)) != hi)
          out.push_back(where + ": the program's own ends are not " + lo + " and " + hi + " (one step past each read as " +
                        written_back(r.key, std::to_string(r.lo - r.step)) + " and " +
                        written_back(r.key, std::to_string(r.hi + r.step)) + ")");
        continue;
      }
      if (r.values.size() != r.labels.size()) {
        out.push_back(where + ": the program keeps " + joined(r.values) + ", which the page has no words for");
        continue;
      }
      const json::Value *choices = e.get("choices");
      if (!choices || !choices->is(T::kArray) || e.get("slider")) {
        out.push_back(where + ": it has no choices");
        continue;
      }
      std::vector<std::string> values;
      for (const json::Value &c : choices->array) {
        const json::Value *set = c.get("set");
        values.push_back(set && set->object.size() == 1 && set->object[0].first == r.key ? set->object[0].second.string
                                                                                         : "(another key)");
      }
      if (values != r.values)
        out.push_back(where + ": its choices set " + r.key + " to " + joined(values) + "; the program offers " +
                      joined(r.values));
      for (size_t k = 0; k < choices->array.size() && k < r.labels.size(); ++k)
        if (choices->array[k].str("label") != r.labels[k])
          out.push_back(where + ": its choice " + std::to_string(k + 1) + " is not called \"" + r.labels[k] + "\"");
      for (const std::string &v : r.values)
        if (const std::string back = written_back(r.key, v); back != v)
          out.push_back(where + ": " + r.key + " = " + v + " is written back by the program as " + back);
    }
  }
  // --- dumps: each ROM set's input, its one known good zip.
  if (const json::Value *in = m.get("inputs"); in && in->is(T::kArray)) {
    std::set<std::string> crcs;
    for (const GameDesc &g : games()) {
      const std::string id = "rom-" + std::string(g.id);
      const json::Value *input = nullptr;
      for (const json::Value &i : in->array)
        if (i.str("id") == id) input = &i;
      const json::Value *dumps = input ? input->get("dumps") : nullptr;
      if (!dumps || !dumps->is(T::kArray) || dumps->array.size() != 1) {
        out.push_back(id + ": it has not one known good copy in `dumps`");
        continue;
      }
      const json::Value &d = dumps->array[0];
      const std::string name = d.str("name"), crc = d.str("crc32");
      const json::Value *size = d.get("size");
      // Shown as "Matches the verified <name>": the MAME version and the game, as a set.
      if (name.rfind("MAME 0.289 ", 0) != 0 || name.size() < 16 || name.size() > 48 || name.substr(name.size() - 4) != " set")
        out.push_back(id + ": its dump's name \"" + name + "\" does not read as \"MAME 0.289 <game> set\"");
      if (!size || !size->is(T::kNumber) || size->number < 1e6)
        out.push_back(id + ": its dump has no size of the whole zip");
      if (crc.size() != 8 || crc.find_first_not_of("0123456789abcdef") != std::string::npos || !crcs.insert(crc).second)
        out.push_back(id + ": its dump's crc32 \"" + crc + "\" is not 8 small hex digits of its own");
    }
  }
  return out;
}

ZipWhole zip_whole(const std::filesystem::path &file) {
  ZipWhole z;
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    z.error = "cannot be read";
    return z;
  }
  std::vector<unsigned char> buf(1 << 20);
  mz_ulong crc = MZ_CRC32_INIT;
  for (;;) {
    in.read(reinterpret_cast<char *>(buf.data()), static_cast<std::streamsize>(buf.size()));
    const std::streamsize n = in.gcount();
    if (n <= 0) break;
    crc = mz_crc32(crc, buf.data(), static_cast<size_t>(n));
    z.size += static_cast<uint64_t>(n);
  }
  z.crc = static_cast<uint32_t>(crc);
  // A TorrentZip ends with its end of central directory record and the 22-character comment TORRENTZIPPED-XXXXXXXX,
  // the CRC-32 of the central directory in capital hex.
  constexpr size_t kTail = 22 + 22;
  if (z.size < kTail) return z;
  std::ifstream again(file, std::ios::binary);
  std::vector<unsigned char> tail(kTail);
  again.seekg(static_cast<std::streamoff>(z.size - kTail));
  again.read(reinterpret_cast<char *>(tail.data()), static_cast<std::streamsize>(kTail));
  if (!again) return z;
  auto u16 = [&](size_t at) { return static_cast<uint32_t>(tail[at] | (tail[at + 1] << 8)); };
  auto u32 = [&](size_t at) { return u16(at) | (u16(at + 2) << 16); };
  const std::string comment(reinterpret_cast<const char *>(tail.data()) + 22, 22);
  if (u32(0) != 0x06054b50 || u16(20) != 22 || comment.rfind("TORRENTZIPPED-", 0) != 0) return z;
  const uint32_t cd_size = u32(12), cd_offset = u32(16);
  if (cd_offset == 0xffffffffu || static_cast<uint64_t>(cd_offset) + cd_size > z.size) return z;
  std::vector<unsigned char> cd(cd_size);
  again.seekg(static_cast<std::streamoff>(cd_offset));
  again.read(reinterpret_cast<char *>(cd.data()), static_cast<std::streamsize>(cd_size));
  if (!again) return z;
  char hex[9];
  std::snprintf(hex, sizeof hex, "%08X", static_cast<unsigned>(mz_crc32(MZ_CRC32_INIT, cd.data(), cd.size())));
  z.torrentzip = comment.substr(14) == hex;
  return z;
}

}  // namespace rg
