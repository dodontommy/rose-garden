#include "settings.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <initializer_list>
#include <sstream>

#include "utf8.h"

namespace rg {
namespace {

std::string trim(std::string s) {
  const size_t a = s.find_first_not_of(" \t\r");
  const size_t b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// A TOML value of the kinds settings.toml uses: a basic string, an integer or a boolean.
struct Value {
  enum class Type { kNone, kString, kInt, kBool } type = Type::kNone;
  std::string s;
  long long i = 0;
  bool b = false;
};

Value parse_value(const std::string &raw) {
  Value v;
  std::string t = trim(raw);
  if (t.empty()) return v;
  if (t[0] == '"') {
    std::string out;
    for (size_t k = 1; k < t.size(); ++k) {
      const char c = t[k];
      if (c == '"') {
        v.type = Value::Type::kString;
        v.s = out;
        return v;
      }
      if (c == '\\' && k + 1 < t.size()) {
        const char e = t[++k];
        out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
      } else {
        out += c;
      }
    }
    return v;  // unterminated
  }
  const size_t hash = t.find('#');
  if (hash != std::string::npos) t = trim(t.substr(0, hash));
  if (t == "true" || t == "false") {
    v.type = Value::Type::kBool;
    v.b = t == "true";
    return v;
  }
  long long n = 0;
  const auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), n);
  if (ec == std::errc() && end == t.data() + t.size()) {
    v.type = Value::Type::kInt;
    v.i = n;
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

// The index of `s` in `names`, or -1.
int pick(const std::string &s, std::initializer_list<const char *> names) {
  int i = 0;
  for (const char *n : names) {
    if (s == n) return i;
    ++i;
  }
  return -1;
}

}  // namespace

std::filesystem::path settings_path(const std::filesystem::path &data_dir) { return data_dir / "settings.toml"; }

Settings load_settings(const std::filesystem::path &data_dir, std::string &warning) {
  Settings s;
  std::ifstream in(settings_path(data_dir), std::ios::binary);
  if (!in) return s;
  std::string section, line;
  std::vector<std::string> bad;
  bool window_given = false;
  for (int n = 1; std::getline(in, line); ++n) {
    line = trim(line);
    if (line.empty() || line[0] == '#') continue;
    if (line[0] == '[') {
      const size_t close = line.find(']');
      section = close == std::string::npos ? "" : trim(line.substr(1, close - 1));
      continue;
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
      bad.push_back(std::to_string(n));
      continue;
    }
    const std::string key = section + "." + trim(line.substr(0, eq));
    const Value v = parse_value(line.substr(eq + 1));
    using T = Value::Type;
    bool used = true;
    if (key == "general.language" && v.type == T::kString) {
      s.language = v.s == "ja" ? Lang::kJa : Lang::kEn;
    } else if (key == "general.first_run_done" && v.type == T::kBool) {
      s.first_run_done = v.b;
    } else if (key == "general.last_game" && v.type == T::kString) {
      s.last_game = v.s;
    } else if (key == "display.rotation" && v.type == T::kInt) {
      s.rotation = static_cast<int>(((v.i % 360 + 360) % 360) / 90 * 90);
    } else if (key == "display.fullscreen" && v.type == T::kBool) {
      // The first versions' switch: kept for a file they wrote, unless the file says `window` as well.
      if (!window_given) s.window = v.b ? WindowMode::kBorderless : WindowMode::kWindowed;
    } else if (key == "display.window" && v.type == T::kString && pick(v.s, {"window", "borderless", "exclusive"}) >= 0) {
      s.window = static_cast<WindowMode>(pick(v.s, {"window", "borderless", "exclusive"}));
      window_given = true;
    } else if (key == "display.scaling" && v.type == T::kString && pick(v.s, {"fit", "integer", "stretch"}) >= 0) {
      s.scaling = static_cast<Scaling>(pick(v.s, {"fit", "integer", "stretch"}));
    } else if (key == "display.smoothing" && v.type == T::kBool) {
      s.smoothing = v.b;
    } else if (key == "display.filter" && v.type == T::kString && pick(v.s, {"off", "scanlines", "crt"}) >= 0) {
      s.filter = static_cast<Filter>(pick(v.s, {"off", "scanlines", "crt"}));
    } else if (key == "display.filter_strength" && v.type == T::kInt) {
      s.filter_strength = static_cast<int>(std::clamp<long long>((v.i + 5) / 10 * 10, 10, 100));
    } else if (key == "display.brightness" && v.type == T::kInt) {
      s.brightness = static_cast<int>(std::clamp<long long>((v.i + 2) / 5 * 5, 50, 150));
    } else if (key == "display.vsync" && v.type == T::kBool) {
      s.vsync = v.b;
    } else if (key == "display.side_panels" && v.type == T::kString && pick(v.s, {"off", "plain", "art"}) >= 0) {
      s.side_panels = static_cast<SidePanels>(pick(v.s, {"off", "plain", "art"}));
    } else if (key == "controls.screenshot_key" && v.type == T::kString) {
      s.screenshot_key = v.s;
    } else if (key == "controls.screenshot_pad" && v.type == T::kString) {
      s.screenshot_pad = v.s;
    } else if (key == "sound.master_volume" && v.type == T::kInt) {
      s.master_volume = static_cast<int>(std::clamp<long long>(v.i, 0, 100));
    } else if (key == "sound.latency_ms" && v.type == T::kInt) {
      int best = Settings::kLatencies[0];
      for (const int l : Settings::kLatencies)
        if (std::llabs(l - v.i) < std::llabs(best - v.i)) best = l;
      s.latency_ms = best;
    } else if (key == "sound.interface_sounds" && v.type == T::kBool) {
      s.interface_sounds = v.b;
    } else if (key == "menu.title_index" && v.type == T::kInt) {
      s.title_index = static_cast<int>(std::clamp<long long>(v.i, 0, 31));
    } else if (key == "menu.settings_tab" && v.type == T::kInt) {
      s.settings_tab = static_cast<int>(std::clamp<long long>(v.i, 0, 4));
    } else {
      used = v.type != T::kNone;  // a key of a later version: kept quiet
    }
    if (!used) bad.push_back(std::to_string(n));
  }
  if (!bad.empty()) {
    warning = path_to_utf8(settings_path(data_dir)) + ": line";
    if (bad.size() > 1) warning += "s";
    for (size_t i = 0; i < bad.size(); ++i) warning += (i ? ", " : " ") + bad[i];
    warning += " could not be read; the default is used there";
  }
  return s;
}

std::string save_settings(const std::filesystem::path &data_dir, const Settings &s) {
  std::ostringstream o;
  o << "# Rose Garden's settings. The program writes this file whenever a setting changes in its menus.\n\n";
  o << "[general]\n";
  o << "language = " << quoted(s.language == Lang::kJa ? "ja" : "en") << "\n";
  o << "first_run_done = " << (s.first_run_done ? "true" : "false") << "\n";
  o << "last_game = " << quoted(s.last_game) << "\n\n";
  o << "[display]\n";
  const char *windows[] = {"window", "borderless", "exclusive"};
  const char *scalings[] = {"fit", "integer", "stretch"};
  const char *filters[] = {"off", "scanlines", "crt"};
  const char *panels[] = {"off", "plain", "art"};
  o << "rotation = " << s.rotation << "  # degrees clockwise: 0, 90, 180 or 270\n";
  o << "scaling = " << quoted(scalings[static_cast<int>(s.scaling)]) << "  # fit, integer or stretch\n";
  o << "smoothing = " << (s.smoothing ? "true" : "false") << "\n";
  o << "filter = " << quoted(filters[static_cast<int>(s.filter)]) << "  # off, scanlines or crt\n";
  o << "filter_strength = " << s.filter_strength << "  # percent, 10 to 100\n";
  o << "brightness = " << s.brightness << "  # percent, 50 to 150\n";
  o << "window = " << quoted(windows[static_cast<int>(s.window)]) << "  # window, borderless or exclusive\n";
  o << "vsync = " << (s.vsync ? "true" : "false") << "\n";
  o << "side_panels = " << quoted(panels[static_cast<int>(s.side_panels)]) << "  # off, plain or art\n\n";
  o << "[sound]\n";
  o << "master_volume = " << s.master_volume << "  # percent\n";
  o << "latency_ms = " << s.latency_ms << "  # 30, 50, 80 or 120\n";
  o << "interface_sounds = " << (s.interface_sounds ? "true" : "false") << "\n\n";
  o << "[controls]\n";
  o << "screenshot_key = " << quoted(s.screenshot_key) << "  # SDL's name for the key; \"\" for none\n";
  o << "screenshot_pad = " << quoted(s.screenshot_pad) << "  # SDL's name for the pad button; \"\" for none\n\n";
  o << "[menu]\n";
  o << "title_index = " << s.title_index << "\n";
  o << "settings_tab = " << s.settings_tab << "\n";
  const std::filesystem::path path = settings_path(data_dir);
  std::error_code ec;
  std::filesystem::create_directories(data_dir, ec);
  std::filesystem::path temp = path;
  temp += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    const std::string text = o.str();
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (!out) return "cannot write " + path_to_utf8(temp);
  }
  std::filesystem::rename(temp, path, ec);
  if (ec) return "cannot replace " + path_to_utf8(path) + ": " + ec.message();
  return {};
}

}  // namespace rg
