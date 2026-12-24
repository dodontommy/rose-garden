#include "replay_check.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include "ach_tracker.h"
#include "board.h"
#include "games.h"
#include "hud.h"
#include "machine_engine.h"
#include "romset.h"
#include "sha256.h"
#include "utf8.h"

namespace rg {
namespace {

using Result = ReplayVerdict::Result;

// Where each game keeps its operator settings in the EEPROM (16-bit words, as Machine::eeprom gives them), and the
// words the game writes there on a fresh chip: found by changing each setting of Test Mode in turn and saving
// (findings.md, "Each game's settings in the EEPROM").
struct SettingsWords {
  const char *game;
  size_t first, count;
  uint16_t factory[16];
};
constexpr SettingsWords kSettings[] = {
    // Words: 0 coin 1 and its credits, 1 starting coin, 2 the second chute's coin (GUESS: no row of a single chute's
    // page writes it; it is kept with them), 3 continue play and demo sound, 4 the two difficulties, 5 extend and
    // player counts, 6 chute type, 7 ranking save.
    {"ibara", 0, 8, {0x0101, 0x0101, 0x0101, 0x0a01, 0x0303, 0x0102, 0x0001, 0x0100}},
    // The same page with one difficulty.
    {"ibarablk", 0, 8, {0x0101, 0x0101, 0x0101, 0x0a01, 0x0303, 0x0102, 0x0001, 0x0100}},
    // The same page as Ibara's, a setting a nibble: coins, chute type and starting coin, the difficulties, continue
    // play and demo sound, extend and player counts, ranking save.
    {"pinkswts", 0, 3, {0x1111, 0x1433, 0x027a}},
};

const SettingsWords *settings_of(std::string_view game) {
  for (const SettingsWords &s : kSettings)
    if (game == s.game) return &s;
  return nullptr;
}

std::string hex8(uint32_t v) {
  char b[16];
  std::snprintf(b, sizeof b, "%08x", v);
  return b;
}

bool read_limited(const std::filesystem::path &p, std::string &out, size_t limit) {
  std::error_code ec;
  const uintmax_t size = std::filesystem::file_size(p, ec);
  if (ec || size > limit) return false;
  std::ifstream in(p, std::ios::binary);
  if (!in) return false;
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return out.size() <= limit;
}

}  // namespace

bool settings_words(std::string_view game, size_t &first, size_t &count, const uint16_t *&factory) {
  const SettingsWords *s = settings_of(game);
  if (!s) return false;
  first = s->first;
  count = s->count;
  factory = s->factory;
  return true;
}

bool factory_settings(std::string_view game, const Eeprom &e) {
  const SettingsWords *s = settings_of(game);
  if (!s) return false;
  if (std::all_of(e.begin(), e.end(), [](uint16_t w) { return w == 0xFFFF; })) return true;
  for (size_t i = 0; i < s->count; ++i)
    if (e[s->first + i] != s->factory[i]) return false;
  return true;
}

std::string replay_fingerprint(const Replay &r) {
  std::string c = "rose-garden replay fingerprint 1\n";
  char line[96];
  std::snprintf(line, sizeof line, "game %s\nclock %04d-%02d-%02dT%02d:%02d:%02d %d\n", r.game.c_str(), r.clock.year,
                r.clock.month, r.clock.day, r.clock.hour, r.clock.minute, r.clock.second, r.clock.day_of_week);
  c += line;
  c += r.cpu_timing == ibara::Machine::CpuTiming::cache ? "timing cache\n" : "timing interpreter\n";
  c += "eeprom ";
  for (const uint16_t w : r.eeprom) {
    std::snprintf(line, sizeof line, "%04x", w);
    c += line;
  }
  c += "\nframes " + std::to_string(r.frames) + "\n";
  for (const ReplayPoke &p : r.pokes) {
    c += "poke " + std::to_string(p.frame) + " " + hex8(p.address) + " ";
    for (const uint8_t b : p.bytes) {
      std::snprintf(line, sizeof line, "%02x", b);
      c += line;
    }
    c += "\n";
  }
  for (const ReplayInput &in : r.events())
    c += "press " + std::to_string(in.frame) + " " + std::to_string(static_cast<int>(in.button)) + " " +
         std::to_string(in.hold) + "\n";
  c += "end " + hex8(r.end_ram) + " " + hex8(r.end_picture) + " " + std::to_string(r.score) + "\n";
  return sha256_hex(c);
}

std::string verdict_json(const ReplayVerdict &v) {
  switch (v.result) {
    case Result::kOk:
      return "{\"result\":\"ok\",\"score\":" + std::to_string(v.score) + ",\"stage\":" + std::to_string(v.stage) +
             ",\"continues\":" + std::to_string(v.continues) + ",\"frames\":" + std::to_string(v.frames) +
             ",\"ranked\":" + (v.ranked ? "true" : "false") + ",\"fingerprint\":\"" + v.fingerprint + "\"}";
    case Result::kDiffers: return "{\"result\":\"differs\"}";
    case Result::kNotAReplay: return "{\"result\":\"not_a_replay\"}";
    case Result::kCannotJudge: return {};
  }
  return {};
}

std::string read_checked_replay(const std::filesystem::path &file, Replay &out) {
  std::string text;
  // A replay's text at its longest, or the board's packed form of one (which is shorter).
  if (!read_limited(file, text, kBoardMaxText)) return "it cannot be read, or is longer than 4 MiB";
  std::string why = strict_replay(text, out);
  if (why.empty()) return {};
  // The board's packed form: base64 alone, perhaps with a line end.
  std::string packed = text;
  while (!packed.empty() && (packed.back() == '\n' || packed.back() == '\r' || packed.back() == ' '))
    packed.pop_back();
  std::string unpacked;
  if (board_unpack(packed, unpacked) == BoardProblem::kNone) {
    if (std::string w = strict_replay(unpacked, out); w.empty()) return {};
    else return w;
  }
  return why;
}

ReplayVerdict judge_replay(const Replay &r, const ibara::Roms &roms) {
  ReplayVerdict v;
  v.fingerprint = replay_fingerprint(r);
  v.frames = r.frames;
  ibara::Machine m(roms, r.clock);
  m.set_cpu_timing(r.cpu_timing);
  ibara::recomp::use_recompiler(m);  // either engine plays it alike
  m.set_eeprom(r.eeprom);
  ReplayPlayer player(r);
  AchTracker tracker;
  tracker.reset(r.game);
  std::vector<AchHappening> happened;
  int stage = 0, last_counter = 0;
  while (m.frame() < player.frames()) {
    player.apply(m);
    m.run_frame();
    happened.clear();
    tracker.after_frame(m, happened);
    const AchTracker::Reading &now = tracker.now();
    // A credit begins as the counter goes from the ship select to the first stage (as the tracker counts it).
    if (last_counter < 2 && now.counter == 2) stage = 1;
    if (now.in_credit()) stage = std::max(stage, now.counter - 1);
    last_counter = now.counter;
    v.p1_played = v.p1_played || now.playing();
    v.p2_played = v.p2_played || now.p2_playing();
  }
  v.end_ram = m.ram_crc();
  v.end_picture = m.picture_crc();
  const HudText hud = find_hud(m.work_ram());
  v.score = hud.found ? hud.score1 : -1;
  v.stage = stage;
  v.continues = stage ? tracker.continues() : 0;
  v.factory = factory_settings(r.game, r.eeprom);
  if (v.end_ram != r.end_ram || v.end_picture != r.end_picture) {
    v.result = Result::kDiffers;
    v.why = "the run ends with work RAM " + hex8(v.end_ram) + " and picture " + hex8(v.end_picture) +
            ", the file says " + hex8(r.end_ram) + " and " + hex8(r.end_picture);
    return v;
  }
  if (v.score != r.score) {
    v.result = Result::kDiffers;
    v.why = "the game shows the score " + std::to_string(v.score) + ", the file says " + std::to_string(r.score);
    return v;
  }
  // Test Mode inside the run can change and save any setting before the credit (or put them back after it): a run
  // that presses Test is never ranked, whatever EEPROM it began or ended with.
  v.test_pressed = std::any_of(r.inputs.begin(), r.inputs.end(),
                               [](const ReplayInput &in) { return in.button == ibara::Button::test; });
  v.ranked = !r.casual && r.practice.empty() && r.pokes.empty() && v.p1_played && !v.p2_played && v.factory &&
             !v.test_pressed;
  v.result = Result::kOk;
  return v;
}

ReplayVerdict check_replay(const std::filesystem::path &set, const std::filesystem::path &file) {
  ReplayVerdict v;
  Replay r;
  if (std::string why = read_checked_replay(file, r); !why.empty()) {
    v.result = Result::kNotAReplay;
    v.why = why;
    return v;
  }
  const GameDesc *g = game_by_id(r.game);
  const ibara::Game *machine_game = g ? ibara::find_game(g->mame_set) : nullptr;
  if (!g || !machine_game) {
    v.result = Result::kNotAReplay;
    v.why = "it is of no game this program plays";
    return v;
  }
  RomSetResult set_read = read_rom_set(set, g);
  if (!set_read.problems.empty()) {
    v.result = Result::kCannotJudge;
    v.why = "the ROM set cannot be used for " + std::string(g->title_en) + ":\n" + describe(set_read.problems);
    return v;
  }
  std::unique_ptr<ibara::Roms> roms;
  try {
    roms = std::make_unique<ibara::Roms>(ibara::Roms::from_files(
        std::move(set_read.files.data[0]), std::move(set_read.files.data[1]), std::move(set_read.files.data[2]),
        set_read.files.data[3], *machine_game));
  } catch (const ibara::RomError &e) {
    v.result = Result::kCannotJudge;
    v.why = std::string("the ROM set cannot be used: ") + e.what();
    return v;
  }
  return judge_replay(r, *roms);
}

int check_replay_main(int argc, char **argv) {
  bool asked = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    asked = asked || a == "--check-replay" || a.rfind("--check-replay=", 0) == 0;
  }
  if (!asked) return -1;
#ifdef _WIN32
  // A Windows program with no console: what it prints goes where it was started from, a pipe or a file as given, or
  // the console it was typed in.
  if (GetStdHandle(STD_OUTPUT_HANDLE) == nullptr || GetStdHandle(STD_OUTPUT_HANDLE) == INVALID_HANDLE_VALUE) {
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
      FILE *f = nullptr;
      freopen_s(&f, "CONOUT$", "w", stdout);
      freopen_s(&f, "CONOUT$", "w", stderr);
    }
  }
#endif
  constexpr const char *kUsage = "usage: RoseGarden --game ZIP --check-replay FILE";
  std::string set, file;
  for (int i = 1; i < argc; ++i) {
    std::string name = argv[i], value;
    bool has_value = false;
    if (const size_t eq = name.find('='); name.rfind("--", 0) == 0 && eq != std::string::npos) {
      value = name.substr(eq + 1);
      name.resize(eq);
      has_value = true;
    }
    if (name != "--game" && name != "--check-replay") {
      std::fprintf(stderr, "RoseGarden: the check takes --game and --check-replay alone, not `%s`; %s\n", name.c_str(),
                   kUsage);
      return 2;
    }
    if (!has_value) {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "RoseGarden: option %s needs a value; %s\n", name.c_str(), kUsage);
        return 2;
      }
      value = argv[++i];
    }
    std::string &to = name == "--game" ? set : file;
    if (!to.empty() || value.empty()) {
      std::fprintf(stderr, "RoseGarden: option %s given twice or empty; %s\n", name.c_str(), kUsage);
      return 2;
    }
    to = value;
  }
  if (set.empty() || file.empty()) {
    std::fprintf(stderr, "RoseGarden: the check needs both --game and --check-replay; %s\n", kUsage);
    return 2;
  }
  const ReplayVerdict v = check_replay(path_from_utf8(set), path_from_utf8(file));
  if (v.result == Result::kCannotJudge) {
    std::fprintf(stderr, "RoseGarden: cannot judge the replay: %s\n", v.why.c_str());
    return 2;
  }
  if (!v.why.empty()) std::fprintf(stderr, "RoseGarden: %s\n", v.why.c_str());
  std::printf("%s\n", verdict_json(v).c_str());
  std::fflush(stdout);
  return 0;
}

}  // namespace rg
