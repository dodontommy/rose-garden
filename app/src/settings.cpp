#include "settings.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <set>
#include <sstream>
#include <vector>

#include "file_replace.h"
#include "strings.h"
#include "utf8.h"

namespace rg {
namespace {

std::string trim(std::string s) {
  const size_t a = s.find_first_not_of(" \t\r");
  const size_t b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// A TOML value of the kinds settings.toml uses: a basic string, an integer, a boolean or an array of strings.
struct Value {
  enum class Type { kNone, kString, kInt, kBool, kList } type = Type::kNone;
  std::string s;
  long long i = 0;
  bool b = false;
  std::vector<std::string> list;  // an array of strings
};

// A basic string starting at t[at] (the opening quote). Returns the index after its closing quote, or npos.
size_t parse_string(const std::string &t, size_t at, std::string &out) {
  out.clear();
  for (size_t k = at + 1; k < t.size(); ++k) {
    const char c = t[k];
    if (c == '"') return k + 1;
    if (c == '\\' && k + 1 < t.size()) {
      const char e = t[++k];
      out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
    } else {
      out += c;
    }
  }
  return std::string::npos;
}

Value parse_value(const std::string &raw) {
  Value v;
  std::string t = trim(raw);
  if (t.empty()) return v;
  if (t[0] == '[') {
    // An array of basic strings, on one line: ["Z", "Left Ctrl"].
    size_t k = 1;
    for (;;) {
      while (k < t.size() && (t[k] == ' ' || t[k] == '\t')) ++k;
      if (k < t.size() && t[k] == ']') {
        v.type = Value::Type::kList;
        return v;
      }
      if (k >= t.size() || t[k] != '"') return Value{};
      std::string item;
      k = parse_string(t, k, item);
      if (k == std::string::npos) return Value{};
      v.list.push_back(item);
      while (k < t.size() && (t[k] == ' ' || t[k] == '\t')) ++k;
      if (k < t.size() && t[k] == ',') ++k;
    }
  }
  if (t[0] == '"') {
    if (parse_string(t, 0, v.s) != std::string::npos) v.type = Value::Type::kString;  // else unterminated
    return v;
  }
  if (t[0] == '\'') {  // a literal string: everything up to the next ', no escapes
    const size_t close = t.find('\'', 1);
    if (close != std::string::npos) {
      v.s = t.substr(1, close - 1);
      v.type = Value::Type::kString;
    }
    return v;
  }
  const size_t hash = t.find('#');
  if (hash != std::string::npos) t = trim(t.substr(0, hash));
  if (t == "true" || t == "false") {
    v.type = Value::Type::kBool;
    v.b = t == "true";
    return v;
  }
  if (!t.empty() && t[0] == '+') t.erase(0, 1);
  long long n = 0;
  const auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), n);
  if (ec == std::errc() && end == t.data() + t.size()) {
    v.type = Value::Type::kInt;
    v.i = n;
    return v;
  }
  // A number with a fraction (100.0, 52.5), as a slider elsewhere may write one: to the nearest whole number, a half
  // away from zero. Read by hand, as the system's locale must not decide what the decimal point is.
  if (ec == std::errc() && end < t.data() + t.size() && *end == '.') {
    const char *f = end + 1, *stop = t.data() + t.size();
    if (f == stop || std::any_of(f, stop, [](char c) { return c < '0' || c > '9'; })) return v;
    const bool negative = t[0] == '-';
    v.type = Value::Type::kInt;
    v.i = n + (*f >= '5' ? (negative ? -1 : 1) : 0);
  }
  return v;
}

std::string quoted(const std::string &s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (c == '\n') {
      out += "\\n";
      continue;
    }
    out += c;
  }
  return out + "\"";
}

std::string quoted_list(const std::vector<std::string> &v) {
  std::string out = "[";
  for (size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + quoted(v[i]);
  return out + "]";
}

// A binding's inputs as read: at most kMaxInputs, none empty, none twice.
std::vector<std::string> inputs_of(const std::vector<std::string> &list) {
  std::vector<std::string> out;
  for (const std::string &s : list)
    if (!s.empty() && std::find(out.begin(), out.end(), s) == out.end() && out.size() < kMaxInputs) out.push_back(s);
  return out;
}

// `key` names a binding's keys, pad inputs or rate in [controls] ("p1_shot_keys"): sets `index` and `part`
// (0 keys, 1 pad, 2 rate).
bool binding_key(const std::string &key, int &index, int &part) {
  static const char *const kParts[] = {"_keys", "_pad", "_rate"};
  for (int p = 0; p < 3; ++p) {
    const std::string suffix = kParts[p];
    if (key.size() <= suffix.size() || key.compare(key.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
    const std::string name = key.substr(0, key.size() - suffix.size());
    for (int i = 0; i < kBinds; ++i)
      if (bind_key(i) == name) {
        index = i;
        part = p;
        return true;
      }
  }
  return false;
}

// The rate in kRates nearest `v`.
int nearest_rate(long long v) {
  int best = kRates[0];
  for (const int r : kRates)
    if (std::llabs(r - v) < std::llabs(best - v)) best = r;
  return best;
}

// The index of `s` in `names`, or -1.
int pick(const std::string &s, std::initializer_list<const char *> names) {
  int i = 0;
  for (const char *n : names) {
    if (s == n) return i;
    ++i;
  }
  return -1;
}
template <size_t N>
int pick_of(const std::string &s, const char *const (&names)[N]) {
  for (size_t i = 0; i < N; ++i)
    if (s == names[i]) return static_cast<int>(i);
  return -1;
}

// A number to the nearest `step` of `r`'s, within it.
int in_range(long long v, const SettingRange &r) {
  const long long half = r.step / 2;
  const long long stepped = (v >= 0 ? (v + half) / r.step : -((-v + half) / r.step)) * r.step;
  return static_cast<int>(std::clamp<long long>(stepped, r.lo, r.hi));
}

// A table's name or a key as written: without the spaces round it and the quotes TOML allows about each part.
std::string bare(const std::string &s) {
  std::string out;
  for (const char c : trim(s))
    if (c != '"' && c != '\'') out += c;
  return out;
}

}  // namespace

std::filesystem::path settings_path(const std::filesystem::path &data_dir) { return data_dir / "settings.toml"; }

Settings load_settings(const std::filesystem::path &data_dir, std::string &warning) {
  std::ifstream in(settings_path(data_dir), std::ios::binary);
  if (!in) return Settings{};
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::vector<int> bad;
  Settings s = settings_from_text(text, bad);
  if (!bad.empty()) {
    warning = path_to_utf8(settings_path(data_dir)) + ": line";
    if (bad.size() > 1) warning += "s";
    for (size_t i = 0; i < bad.size(); ++i) warning += (i ? ", " : " ") + std::to_string(bad[i]);
    warning += " could not be read; the default is used there";
  }
  return s;
}

Settings settings_from_text(const std::string &text, std::vector<int> &bad) {
  Settings s;
  std::istringstream in(text);
  std::string table, line;
  bool window_given = false;
  for (int n = 1; std::getline(in, line); ++n) {
    if (n == 1 && line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);  // a UTF-8 byte order mark
    line = trim(line);
    if (line.empty() || line[0] == '#') continue;
    if (line[0] == '[') {
      const size_t close = line.find(']');
      table = close == std::string::npos ? "" : bare(line.substr(1, close - 1));
      continue;
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
      bad.push_back(n);
      continue;
    }
    // A key outside every table may name its table itself (display.window = "window"), as TOML allows.
    std::string section = table, name = bare(line.substr(0, eq));
    if (section.empty() && name.find('.') != std::string::npos) {
      section = name.substr(0, name.rfind('.'));
      name = name.substr(name.rfind('.') + 1);
    }
    const std::string key = section + "." + name;
    const Value v = parse_value(line.substr(eq + 1));
    using T = Value::Type;
    bool used = true;
    if (key == "general.language" && v.type == T::kString) {
      s.language = v.s.empty() ? "auto" : v.s;
    } else if (key == "general.first_run_done" && v.type == T::kBool) {
      s.first_run_done = v.b;
    } else if (key == "general.last_game" && v.type == T::kString) {
      s.last_game = v.s;
    } else if (key == "general.practice_told" && v.type == T::kBool) {
      s.practice_told = v.b;
    } else if (key == "general.share_told" && v.type == T::kBool) {
      s.share_told = v.b;
    } else if (key == "general.share_name" && v.type == T::kString) {
      // Only a name the board takes (printable ASCII, 1 to 12, no space at either end); anything else is forgotten.
      bool ok = !v.s.empty() && v.s.size() <= 12 && v.s.front() != ' ' && v.s.back() != ' ';
      for (const char c : v.s) ok = ok && c >= 0x20 && c <= 0x7e;
      if (ok) s.share_name = v.s;
    } else if (key == "display.rotation" && v.type == T::kInt) {
      s.rotation = static_cast<int>(((v.i % 360 + 360) % 360) / 90 * 90);
    } else if (key == "display.fullscreen" && v.type == T::kBool) {
      // The first versions' switch: kept for a file they wrote, unless the file says `window` as well.
      if (!window_given) s.window = v.b ? WindowMode::kBorderless : WindowMode::kWindowed;
    } else if (key == "display.window" && v.type == T::kString && pick_of(v.s, kWindowValues) >= 0) {
      s.window = static_cast<WindowMode>(pick_of(v.s, kWindowValues));
      window_given = true;
    } else if (key == "display.scaling" && v.type == T::kString && pick_of(v.s, kScalingValues) >= 0) {
      s.scaling = static_cast<Scaling>(pick_of(v.s, kScalingValues));
    } else if (key == "display.smoothing" && v.type == T::kBool) {
      s.smoothing = v.b;
    } else if (key == "display.filter" && v.type == T::kString && pick_of(v.s, kFilterValues) >= 0) {
      s.filter = static_cast<Filter>(pick_of(v.s, kFilterValues));
    } else if (key == "display.filter_strength" && v.type == T::kInt) {
      s.filter_strength = in_range(v.i, kFilterStrengthRange);
    } else if (key == "display.brightness" && v.type == T::kInt) {
      s.brightness = in_range(v.i, kBrightnessRange);
    } else if (key == "display.screen" && v.type == T::kString && pick(v.s, {"auto", "chosen"}) >= 0) {
      s.screen.automatic = v.s == "auto";
    } else if (key == "display.screen_name" && v.type == T::kString) {
      s.screen.name = v.s;
    } else if ((key == "display.screen_width" || key == "display.screen_height" || key == "display.screen_x" ||
                key == "display.screen_y") &&
               v.type == T::kInt) {
      const int n = static_cast<int>(std::clamp<long long>(v.i, -1000000, 1000000));
      (key == "display.screen_width"    ? s.screen.w
       : key == "display.screen_height" ? s.screen.h
       : key == "display.screen_x"      ? s.screen.x
                                        : s.screen.y) = n;
    } else if (key == "display.screen_same_name" && v.type == T::kInt) {
      s.screen.same_name = static_cast<int>(std::clamp<long long>(v.i, 0, 64));
    } else if (key == "display.vsync" && v.type == T::kBool) {
      s.vsync = v.b;
    } else if (key == "display.side_panels" && v.type == T::kString && pick_of(v.s, kPanelValues) >= 0) {
      s.side_panels = static_cast<SidePanels>(pick_of(v.s, kPanelValues));
    } else if (key == "display.enemy_bullets" && v.type == T::kString && pick_of(v.s, kBulletValues) >= 0) {
      s.enemy_bullets = static_cast<EnemyBullets>(pick_of(v.s, kBulletValues));
    } else if (key == "gadgets.layout" && v.type == T::kString && pick_of(v.s, kLayoutValues) >= 0) {
      s.gadget_layout = static_cast<GadgetLayout>(pick_of(v.s, kLayoutValues));
    } else if (key == "gadgets.speed" && v.type == T::kBool) {
      s.gadget_speed = v.b;
    } else if (key == "gadgets.inputs" && v.type == T::kBool) {
      s.gadget_inputs = v.b;
    } else if (key == "gadgets.speed_side" && v.type == T::kString && pick(v.s, {"left", "right"}) >= 0) {
      s.gadget_speed_side = pick(v.s, {"left", "right"});
    } else if (key == "gadgets.inputs_side" && v.type == T::kString && pick(v.s, {"left", "right"}) >= 0) {
      s.gadget_inputs_side = pick(v.s, {"left", "right"});
    } else if ((key == "gadgets.rank" || key == "gadgets.medal" || key == "gadgets.items" || key == "gadgets.bombs" ||
                key == "gadgets.boss" || key == "gadgets.score_pace" || key == "gadgets.power" ||
                key == "gadgets.shield" || key == "gadgets.lives") &&
               v.type == T::kString && pick(v.s, {"off", "left", "right"}) >= 0) {
      const auto place = static_cast<GadgetPlace>(pick(v.s, {"off", "left", "right"}));
      (key == "gadgets.rank"    ? s.gadget_rank
       : key == "gadgets.medal" ? s.gadget_medal
       : key == "gadgets.items" ? s.gadget_items
       : key == "gadgets.bombs" ? s.gadget_bombs
       : key == "gadgets.boss"  ? s.gadget_boss
       : key == "gadgets.power" ? s.gadget_power
       : key == "gadgets.lives" ? s.gadget_lives
       : key == "gadgets.shield" ? s.gadget_shield
                                 : s.gadget_pace) = place;
    } else if (key == "gadgets.screen" && v.type == T::kString && pick(v.s, {"with_game", "chosen"}) >= 0) {
      s.gadget_screen.automatic = v.s == "with_game";
    } else if (key == "gadgets.screen_name" && v.type == T::kString) {
      s.gadget_screen.name = v.s;
    } else if ((key == "gadgets.screen_width" || key == "gadgets.screen_height" || key == "gadgets.screen_x" ||
                key == "gadgets.screen_y") &&
               v.type == T::kInt) {
      const int n = static_cast<int>(std::clamp<long long>(v.i, -1000000, 1000000));
      (key == "gadgets.screen_width"    ? s.gadget_screen.w
       : key == "gadgets.screen_height" ? s.gadget_screen.h
       : key == "gadgets.screen_x"      ? s.gadget_screen.x
                                        : s.gadget_screen.y) = n;
    } else if (key == "gadgets.screen_same_name" && v.type == T::kInt) {
      s.gadget_screen.same_name = static_cast<int>(std::clamp<long long>(v.i, 0, 64));
    } else if (key == "game.cpu_timing" && v.type == T::kString && pick_of(v.s, kCpuTimingValues) >= 0) {
      s.cpu_cache_timing = pick_of(v.s, kCpuTimingValues) == 1;
    } else if (key == "game.run_ahead" && v.type == T::kInt) {
      s.run_ahead = static_cast<int>(std::clamp<long long>(v.i, 0, 2));
    } else if (key == "game.ghost" && v.type == T::kString && pick_of(v.s, kGhostValues) >= 0) {
      s.ghost = static_cast<GhostChoice>(pick_of(v.s, kGhostValues));
    } else if (key == "game.cpu_engine" && v.type == T::kString && pick_of(v.s, kCpuEngineValues) >= 0) {
      s.cpu_engine_auto = pick_of(v.s, kCpuEngineValues) == 1;
    } else if (key == "controls.screenshot_key" && v.type == T::kString) {
      // The first versions' one screenshot key (and pad button, below): kept for a file they wrote.
      s.controls.bind[bind_index(Sys::kScreenshot)].keys = inputs_of({v.s});
    } else if (key == "controls.screenshot_pad" && v.type == T::kString) {
      s.controls.bind[bind_index(Sys::kScreenshot)].pad = inputs_of({v.s});
    } else if (key == "controls.free_play" && v.type == T::kBool) {
      s.controls.free_play = v.b;
    } else if (key == "controls.hold_start_pause" && v.type == T::kBool) {
      s.controls.hold_start_pause = v.b;
    } else if ((key == "controls.pad_p1" || key == "controls.pad_p2") && v.type == T::kString) {
      s.controls.pad_guid[key.back() == '1' ? 0 : 1] = v.s;
    } else if (int index = 0, part = 0;
               section == "controls" && binding_key(key.substr(9), index, part) &&
               (part == 2 ? v.type == T::kInt && is_rapid(index) : v.type == T::kList)) {
      Binding &b = s.controls.bind[static_cast<size_t>(index)];
      if (part == 0) b.keys = inputs_of(v.list);
      if (part == 1) b.pad = inputs_of(v.list);
      if (part == 2) b.rate = nearest_rate(v.i);
    } else if (key == "sound.master_volume" && v.type == T::kInt) {
      s.master_volume = static_cast<int>(std::clamp<long long>(v.i, kMasterVolumeRange.lo, kMasterVolumeRange.hi));
    } else if (key == "sound.latency_ms" && v.type == T::kInt) {
      int best = Settings::kLatencies[0];
      for (const int l : Settings::kLatencies)
        if (std::llabs(l - v.i) < std::llabs(best - v.i)) best = l;
      s.latency_ms = best;
    } else if (key == "sound.interface_sounds" && v.type == T::kBool) {
      s.interface_sounds = v.b;
    } else if (key == "updates.check_at_start" && v.type == T::kBool) {
      s.check_updates = v.b;
    } else if (key == "updates.skipped_version" && v.type == T::kString) {
      s.skipped_version = v.s;
    } else if (section.rfind("game.", 0) == 0 && key == section + ".rom_set" && v.type == T::kString) {
      if (!v.s.empty()) s.rom_set[section.substr(5)] = v.s;
    } else if (section.rfind("game.", 0) == 0 && key == section + ".ghost_file" && v.type == T::kString) {
      if (!v.s.empty()) s.ghost_name[section.substr(5)] = v.s;
    } else if (section.rfind("game.", 0) == 0 && key == section + ".volume" && v.type == T::kInt) {
      s.game_volume[section.substr(5)] = in_range(v.i, kGameVolumeRange);
    } else if (key == "clips.length" && v.type == T::kInt) {
      // The nearest of the lengths offered.
      int best = Settings::kClipLengths[0];
      for (const int l : Settings::kClipLengths)
        if (std::llabs(l - v.i) < std::llabs(best - v.i)) best = l;
      s.clip_seconds = best;
    } else if (key == "clips.size" && v.type == T::kString && pick(v.s, {"best", "25mb", "10mb"}) >= 0) {
      s.clip_size = pick(v.s, {"best", "25mb", "10mb"});
    } else if (key == "menu.title_index" && v.type == T::kInt) {
      s.title_index = static_cast<int>(std::clamp<long long>(v.i, 0, 31));
    } else if (key == "menu.settings_tab" && v.type == T::kInt) {
      s.settings_tab = static_cast<int>(std::clamp<long long>(v.i, 0, 5));
    } else {
      used = v.type != T::kNone;  // a key of a later version: kept quiet
    }
    if (!used) bad.push_back(n);
  }
  // A screen chosen with nothing to know it by again is Automatic.
  if (!s.screen.automatic && s.screen.name.empty() && (s.screen.w <= 0 || s.screen.h <= 0)) s.screen = ScreenChoice{};
  if (s.screen.automatic) s.screen = ScreenChoice{};
  if (!s.gadget_screen.automatic && s.gadget_screen.name.empty() && (s.gadget_screen.w <= 0 || s.gadget_screen.h <= 0))
    s.gadget_screen = ScreenChoice{};
  if (s.gadget_screen.automatic) s.gadget_screen = ScreenChoice{};
  return s;
}

std::string settings_text(const Settings &s) {
  std::ostringstream o;
  o << "# Rose Garden's settings. The program writes this file whenever a setting changes in its menus.\n\n";
  o << "[general]\n";
  o << "language = " << quoted(s.language) << "  # auto (the system's), or a file in lang/: en, ja\n";
  o << "first_run_done = " << (s.first_run_done ? "true" : "false") << "\n";
  o << "last_game = " << quoted(s.last_game) << "\n";
  o << "practice_told = " << (s.practice_told ? "true" : "false")
    << "  # the Practice page has said that a practice credit is Casual\n";
  o << "share_told = " << (s.share_told ? "true" : "false")
    << "  # the first Share said what goes to the replay board, and the player said yes\n";
  o << "share_name = " << quoted(s.share_name) << "  # the name shared runs go to the board as\n\n";
  o << "[display]\n";
  const auto &windows = kWindowValues;
  const auto &scalings = kScalingValues;
  const auto &filters = kFilterValues;
  const auto &panels = kPanelValues;
  o << "rotation = " << s.rotation << "  # degrees clockwise: 0, 90, 180 or 270\n";
  o << "scaling = " << quoted(scalings[static_cast<int>(s.scaling)]) << "  # fit, integer or stretch\n";
  o << "smoothing = " << (s.smoothing ? "true" : "false") << "\n";
  o << "filter = " << quoted(filters[static_cast<int>(s.filter)]) << "  # off, scanlines or crt\n";
  o << "filter_strength = " << s.filter_strength << "  # percent, 10 to 100\n";
  o << "brightness = " << s.brightness << "  # percent, 50 to 150\n";
  o << "window = " << quoted(windows[static_cast<int>(s.window)]) << "  # window, borderless or exclusive\n";
  o << "screen = " << quoted(s.screen.automatic ? "auto" : "chosen")
    << "  # auto: where the system puts the window; chosen: the screen below, found by its name, size and place\n";
  if (!s.screen.automatic) {
    o << "screen_name = " << quoted(s.screen.name) << "\n";
    o << "screen_width = " << s.screen.w << "  # pixels\n";
    o << "screen_height = " << s.screen.h << "\n";
    o << "screen_x = " << s.screen.x << "  # its place on the desktop\n";
    o << "screen_y = " << s.screen.y << "\n";
    if (s.screen.same_name > 1)
      o << "screen_same_name = " << s.screen.same_name << "  # screens of that name then; with fewer, only its place\n";
  }
  o << "vsync = " << (s.vsync ? "true" : "false") << "\n";
  o << "side_panels = " << quoted(panels[static_cast<int>(s.side_panels)]) << "  # off, plain or art\n";
  const auto &bullet_marks = kBulletValues;
  o << "enemy_bullets = " << quoted(bullet_marks[static_cast<int>(s.enemy_bullets)])
    << "  # off, outline or colour: the marks over the enemy bullets\n\n";
  o << "[gadgets]\n";
  const auto &layouts = kLayoutValues;
  const char *sides[] = {"left", "right"};
  o << "layout = " << quoted(layouts[static_cast<int>(s.gadget_layout)]) << "  # off, compact or full\n";
  o << "speed = " << (s.gadget_speed ? "true" : "false") << "\n";
  o << "speed_side = " << quoted(sides[s.gadget_speed_side ? 1 : 0]) << "  # left or right\n";
  o << "inputs = " << (s.gadget_inputs ? "true" : "false") << "\n";
  o << "inputs_side = " << quoted(sides[s.gadget_inputs_side ? 1 : 0]) << "  # left or right\n";
  const char *places[] = {"off", "left", "right"};
  o << "rank = " << quoted(places[static_cast<int>(s.gadget_rank)]) << "  # off, left or right\n";
  o << "power = " << quoted(places[static_cast<int>(s.gadget_power)]) << "  # off, left or right\n";
  o << "medal = " << quoted(places[static_cast<int>(s.gadget_medal)]) << "  # off, left or right\n";
  o << "lives = " << quoted(places[static_cast<int>(s.gadget_lives)]) << "  # off, left or right\n";
  o << "items = " << quoted(places[static_cast<int>(s.gadget_items)]) << "  # off, left or right\n";
  o << "bombs = " << quoted(places[static_cast<int>(s.gadget_bombs)]) << "  # off, left or right\n";
  o << "shield = " << quoted(places[static_cast<int>(s.gadget_shield)]) << "  # off, left or right\n";
  o << "boss = " << quoted(places[static_cast<int>(s.gadget_boss)]) << "  # off, left or right\n";
  o << "score_pace = " << quoted(places[static_cast<int>(s.gadget_pace)]) << "  # off, left or right\n";
  o << "screen = " << quoted(s.gadget_screen.automatic ? "with_game" : "chosen")
    << "  # with_game: beside the game; chosen: a window of their own on the screen below, found as the game's is\n";
  if (!s.gadget_screen.automatic) {
    o << "screen_name = " << quoted(s.gadget_screen.name) << "\n";
    o << "screen_width = " << s.gadget_screen.w << "  # pixels\n";
    o << "screen_height = " << s.gadget_screen.h << "\n";
    o << "screen_x = " << s.gadget_screen.x << "  # its place on the desktop\n";
    o << "screen_y = " << s.gadget_screen.y << "\n";
    if (s.gadget_screen.same_name > 1)
      o << "screen_same_name = " << s.gadget_screen.same_name << "  # screens of that name then\n";
  }
  o << "\n";
  o << "[game]\n";
  o << "cpu_timing = " << quoted(kCpuTimingValues[s.cpu_cache_timing ? 1 : 0])
    << "  # cache: the CPU's cache timing; interpreter: MAME's interpreter's. From the next credit\n";
  o << "cpu_engine = " << quoted(kCpuEngineValues[s.cpu_engine_auto ? 1 : 0])
    << "  # auto: the recompiler where the system allows it, else the interpreter; interpreter: always it. The same\n"
       "# game either way. From the next credit\n";
  o << "run_ahead = " << s.run_ahead
    << "  # 0, 1 or 2: frames the board runs ahead of the picture, so a press is seen sooner. The same game\n";
  {
    const auto &ghosts = kGhostValues;
    o << "ghost = " << quoted(ghosts[static_cast<int>(s.ghost)])
      << "  # off; best: the best straight run kept of the game; file: the ghost file chosen for it\n\n";
  }
  o << "[sound]\n";
  o << "master_volume = " << s.master_volume << "  # percent\n";
  o << "latency_ms = " << s.latency_ms << "  # 30, 50, 80 or 120\n";
  o << "interface_sounds = " << (s.interface_sounds ? "true" : "false") << "\n\n";
  o << "[clips]\n";
  const char *sizes[] = {"best", "25mb", "10mb"};
  o << "length = " << s.clip_seconds << "  # seconds the clip button saves: 15, 30 or 60\n";
  o << "size = " << quoted(sizes[std::clamp(s.clip_size, 0, 2)])
    << "  # best: the sharpest picture; 25mb or 10mb: made to fit in that much\n\n";
  o << "[controls]\n";
  o << "# Each action's keys (SDL's key names) and pad inputs (SDL's button names; a stick's axis with + or -, as\n"
       "# \"lefty-\" for the left stick up; \"lefttrigger\"), two at most; [] for none. Rapid-fire buttons have a rate\n"
       "# in presses a second: 5, 6, 8, 10, 12, 15, 20 or 30.\n";
  o << "free_play = " << (s.controls.free_play ? "true" : "false") << "  # Start puts a coin in first\n";
  o << "hold_start_pause = " << (s.controls.hold_start_pause ? "true" : "false")
    << "  # player 1's pad Start held for a second opens the pause menu\n";
  o << "pad_p1 = " << quoted(s.controls.pad_guid[0]) << "  # the pad each player chose (SDL's GUID); \"\": the first plugged in\n";
  o << "pad_p2 = " << quoted(s.controls.pad_guid[1]) << "\n";
  for (int i = 0; i < kBinds; ++i) {
    const Binding &b = s.controls.bind[static_cast<size_t>(i)];
    const std::string name = bind_key(i);
    o << name << "_keys = " << quoted_list(b.keys) << "\n";
    o << name << "_pad = " << quoted_list(b.pad) << "\n";
    if (is_rapid(i)) o << name << "_rate = " << b.rate << "\n";
  }
  o << "\n";
  o << "[updates]\n";
  o << "check_at_start = " << (s.check_updates ? "true" : "false") << "  # ask GitHub once for a newer release\n";
  o << "skipped_version = " << quoted(s.skipped_version) << "\n\n";
  std::set<std::string> own;  // the games with something of their own to keep
  for (const auto &[id, path] : s.rom_set)
    if (!path.empty()) own.insert(id);
  for (const auto &[id, volume] : s.game_volume) own.insert(id);
  for (const auto &[id, name] : s.ghost_name)
    if (!name.empty()) own.insert(id);
  for (const std::string &id : own) {
    o << "[game." << id << "]\n";
    if (const auto it = s.rom_set.find(id); it != s.rom_set.end() && !it->second.empty())
      o << "rom_set = " << quoted(it->second) << "  # the ROM set: a zip or a folder\n";
    if (const auto it = s.ghost_name.find(id); it != s.ghost_name.end() && !it->second.empty())
      o << "ghost_file = " << quoted(it->second) << "  # the ghost file chosen, as it was named (kept as ghost.ghost)\n";
    if (s.game_volume.count(id)) o << "volume = " << s.volume_of(id) << "  # percent, 50 to 150, over master_volume\n";
    o << "\n";
  }
  o << "[menu]\n";
  o << "title_index = " << s.title_index << "\n";
  o << "settings_tab = " << s.settings_tab << "\n";
  return o.str();
}

std::string save_settings(const std::filesystem::path &data_dir, const Settings &s) {
  const std::filesystem::path path = settings_path(data_dir);
  std::error_code ec;
  std::filesystem::create_directories(data_dir, ec);
  std::filesystem::path temp = path;
  temp += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    const std::string text = settings_text(s);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (!out) return format(tr(S::kIoCannotWrite), {path_to_utf8(temp)});
  }
  replace_file(temp, path, ec);
  if (ec) return format(tr(S::kIoCannotReplace), {path_to_utf8(path), ec.message()});
  return {};
}

}  // namespace rg
