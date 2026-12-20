#include "strings.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <map>
#include <optional>

#include "utf8.h"

namespace rg {
namespace {

constexpr size_t kStrings = static_cast<size_t>(S::kCount);

// "PlayNote" -> "play_note": a capital after a small letter or a digit starts a new word.
std::string snake(const char *name) {
  std::string out;
  for (size_t i = 0; name[i]; ++i) {
    const char c = name[i];
    const bool cap = c >= 'A' && c <= 'Z';
    if (cap && i > 0) {
      const char p = name[i - 1];
      if ((p >= 'a' && p <= 'z') || (p >= '0' && p <= '9')) out += '_';
    }
    out += cap ? static_cast<char>(c - 'A' + 'a') : c;
  }
  return out;
}

const std::array<std::string, kStrings> &keys() {
  static const std::array<std::string, kStrings> k = [] {
    std::array<std::string, kStrings> out;
    const char *names[] = {
#define RG_NAME(name) #name,
        RG_STRINGS(RG_NAME)
#undef RG_NAME
    };
    for (size_t i = 0; i < kStrings; ++i) out[i] = snake(names[i]);
    return out;
  }();
  return k;
}

struct Table {
  LanguageInfo info;
  std::array<std::optional<std::string>, kStrings> text;
};

std::map<std::string, Table> g_tables;
std::vector<LanguageInfo> g_list;
std::string g_lang = "en", g_fixed_system;
const Table *g_cur = nullptr, *g_en = nullptr;

// A TOML basic string at t[at] (the opening quote): \n \t \" \\ \uXXXX \UXXXXXXXX. Returns the index after its
// closing quote, or npos.
size_t basic_string(const std::string &t, size_t at, std::string &out) {
  out.clear();
  for (size_t k = at + 1; k < t.size(); ++k) {
    const char c = t[k];
    if (c == '"') return k + 1;
    if (c != '\\') {
      out += c;
      continue;
    }
    if (++k >= t.size()) return std::string::npos;
    const char e = t[k];
    if (e == 'u' || e == 'U') {
      const size_t n = e == 'u' ? 4 : 8;
      if (k + n >= t.size()) return std::string::npos;
      char32_t cp = 0;
      for (size_t j = 1; j <= n; ++j) {
        const char h = t[k + j];
        const int v = h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1;
        if (v < 0) return std::string::npos;
        cp = cp * 16 + static_cast<char32_t>(v);
      }
      out += utf8_of(cp);
      k += n;
      continue;
    }
    switch (e) {
      case 'n': out += '\n'; break;
      case 't': out += '\t'; break;
      case '"': out += '"'; break;
      case '\\': out += '\\'; break;
      default: return std::string::npos;
    }
  }
  return std::string::npos;
}

std::string trim(const std::string &s) {
  const size_t a = s.find_first_not_of(" \t\r");
  const size_t b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// Reads one file into `t`. Returns the lines it could not read, as "file: line n, m".
std::string read_file(const std::filesystem::path &path, Table &t) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return path_to_utf8(path) + ": cannot be read";
  std::map<std::string, size_t> index;
  for (size_t i = 0; i < kStrings; ++i) index[keys()[i]] = i;
  std::string line, bad;
  for (int n = 1; std::getline(in, line); ++n) {
    if (n == 1 && line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);  // a byte-order mark some editors add
    line = trim(line);
    if (line.empty() || line[0] == '#' || line[0] == '[') continue;
    const size_t eq = line.find('=');
    std::string key = eq == std::string::npos ? std::string() : trim(line.substr(0, eq));
    if (key.size() > 1 && key.front() == '"' && key.back() == '"') key = key.substr(1, key.size() - 2);
    const std::string rest = eq == std::string::npos ? std::string() : trim(line.substr(eq + 1));
    std::string value;
    const size_t end = rest.empty() || rest[0] != '"' ? std::string::npos : basic_string(rest, 0, value);
    const std::string after = end == std::string::npos ? std::string() : trim(rest.substr(end));
    if (key.empty() || end == std::string::npos || (!after.empty() && after[0] != '#')) {
      bad += (bad.empty() ? "" : ", ") + std::to_string(n);
      continue;
    }
    if (key == "language_name") {
      t.info.name = value;
      continue;
    }
    if (const auto it = index.find(key); it != index.end()) t.text[it->second] = value;
    // A key the program does not know (a later version's) is let be.
  }
  t.info.keys = static_cast<size_t>(std::count_if(t.text.begin(), t.text.end(), [](const auto &v) { return v.has_value(); }));
  return bad.empty() ? std::string() : path_to_utf8(path) + ": line(s) " + bad + " could not be read";
}

void choose(const std::string &code) {
  const auto it = g_tables.find(code);
  g_cur = it == g_tables.end() ? g_en : &it->second;
  g_lang = g_cur ? g_cur->info.code : "en";
}

}  // namespace

std::string load_languages(const std::vector<std::filesystem::path> &dirs) {
  g_tables.clear();
  g_list.clear();
  g_cur = g_en = nullptr;
  std::string problems;
  for (const std::filesystem::path &dir : dirs) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) continue;
    for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
      const std::filesystem::path &p = entry.path();
      if (p.extension() != ".toml") continue;
      std::string code = path_to_utf8(p.stem());
      std::transform(code.begin(), code.end(), code.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
      Table t;
      t.info.code = code;
      const std::string e = read_file(p, t);
      if (!e.empty()) problems += (problems.empty() ? "" : "; ") + e;
      if (t.info.name.empty()) t.info.name = code;
      g_tables[code] = std::move(t);
    }
  }
  if (const auto en = g_tables.find("en"); en != g_tables.end()) g_en = &en->second;
  if (!g_en) {
    problems += std::string(problems.empty() ? "" : "; ") + "no English language file (lang/en.toml): the keys are shown";
  } else if (g_en->info.keys < kStrings) {
    problems += std::string(problems.empty() ? "" : "; ") + "lang/en.toml lacks " +
                std::to_string(kStrings - g_en->info.keys) + " of the program's strings";
  }
  for (const auto &[code, t] : g_tables) g_list.push_back(t.info);
  std::stable_sort(g_list.begin(), g_list.end(),
                   [](const LanguageInfo &a, const LanguageInfo &b) { return (a.code == "en") > (b.code == "en"); });
  choose(g_lang);
  return problems;
}

const std::vector<LanguageInfo> &languages() { return g_list; }

void fix_system_language(const std::string &code) { g_fixed_system = code; }

std::string system_language() {
  if (!g_fixed_system.empty()) return g_tables.count(g_fixed_system) ? g_fixed_system : "en";
  int n = 0;
  std::string found = "en";
  if (SDL_Locale **locales = SDL_GetPreferredLocales(&n)) {
    for (int i = 0; i < n && locales[i]; ++i) {
      std::string code = locales[i]->language ? locales[i]->language : "";
      std::transform(code.begin(), code.end(), code.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
      if (g_tables.count(code)) {
        found = code;
        break;
      }
    }
    SDL_free(locales);
  }
  return found;
}

void set_language(const std::string &choice) { choose(choice == "auto" ? system_language() : choice); }

const std::string &language() { return g_lang; }

bool japanese() { return g_lang == "ja"; }

std::string next_language() {
  if (g_list.empty()) return "en";
  for (size_t i = 0; i < g_list.size(); ++i)
    if (g_list[i].code == g_lang) return g_list[(i + 1) % g_list.size()].code;
  return g_list.front().code;
}

std::string language_name(const std::string &code) {
  const auto it = g_tables.find(code);
  return it == g_tables.end() ? code : it->second.info.name;
}

const char *tr(S id) {
  const size_t i = static_cast<size_t>(id);
  if (g_cur && g_cur->text[i]) return g_cur->text[i]->c_str();
  return tr_en(id);
}

const char *tr_en(S id) {
  const size_t i = static_cast<size_t>(id);
  if (g_en && g_en->text[i]) return g_en->text[i]->c_str();
  return keys()[i].c_str();
}

const std::string &key_of(S id) { return keys()[static_cast<size_t>(id)]; }

const char *tr_from(const std::string &code, S id) {
  const auto it = g_tables.find(code);
  if (it == g_tables.end()) return nullptr;
  const auto &v = it->second.text[static_cast<size_t>(id)];
  return v ? v->c_str() : nullptr;
}

std::string format(const char *pattern, std::initializer_list<std::string> args) {
  const std::vector<std::string> a(args);
  std::string out;
  size_t next = 0;
  for (const char *p = pattern; *p; ++p) {
    if (p[0] == '%' && p[1] == 's') {
      if (next < a.size()) out += a[next];
      ++next;
      ++p;
      continue;
    }
    if (p[0] == '{' && p[1] >= '1' && p[1] <= '9' && p[2] == '}') {
      const size_t k = static_cast<size_t>(p[1] - '1');
      if (k < a.size()) out += a[k];
      p += 2;
      continue;
    }
    out += *p;
  }
  return out;
}

}  // namespace rg
