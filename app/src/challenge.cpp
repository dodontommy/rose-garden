// Challenges (challenge.h): the file, its strict reading, the judge and the proof.
#include "challenge.h"

#include "challenge_judge.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "gadgets.h"
#include "games.h"
#include "replay_check.h"
#include "sha256.h"
#include "utf8.h"

namespace rg {

namespace {

constexpr double kRate = 60.024;  // the board's frames a second (App::kFrameRate)
constexpr uint32_t kBossScore = 100000;  // a stage's boss's core is worth this or more (findings.md, "Bosses")

uint8_t ram8(const ibara::Machine &m, uint32_t a) {
  const std::vector<uint8_t> &ram = m.work_ram();
  const uint32_t at = a - ibara::Machine::kWorkRamBase;
  return at < ram.size() ? ram[at] : 0;
}

uint32_t ram32(const ibara::Machine &m, uint32_t a) {
  return static_cast<uint32_t>(ram8(m, a)) << 24 | static_cast<uint32_t>(ram8(m, a + 1)) << 16 |
         static_cast<uint32_t>(ram8(m, a + 2)) << 8 | ram8(m, a + 3);
}

std::string quote_text(std::string_view s) {
  std::string out = "\"";
  for (const char ch : s) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\t') out += "\\t";
    else if (c == '\r') out += "\\r";
    else if (c < 0x20 || c == 0x7F) {
      char b[8];
      std::snprintf(b, sizeof b, "\\u%04X", c);
      out += b;
    } else {
      out += ch;
    }
  }
  return out + "\"";
}

// Strict UTF-8: no overlong forms, no surrogates, nothing past U+10FFFF, no NUL.
bool good_utf8(std::string_view s) {
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == 0) return false;
    if (c < 0x80) {
      ++i;
      continue;
    }
    int n = 0;
    char32_t cp = 0, least = 0;
    if ((c & 0xE0) == 0xC0) n = 1, cp = c & 0x1F, least = 0x80;
    else if ((c & 0xF0) == 0xE0) n = 2, cp = c & 0x0F, least = 0x800;
    else if ((c & 0xF8) == 0xF0) n = 3, cp = c & 0x07, least = 0x10000;
    else return false;
    if (i + static_cast<size_t>(n) >= s.size()) return false;
    for (int k = 1; k <= n; ++k) {
      const unsigned char d = static_cast<unsigned char>(s[i + static_cast<size_t>(k)]);
      if ((d & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (d & 0x3F);
    }
    if (cp < least || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    i += static_cast<size_t>(n) + 1;
  }
  return true;
}

std::string trim(std::string_view s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
  return std::string(s.substr(a, b - a));
}

// A value of the file: a whole number, true or false, a string, or a list of strings.
struct Value {
  enum Kind { kInt, kBool, kString, kList } kind = kInt;
  long long i = 0;
  bool b = false;
  std::string s;
  std::vector<std::string> list;
};

// A string from `v` at `at` (its opening quote), with the escapes the file writes; `at` moves past its closing quote.
bool read_string(std::string_view v, size_t &at, std::string &out) {
  if (at >= v.size() || v[at] != '"') return false;
  ++at;
  out.clear();
  while (at < v.size()) {
    const char c = v[at++];
    if (c == '"') return true;
    if (static_cast<unsigned char>(c) < 0x20) return false;  // a tab or control character inside: written escaped
    if (c != '\\') {
      out += c;
      continue;
    }
    if (at >= v.size()) return false;
    const char e = v[at++];
    switch (e) {
      case '"': out += '"'; break;
      case '\\': out += '\\'; break;
      case 'n': out += '\n'; break;
      case 't': out += '\t'; break;
      case 'r': out += '\r'; break;
      case 'u': {
        if (at + 4 > v.size()) return false;
        char32_t cp = 0;
        for (int k = 0; k < 4; ++k) {
          const char h = v[at++];
          cp <<= 4;
          if (h >= '0' && h <= '9') cp |= static_cast<char32_t>(h - '0');
          else if (h >= 'A' && h <= 'F') cp |= static_cast<char32_t>(h - 'A' + 10);
          else if (h >= 'a' && h <= 'f') cp |= static_cast<char32_t>(h - 'a' + 10);
          else return false;
        }
        if (cp == 0 || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        out += utf8_of(cp);
        break;
      }
      default: return false;
    }
  }
  return false;
}

bool read_value(std::string_view v, Value &out) {
  if (v.empty()) return false;
  if (v == "true" || v == "false") {
    out.kind = Value::kBool;
    out.b = v == "true";
    return true;
  }
  if (v[0] == '"') {
    size_t at = 0;
    out.kind = Value::kString;
    return read_string(v, at, out.s) && at == v.size();
  }
  if (v[0] == '[') {
    out.kind = Value::kList;
    size_t at = 1;
    auto skip = [&] {
      while (at < v.size() && (v[at] == ' ' || v[at] == '\t')) ++at;
    };
    skip();
    if (at < v.size() && v[at] == ']') return at + 1 == v.size();
    while (true) {
      skip();
      std::string s;
      if (!read_string(v, at, s)) return false;
      if (out.list.size() >= 16) return false;
      out.list.push_back(std::move(s));
      skip();
      if (at >= v.size()) return false;
      if (v[at] == ']') return at + 1 == v.size();
      if (v[at] != ',') return false;
      ++at;
    }
  }
  // A whole number: at most twelve digits, no sign, no leading zero but 0 itself.
  if (v.size() > 12) return false;
  for (const char c : v)
    if (c < '0' || c > '9') return false;
  if (v.size() > 1 && v[0] == '0') return false;
  out.kind = Value::kInt;
  out.i = std::stoll(std::string(v));
  return true;
}

// The keys a file may hold, in the order the program writes them.
const char *const kKeys[] = {"challenge", "game",   "name",  "text",        "stage", "boss",   "ship",
                             "custom",    "lives",  "bombs", "power",       "options", "option_type",
                             "medal",     "shield", "rank",  "goal",        "rules", "check"};

bool known_key(std::string_view k) {
  for (const char *x : kKeys)
    if (k == x) return true;
  return false;
}

// Whether the game has the value the key sets (ship and custom: a choice of them).
bool game_has(const PracticeGame &g, std::string_view k) {
  if (k == "ship") return g.ships > 1 && g.ship_step;
  if (k == "custom") return g.customs > 0;
  if (k == "bombs") return g.has(PracticeValue::kBombs);
  if (k == "power") return g.has(PracticeValue::kPower);
  if (k == "options") return g.has(PracticeValue::kOptions);
  if (k == "option_type") return g.has(PracticeValue::kOptions) && g.has(PracticeValue::kOptionType) && g.option_types > 0;
  if (k == "medal") return g.has(PracticeValue::kMedal);
  if (k == "shield") return g.has(PracticeValue::kShield);
  return true;
}

bool offers_same_ship(const PracticeGame &g) { return g.ships > 1 && g.ship_step; }
bool offers_same_shot(const PracticeGame &g) { return game_has(g, "option_type"); }

std::string rank_hex(uint32_t r) {
  char b[16];
  std::snprintf(b, sizeof b, "%06X", static_cast<unsigned>(r & 0xFFFFFF));
  return b;
}

std::string canonical_body(const Challenge &c) {
  const PracticeGame *g = practice_game(c.game);
  std::ostringstream o;
  o << "challenge = " << kChallengeFormat << "\n";
  o << "game = " << quote_text(c.game) << "\n";
  o << "name = " << quote_text(c.name) << "\n";
  o << "text = " << quote_text(c.text) << "\n";
  o << "stage = " << c.start.stage << "\n";
  o << "boss = " << (c.start.boss ? "true" : "false") << "\n";
  auto num = [&](const char *k, const std::optional<int> &v) {
    if (g && game_has(*g, k) && v) o << k << " = " << *v << "\n";
  };
  if (g && game_has(*g, "ship")) o << "ship = " << c.start.ship << "\n";
  if (g && game_has(*g, "custom")) o << "custom = " << c.start.custom << "\n";
  num("lives", c.start.lives);
  num("bombs", c.start.bombs);
  num("power", c.start.power);
  num("options", c.start.options);
  num("option_type", c.start.option_type);
  num("medal", c.start.medal);
  num("shield", c.start.shield);
  o << "rank = " << quote_text(rank_hex(c.start.rank.value_or(0xFFFFFF))) << "\n";
  o << "goal = " << quote_text(goal_name(c.goal)) << "\n";
  std::vector<std::string> rules;
  if (c.score > 0) rules.push_back("score " + std::to_string(c.score));
  if (c.seconds > 0) rules.push_back("time " + std::to_string(c.seconds));
  if (c.no_bombs) rules.push_back("no-bombs");
  if (c.no_miss) rules.push_back("no-miss");
  if (c.same_ship) rules.push_back("same-ship");
  if (c.same_shot) rules.push_back("same-shot");
  o << "rules = [";
  for (size_t i = 0; i < rules.size(); ++i) o << (i ? ", " : "") << quote_text(rules[i]);
  o << "]\n";
  return o.str();
}

ChallengeRefusal refuse(S why, std::string_view what = {}) {
  return ChallengeRefusal{why, challenge_shown(what, 32)};
}

}  // namespace

const char *goal_name(ChallengeGoal g) {
  switch (g) {
    case ChallengeGoal::kStage: return "stage";
    case ChallengeGoal::kScore: return "score";
    default: return "boss";
  }
}

const char *why_name(ChallengeWhy w) {
  switch (w) {
    case ChallengeWhy::kGoal: return "goal";
    case ChallengeWhy::kBomb: return "bomb";
    case ChallengeWhy::kLifeLost: return "life-lost";
    case ChallengeWhy::kTime: return "time";
    case ChallengeWhy::kScoreShort: return "score-short";
    case ChallengeWhy::kGameOver: return "game-over";
    case ChallengeWhy::kBossGone: return "boss-gone";
    case ChallengeWhy::kShip: return "ship";
    case ChallengeWhy::kShot: return "shot";
    default: return "none";
  }
}

std::string challenge_canonical(const Challenge &c) { return canonical_body(c); }

std::string challenge_check(const Challenge &c) { return sha256_hex(canonical_body(c)).substr(0, 16); }

std::string challenge_text(const Challenge &c) {
  return "# A RoseGarden challenge. Open it from the Practice page, or drop it on the window.\n" + canonical_body(c) +
         "check = " + quote_text(challenge_check(c)) + "\n";
}

std::string challenge_file_name(const Challenge &c) {
  std::string base;
  size_t i = 0;
  const std::string shown = challenge_shown(c.name, 32);
  while (i < shown.size() && base.size() < 32) {
    const char32_t cp = next_code_point(shown, i);
    if ((cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9')) base += static_cast<char>(cp);
    else if (cp >= 'A' && cp <= 'Z') base += static_cast<char>(cp - 'A' + 'a');
    else if (!base.empty() && base.back() != '-') base += '-';
  }
  while (!base.empty() && base.back() == '-') base.pop_back();
  if (base.empty()) base = "challenge";
  return c.game + "-" + base + "-" + challenge_check(c).substr(0, 8) + kChallengeExt;
}

std::string ChallengeRefusal::words() const { return format(tr(why), {what}); }
std::string ChallengeRefusal::words_en() const { return format(tr_en(why), {what}); }

std::string challenge_shown(std::string_view text, size_t most) {
  std::string out;
  bool space = false;
  size_t count = 0;
  bool cut = false;
  for (size_t i = 0; i < text.size();) {
    const char32_t cp = next_code_point(text, i);
    // Control characters, line and paragraph breaks, and the marks that turn text's direction or hide it: a space.
    const bool control = cp < 0x20 || (cp >= 0x7F && cp <= 0x9F) || cp == 0x2028 || cp == 0x2029 ||
                         (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) ||
                         (cp >= 0x2066 && cp <= 0x2069) || cp == 0xFEFF || cp == 0xFFFD || cp == 0xFFFE || cp == 0xFFFF;
    if (control || cp == ' ' || cp == 0x3000) {
      space = !out.empty();
      continue;
    }
    if (space) {
      if (count + 1 >= most) {
        cut = true;
        break;
      }
      out += ' ';
      ++count;
      space = false;
    }
    if (count >= most) {
      cut = true;
      break;
    }
    out += utf8_of(cp);
    ++count;
  }
  if (cut) {
    // An ellipsis in place of the last character kept.
    size_t at = 0, last = 0;
    while (at < out.size()) {
      last = at;
      next_code_point(out, at);
    }
    out.resize(last);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    out += "…";
  }
  return out;
}

bool looks_like_challenge(std::string_view text) {
  if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
      static_cast<unsigned char>(text[2]) == 0xBF)
    text.remove_prefix(3);
  std::istringstream in{std::string(text.substr(0, std::min<size_t>(text.size(), 4096)))};
  for (std::string line; std::getline(in, line);) {
    const std::string t = trim(line);
    if (t.empty() || t[0] == '#') continue;
    const size_t eq = t.find('=');
    return eq != std::string::npos && trim(std::string_view(t).substr(0, eq)) == "challenge";
  }
  return false;
}

bool challenge_file_like(const std::filesystem::path &file) {
  std::string ext = path_to_utf8(file.extension());
  for (char &ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  if (ext == kChallengeExt) return true;
  std::error_code ec;
  if (!std::filesystem::is_regular_file(file, ec)) return false;
  std::ifstream in(file, std::ios::binary);
  std::string head(4096, '\0');
  in.read(head.data(), static_cast<std::streamsize>(head.size()));
  head.resize(static_cast<size_t>(std::max<std::streamsize>(0, in.gcount())));
  return looks_like_challenge(head);
}

std::optional<ChallengeRefusal> parse_challenge(std::string_view text, Challenge &out) {
  if (text.size() > kChallengeFileMost) return refuse(S::kChallengeBadTooBig);
  if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
      static_cast<unsigned char>(text[2]) == 0xBF)
    text.remove_prefix(3);
  if (!good_utf8(text)) return refuse(S::kChallengeBadText);
  std::map<std::string, Value> vals;
  std::map<std::string, int> line_of;
  bool first = true;
  int line_no = 0;
  for (size_t at = 0; at <= text.size();) {
    size_t end = text.find('\n', at);
    if (end == std::string_view::npos) end = text.size();
    std::string_view raw = text.substr(at, end - at);
    at = end + 1;
    ++line_no;
    if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
    const std::string line = trim(raw);
    if (line.empty() || line[0] == '#') {
      if (end == text.size()) break;
      continue;
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos)  // before the format's line: not a challenge at all
      return first ? refuse(S::kChallengeBadNotOne) : refuse(S::kChallengeBadLine, std::to_string(line_no));
    const std::string key = trim(std::string_view(line).substr(0, eq)), value = trim(std::string_view(line).substr(eq + 1));
    if (key.empty() || !std::all_of(key.begin(), key.end(), [](char c) { return (c >= 'a' && c <= 'z') || c == '_'; }))
      return first ? refuse(S::kChallengeBadNotOne) : refuse(S::kChallengeBadLine, std::to_string(line_no));
    Value v;
    const bool readable = read_value(value, v);
    if (first) {
      // The format first: a newer one may hold anything, so nothing else is read.
      if (key != "challenge") return refuse(S::kChallengeBadNotOne);
      if (!readable || v.kind != Value::kInt || v.i < 1) return refuse(S::kChallengeBadValue, "challenge");
      if (v.i > kChallengeFormat) return refuse(S::kChallengeBadNewer, std::to_string(v.i));
      first = false;
    }
    if (!known_key(key)) return refuse(S::kChallengeBadUnknown, key);
    if (vals.count(key)) return refuse(S::kChallengeBadTwice, key);
    if (!readable) return refuse(S::kChallengeBadLine, std::to_string(line_no));
    vals[key] = std::move(v);
    line_of[key] = line_no;
    if (end == text.size()) break;
  }
  if (first) return refuse(S::kChallengeBadNotOne);
  auto want = [&](const char *k, Value::Kind kind) -> std::optional<ChallengeRefusal> {
    const auto it = vals.find(k);
    if (it == vals.end()) return refuse(S::kChallengeBadMissing, k);
    if (it->second.kind != kind) return refuse(S::kChallengeBadValue, k);
    return std::nullopt;
  };
  for (const auto &[k, kind] : std::initializer_list<std::pair<const char *, Value::Kind>>{
           {"game", Value::kString}, {"name", Value::kString}, {"text", Value::kString}, {"stage", Value::kInt},
           {"boss", Value::kBool}, {"lives", Value::kInt}, {"rank", Value::kString}, {"goal", Value::kString},
           {"rules", Value::kList}, {"check", Value::kString}})
    if (auto r = want(k, kind)) return r;
  Challenge c;
  c.game = vals["game"].s;
  const PracticeGame *g = practice_game(c.game);
  if (!g || !game_by_id(c.game)) return refuse(S::kChallengeBadGame, c.game);
  // The values: those the game has, each within what it allows; one it has not is refused.
  for (const char *k : kKeys) {
    const bool here = vals.count(k) != 0;
    if (here && !game_has(*g, k)) return refuse(S::kChallengeBadNotInGame, k);
    if (!here && game_has(*g, k) && std::strcmp(k, "challenge") != 0) return refuse(S::kChallengeBadMissing, k);
  }
  c.name = vals["name"].s;
  c.text = vals["text"].s;
  auto number = [&](const char *k, int lo, int hi, int &to) -> std::optional<ChallengeRefusal> {
    const auto it = vals.find(k);
    if (it == vals.end()) return std::nullopt;
    if (it->second.kind != Value::kInt || it->second.i < lo || it->second.i > hi)
      return refuse(S::kChallengeBadValue, k);
    to = static_cast<int>(it->second.i);
    return std::nullopt;
  };
  auto optional_number = [&](const char *k, int hi, std::optional<int> &to) -> std::optional<ChallengeRefusal> {
    if (!vals.count(k)) return std::nullopt;
    int n = 0;
    if (auto r = number(k, 0, hi, n)) return r;
    to = n;
    return std::nullopt;
  };
  if (auto r = number("stage", 1, g->stages, c.start.stage)) return r;
  c.start.boss = vals["boss"].b;
  if (auto r = number("ship", 0, std::max(0, g->ships - 1), c.start.ship)) return r;
  if (auto r = number("custom", 0, std::max(0, g->customs - 1), c.start.custom)) return r;
  if (auto r = optional_number("lives", g->most_lives, c.start.lives)) return r;
  if (auto r = optional_number("bombs", g->most_bombs, c.start.bombs)) return r;
  if (auto r = optional_number("power", g->most_power, c.start.power)) return r;
  if (auto r = optional_number("options", g->most_options, c.start.options)) return r;
  if (auto r = optional_number("option_type", std::max(0, g->option_types - 1), c.start.option_type)) return r;
  if (auto r = optional_number("medal", g->most_medal, c.start.medal)) return r;
  if (auto r = optional_number("shield", g->most_shield, c.start.shield)) return r;
  {
    const std::string &h = vals["rank"].s;
    if (h.size() != 6 || !std::all_of(h.begin(), h.end(), [](char x) { return (x >= '0' && x <= '9') || (x >= 'A' && x <= 'F'); }))
      return refuse(S::kChallengeBadValue, "rank");
    c.start.rank = static_cast<uint32_t>(std::stoul(h, nullptr, 16));
  }
  {
    const std::string &goal = vals["goal"].s;
    if (goal == "boss") c.goal = ChallengeGoal::kBoss;
    else if (goal == "stage") c.goal = ChallengeGoal::kStage;
    else if (goal == "score") c.goal = ChallengeGoal::kScore;
    else return refuse(S::kChallengeBadGoal, goal);
  }
  std::set<std::string> seen;
  for (const std::string &rule : vals["rules"].list) {
    const size_t sp = rule.find(' ');
    const std::string head = rule.substr(0, sp);
    if (!seen.insert(head).second) return refuse(S::kChallengeBadTwice, rule);
    auto amount = [&](long long most, long long &to) {
      if (sp == std::string::npos) return false;
      Value v;
      if (!read_value(rule.substr(sp + 1), v) || v.kind != Value::kInt || v.i < 1 || v.i > most) return false;
      to = v.i;
      return true;
    };
    if (rule == "no-bombs") {
      c.no_bombs = true;
    } else if (rule == "no-miss") {
      c.no_miss = true;
    } else if (rule == "same-ship") {
      if (!offers_same_ship(*g)) return refuse(S::kChallengeBadRuleGame, rule);
      c.same_ship = true;
    } else if (rule == "same-shot") {
      if (!offers_same_shot(*g)) return refuse(S::kChallengeBadRuleGame, rule);
      c.same_shot = true;
    } else if (head == "score" && sp != std::string::npos) {
      long long n = 0;
      if (!amount(kChallengeScoreMost, n)) return refuse(S::kChallengeBadValue, rule);
      c.score = n;
    } else if (head == "time" && sp != std::string::npos) {
      long long n = 0;
      if (!amount(kChallengeSecondsMost, n)) return refuse(S::kChallengeBadValue, rule);
      c.seconds = static_cast<int>(n);
    } else {
      return refuse(S::kChallengeBadRule, rule);
    }
  }
  if (c.goal == ChallengeGoal::kScore && c.score <= 0) return refuse(S::kChallengeBadMissing, "score");
  const std::string &check = vals["check"].s;
  if (check.size() != 16 ||
      !std::all_of(check.begin(), check.end(), [](char x) { return (x >= '0' && x <= '9') || (x >= 'a' && x <= 'f'); }) ||
      check != challenge_check(c))
    return refuse(S::kChallengeBadCheck);
  out = std::move(c);
  return std::nullopt;
}

std::optional<ChallengeRefusal> load_challenge(const std::filesystem::path &file, Challenge &out) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(file, ec);
  if (ec) return refuse(S::kChallengeBadUnreadable);
  if (size > kChallengeFileMost) return refuse(S::kChallengeBadTooBig);
  std::ifstream in(file, std::ios::binary);
  if (!in) return refuse(S::kChallengeBadUnreadable);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return parse_challenge(text, out);
}

std::vector<ChallengeRule> challenge_rules(const Challenge &c) {
  std::vector<ChallengeRule> r = {ChallengeRule::kGoal};
  if (c.score > 0 && c.goal != ChallengeGoal::kScore) r.push_back(ChallengeRule::kScore);
  if (c.seconds > 0) r.push_back(ChallengeRule::kTime);
  if (c.no_bombs) r.push_back(ChallengeRule::kNoBombs);
  if (c.no_miss) r.push_back(ChallengeRule::kNoMiss);
  if (c.same_ship) r.push_back(ChallengeRule::kSameShip);
  if (c.same_shot) r.push_back(ChallengeRule::kSameShot);
  return r;
}

uint64_t challenge_frames(int seconds) { return static_cast<uint64_t>(static_cast<double>(seconds) * kRate); }

// --- The judge -----------------------------------------------------------------------------------------------------

void ChallengeJudge::begin(const Challenge &c, uint64_t start_frame) {
  c_ = c;
  g_ = practice_game(c.game);
  gm_ = gadget_memory(c.game);
  start_ = start_frame;
  played_ = 0;
  score_ = 0;
  bombs_ = misses_ = 0;
  boss_came_ = c.start.boss;
  v_ = ChallengeVerdict{};
}

long long ChallengeJudge::frames_left() const {
  if (c_.seconds <= 0) return -1;
  const long long limit = static_cast<long long>(challenge_frames(c_.seconds));
  return std::max(0LL, limit - static_cast<long long>(played_));
}

void ChallengeJudge::decide(ChallengeState s, ChallengeWhy w, const ibara::Machine &m, int value) {
  v_.state = s;
  v_.why = w;
  v_.frame = m.frame();
  v_.played = played_;
  v_.score = score_;
  v_.value = value;
}

void ChallengeJudge::after_frame(const ibara::Machine &m, const std::vector<Moment> &moments) {
  if (decided() || !g_ || m.frame() <= start_) return;
  played_ = m.frame() - start_;
  if (gm_ && gm_->player && gm_->score) score_ = ram32(m, gm_->player + gm_->score);
  auto goal_reached = [&] {
    if (c_.score > 0 && score_ < c_.score)
      decide(ChallengeState::kFailed, ChallengeWhy::kScoreShort, m);
    else
      decide(ChallengeState::kDone, ChallengeWhy::kGoal, m);
  };
  for (const Moment &mo : moments) {
    if (decided()) return;
    switch (mo.kind) {
      case MomentKind::kBomb:
        ++bombs_;
        if (c_.no_bombs) decide(ChallengeState::kFailed, ChallengeWhy::kBomb, m);
        break;
      case MomentKind::kLifeLost:
        ++misses_;
        if (c_.no_miss) decide(ChallengeState::kFailed, ChallengeWhy::kLifeLost, m);
        break;
      case MomentKind::kGameOver: decide(ChallengeState::kFailed, ChallengeWhy::kGameOver, m); break;
      case MomentKind::kBoss:
        if (static_cast<uint32_t>(mo.value) >= kBossScore) boss_came_ = true;
        break;
      case MomentKind::kBossBeaten:
        if (static_cast<uint32_t>(mo.value) >= kBossScore && c_.goal == ChallengeGoal::kBoss) goal_reached();
        break;
      case MomentKind::kBossGone:
        if (static_cast<uint32_t>(mo.value) >= kBossScore && c_.goal == ChallengeGoal::kBoss)
          decide(ChallengeState::kFailed, ChallengeWhy::kBossGone, m);
        break;
      case MomentKind::kStage:
        if (mo.value > c_.start.stage) {
          if (c_.goal == ChallengeGoal::kStage) goal_reached();
          else if (c_.goal == ChallengeGoal::kBoss) decide(ChallengeState::kFailed, ChallengeWhy::kBossGone, m);
        }
        break;
      case MomentKind::kCreditEnd:
        // GUESS: the last stage cleared ends the credit (its ending) with no game over before it.
        if (c_.goal == ChallengeGoal::kStage && c_.start.stage == g_->stages)
          goal_reached();
        else
          decide(ChallengeState::kFailed, ChallengeWhy::kGameOver, m);
        break;
      default: break;
    }
  }
  if (decided()) return;
  // The ship and the options' type, while the ship is in play (the game holds them for the whole credit).
  if ((c_.same_ship || c_.same_shot) && ram8(m, g_->player) == g_->state_on) {
    const PracticeValues v = practice_read(m, *g_);
    if (c_.same_ship && (v.ship != c_.start.ship || (g_->customs && v.custom != c_.start.custom))) {
      decide(ChallengeState::kFailed, ChallengeWhy::kShip, m, v.ship * 16 + std::max(0, v.custom));
      return;
    }
    if (c_.same_shot && v.options > 0 && v.option_type >= 0 && v.option_type != c_.start.option_type.value_or(0)) {
      decide(ChallengeState::kFailed, ChallengeWhy::kShot, m, v.option_type);
      return;
    }
  }
  if (c_.goal == ChallengeGoal::kScore && score_ >= c_.score) {
    decide(ChallengeState::kDone, ChallengeWhy::kGoal, m);
    return;
  }
  if (c_.seconds > 0 && played_ >= challenge_frames(c_.seconds)) decide(ChallengeState::kFailed, ChallengeWhy::kTime, m);
}

// --- The proof -----------------------------------------------------------------------------------------------------

std::filesystem::path proof_file(const std::filesystem::path &replay_file) {
  std::filesystem::path p = replay_file;
  p += ".challenge";
  return p;
}

namespace {

const char *state_name(ChallengeState s) {
  return s == ChallengeState::kDone ? "done" : s == ChallengeState::kFailed ? "failed" : "playing";
}

constexpr const char *kProofSplit = "\n[challenge]\n";

}  // namespace

std::string proof_text(const ChallengeProof &p) {
  std::ostringstream o;
  o << "# The proof of a RoseGarden challenge: the replay beside this file, played as the challenge below.\n"
    << "proof = 1\n"
    << "start_frame = " << p.start_frame << "\n"
    << "result = " << quote_text(state_name(p.verdict.state)) << "\n"
    << "why = " << quote_text(why_name(p.verdict.why)) << "\n"
    << "frame = " << p.verdict.frame << "\n"
    << "played = " << p.verdict.played << "\n"
    << "score = " << p.verdict.score << "\n"
    << "value = " << p.verdict.value << "\n"
    << "fingerprint = " << quote_text(p.fingerprint) << kProofSplit << challenge_text(p.challenge);
  return o.str();
}

std::string parse_proof(std::string_view text, ChallengeProof &out) {
  if (text.size() > kChallengeFileMost * 2) return "it is too big";
  if (!good_utf8(text)) return "it is not UTF-8 text";
  const size_t split = text.find(kProofSplit);
  if (split == std::string_view::npos) return "it holds no challenge";
  ChallengeProof p;
  if (auto r = parse_challenge(text.substr(split + std::strlen(kProofSplit)), p.challenge))
    return "its challenge is refused: " + r->words_en();
  std::map<std::string, Value> vals;
  std::istringstream in{std::string(text.substr(0, split))};
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::string t = trim(line);
    if (t.empty() || t[0] == '#') continue;
    const size_t eq = t.find('=');
    if (eq == std::string::npos) return "a line of it cannot be read";
    const std::string k = trim(std::string_view(t).substr(0, eq));
    Value v;
    if (!read_value(trim(std::string_view(t).substr(eq + 1)), v)) return "its " + k + " cannot be read";
    if (vals.count(k)) return "it gives its " + k + " twice";
    vals[k] = v;
  }
  auto num = [&](const char *k, long long &to) {
    const auto it = vals.find(k);
    if (it == vals.end() || it->second.kind != Value::kInt) return false;
    to = it->second.i;
    return true;
  };
  long long proof = 0, start = 0, frame = 0, played = 0, score = 0, value = 0;
  if (!num("proof", proof) || proof != 1) return "it is not a proof this version reads";
  if (!num("start_frame", start) || !num("frame", frame) || !num("played", played) || !num("score", score) ||
      !num("value", value))
    return "a number of it is missing";
  const auto res = vals.find("result"), why = vals.find("why"), fp = vals.find("fingerprint");
  if (res == vals.end() || why == vals.end() || fp == vals.end() || res->second.kind != Value::kString ||
      why->second.kind != Value::kString || fp->second.kind != Value::kString)
    return "its result is missing";
  if (vals.size() != 9) return "it holds entries this version does not know";
  p.start_frame = static_cast<uint64_t>(start);
  p.verdict.frame = static_cast<uint64_t>(frame);
  p.verdict.played = static_cast<uint64_t>(played);
  p.verdict.score = score;
  p.verdict.value = static_cast<int>(value);
  const std::string &r = res->second.s;
  if (r == "done") p.verdict.state = ChallengeState::kDone;
  else if (r == "failed") p.verdict.state = ChallengeState::kFailed;
  else return "its result is not done or failed";
  bool found = false;
  for (int w = 0; w <= static_cast<int>(ChallengeWhy::kShot); ++w)
    if (why->second.s == why_name(static_cast<ChallengeWhy>(w))) {
      p.verdict.why = static_cast<ChallengeWhy>(w);
      found = true;
    }
  if (!found) return "its reason is not one this version knows";
  p.fingerprint = fp->second.s;
  out = std::move(p);
  return "";
}

std::string save_proof(const std::filesystem::path &replay_file, const ChallengeProof &p) {
  const std::filesystem::path f = proof_file(replay_file);
  std::ofstream out(f, std::ios::binary | std::ios::trunc);
  out << proof_text(p);
  out.close();
  if (!out) return "the proof " + path_to_utf8(f.filename()) + " could not be written";
  return "";
}

std::string load_proof(const std::filesystem::path &replay_file, ChallengeProof &out) {
  const std::filesystem::path f = proof_file(replay_file);
  std::error_code ec;
  const auto size = std::filesystem::file_size(f, ec);
  if (ec) return "there is no proof beside the replay";
  if (size > kChallengeFileMost * 2) return "the proof is too big";
  std::ifstream in(f, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return parse_proof(text, out);
}

std::string start_differs(const ibara::Machine &m, const Challenge &c) {
  const PracticeGame *g = practice_game(c.game);
  if (!g) return "the game is not one practice knows";
  const PracticeValues v = practice_read(m, *g);
  const PracticeSetup &s = c.start;
  auto check = [&](const char *name, PracticeValue pv, const std::optional<int> &want, int got) -> std::string {
    if (!want || !g->has(pv) || got == *want) return "";
    return std::string(name) + " " + std::to_string(got) + ", not " + std::to_string(*want);
  };
  for (const std::string &e : {check("lives", PracticeValue::kLives, s.lives, v.lives),
                               check("bombs", PracticeValue::kBombs, s.bombs, v.bombs),
                               check("power", PracticeValue::kPower, s.power, v.power),
                               check("options", PracticeValue::kOptions, s.options, v.options),
                               check("medal", PracticeValue::kMedal, s.medal, v.medal),
                               check("shield", PracticeValue::kShield, s.shield, v.shield)})
    if (!e.empty()) return e;
  // Not the options' type: the options are items on the ship then, taken by the game's own pickup in the frames after
  // (practice.h), their slots not yet filled; the same-shot rule reads it while the ship plays.
  if (game_has(*g, "ship") && v.ship != s.ship) return "ship " + std::to_string(v.ship) + ", not " + std::to_string(s.ship);
  if (game_has(*g, "custom") && v.custom != s.custom)
    return "custom type " + std::to_string(v.custom) + ", not " + std::to_string(s.custom);
  const int counter = (g->counter_first + s.stage - 1) & 0xFF;
  if (v.stage_counter != counter)
    return "stage counter " + std::to_string(v.stage_counter) + ", not " + std::to_string(counter);
  // The rank as chosen, never easier than the ceiling the game holds (practice_set_values).
  const uint32_t ceiling = g->rank_ceiling ? ram32(m, g->rank_ceiling) : 0xFFFFFFu;
  const uint32_t want = std::min({s.rank.value_or(0xFFFFFF), ceiling, 0xFFFFFFu});
  if (v.rank != want) return "rank " + rank_hex(v.rank) + ", not " + rank_hex(want);
  return "";
}

PracticeBoard challenge_board(const ibara::Roms &roms, ibara::Machine::CpuTiming timing,
                              const std::function<void(ibara::Machine &)> &engine) {
  PracticeBoard b;
  b.roms = roms;
  b.clock = {2026, 12, 18, 6, 12, 0, 0};
  b.eeprom.reset();
  b.timing = timing;
  b.engine = engine;
  return b;
}

ProofCheck check_proof(const std::filesystem::path &replay_file, const ibara::Roms &roms,
                       const std::function<void(ibara::Machine &)> &engine, const std::function<bool(float)> &progress) {
  ProofCheck out;
  auto fail = [&](S why, const std::string &detail) {
    out.held = false;
    out.why = why;
    out.detail = detail;
    return out;
  };
  ChallengeProof p;
  if (std::string e = load_proof(replay_file, p); !e.empty()) return fail(S::kProofBadFile, e);
  Replay r;
  if (std::string e = read_checked_replay(replay_file, r); !e.empty()) return fail(S::kProofBadReplay, e);
  if (r.game != p.challenge.game) return fail(S::kProofBadReplay, "the replay is of " + r.game);
  if (replay_fingerprint(r) != p.fingerprint) return fail(S::kProofChanged, "the replay's fingerprint is not the proof's");
  if (p.start_frame == 0 || p.start_frame > r.frames || p.verdict.frame > r.frames || p.verdict.frame <= p.start_frame)
    return fail(S::kProofBadFile, "its frames do not fall in the replay");
  // The start's own writes (practice_start's values) are made as the player takes over: they fall on the first frame
  // after the start, before it runs. Any later is a write in play.
  for (const ReplayPoke &k : r.pokes)
    if (k.frame > p.start_frame + 1)
      return fail(S::kProofWrites, "the replay writes to the game's memory at frame " + std::to_string(k.frame) +
                                       ", after the start at " + std::to_string(p.start_frame));
  // The start as the program makes it for this challenge, on the challenge's own board: the replay has to be its
  // recording to the frame the player takes over at (the same board, the same writes) and its board's memory there
  // the same, so nothing was changed before the start (a score, the time without harm, the settings) that the start's
  // values do not show.
  uint64_t made_start = 0;
  uint32_t made_ram = 0;
  {
    const PracticeBoard board = challenge_board(roms, ibara::Machine::CpuTiming::cache, engine);
    PracticeCredit made;
    if (std::string e = practice_start(board, p.challenge.game, p.challenge.start, made); !e.empty() || !made.machine)
      return fail(S::kProofStartDiffers, "its start could not be made again: " + e);
    if (progress && !progress(0)) return fail(S::kProofStopped, "stopped");
    const Replay &mr = made.recording;
    const auto clock = [](const ibara::RtcTime &t) {
      return std::array<int, 7>{t.year, t.month, t.day, t.day_of_week, t.hour, t.minute, t.second};
    };
    if (clock(r.clock) != clock(mr.clock) || r.eeprom != mr.eeprom || r.cpu_timing != mr.cpu_timing)
      return fail(S::kProofStartDiffers, "the replay's board (its clock, EEPROM or CPU timing) is not the challenge's");
    if (made.start_frame != p.start_frame)
      return fail(S::kProofStartDiffers, "the start is taken over at frame " + std::to_string(made.start_frame) +
                                             ", the proof says " + std::to_string(p.start_frame));
    std::vector<const ReplayPoke *> early;
    for (const ReplayPoke &k : r.pokes)
      if (k.frame <= p.start_frame + 1) early.push_back(&k);
    bool same = early.size() == mr.pokes.size();
    for (size_t i = 0; same && i < early.size(); ++i)
      same = early[i]->frame == mr.pokes[i].frame && early[i]->address == mr.pokes[i].address &&
             early[i]->bytes == mr.pokes[i].bytes;
    if (!same)
      return fail(S::kProofStartDiffers, "its writes up to the start are not the ones the start makes (" +
                                             std::to_string(early.size()) + " of them, the start makes " +
                                             std::to_string(mr.pokes.size()) + ")");
    made_start = made.start_frame;
    made_ram = made.machine->ram_crc();
  }
  ibara::Machine m(roms, r.clock);
  m.set_cpu_timing(r.cpu_timing);
  if (engine) engine(m);
  m.set_eeprom(r.eeprom);
  ReplayPlayer player(r);
  MomentWatch watch;
  ChallengeJudge judge;
  std::vector<Moment> moments;
  while (m.frame() < r.frames) {
    player.apply(m);  // the next frame's inputs and writes
    if (m.frame() == p.start_frame) {
      // The board as the player takes it over (the start's writes made), as the program holds it at a start.
      if (std::string d = start_differs(m, p.challenge); !d.empty())
        return fail(S::kProofStartDiffers, "at its start the board holds " + d);
      if (m.frame() != made_start || m.ram_crc() != made_ram)
        return fail(S::kProofStartDiffers, "at its start the game's memory is not as the challenge's start leaves it");
      watch.reset(p.challenge.game);
      judge.begin(p.challenge, p.start_frame);
    }
    m.run_frame();
    if (m.frame() > p.start_frame) {
      moments.clear();
      watch.after_frame(m, moments);
      judge.after_frame(m, moments);
    }
    if (progress && m.frame() % 600 == 0 &&
        !progress(static_cast<float>(m.frame()) / static_cast<float>(std::max<uint64_t>(1, r.frames))))
      return fail(S::kProofStopped, "stopped");
  }
  out.verdict = judge.verdict();
  if (m.ram_crc() != r.end_ram || m.picture_crc() != r.end_picture)
    return fail(S::kProofEndDiffers, "the replay does not end as it says (its memory or picture differs)");
  if (!(judge.verdict() == p.verdict)) {
    const ChallengeVerdict &v = judge.verdict();
    return fail(S::kProofVerdictDiffers, std::string("played again it is ") + state_name(v.state) + " (" +
                                             why_name(v.why) + ") at frame " + std::to_string(v.frame) +
                                             ", the proof says " + state_name(p.verdict.state) + " (" +
                                             why_name(p.verdict.why) + ") at frame " + std::to_string(p.verdict.frame));
  }
  out.held = true;
  out.why = p.verdict.state == ChallengeState::kDone ? S::kProofHolds : S::kProofHoldsFailed;
  out.detail = std::string("played again from power-on: ") + state_name(p.verdict.state) + " (" +
               why_name(p.verdict.why) + ") at frame " + std::to_string(p.verdict.frame) + ", as the proof says";
  return out;
}

}  // namespace rg
