// The drop order's panel (gadgets_play.cpp, draw_items) against every item that comes into the air, each game from a
// factory-fresh EEPROM, in four groups of the self-test (app/selftest-groups.txt), each a start or two of its own:
//   46. next-drop-ibara     Ibara: a credit with the achievements' presses, continued, to stage 1's boss and through it.
//   48. next-drop-blk       Black Label, the same, where ROSEGARDEN_SELFTEST_ROMS holds its set.
//   49. next-drop-pink      Pink Sweets, the same; the hits for a 1UP are set in the game's memory
//                           (Machine::poke_work_ram) a little after the coin and again after each 1UP, up to three times,
//                           so that its rule is shown and met.
//   47. next-drop-replays   Each game's owner's replay, where one is found and its set is at hand: the newest
//                           `<game id>-*.toml` in a folder `_owner-replays` named by ROSEGARDEN_OWNER_REPLAYS, or found
//                           in the working folder or one above it; else that game is skipped with a note.
// In each credit, once the boss has been fought 900 of the game's frames, its health is set to 2 (as pink-gadgets
// does), so that the credit goes through it in the group's time.
// After each board frame this file reads the game's own memory with its own addresses (findings.md, "What takes from the
// drop order"): the items in the air, the order's place (the byte at the place + the index byte's value), the kills
// counted. Each item that comes into the air in a frame where the place moved on is one the panel claims: the panel
// showed it the frame before. Pink Sweets' 1UP, with the hits there, is one it claims too: the panel said 1UP for the
// upper half the frame before. Each other item (a bonus, a ground target's, a ship's items lost on a hit...) leaves the
// panel's order as it was. In every frame of play the panel's place and kill count are the game's. In the credits,
// pictures of the panel as it was the frame before such a drop, over the board the frame after.
#include <algorithm>
#include <map>

#include "app.h"
#include "ink_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using namespace selftest;

constexpr uint64_t kCoinAfter = 10;       // the coin, frames after Play
constexpr uint64_t kGiveUp = 16000;       // frames after the coin: stage 1's boss is beaten well before
constexpr uint64_t kFightFor = 900;       // the boss's own frames before its health is set to 2
constexpr uint64_t kFightGiveUp = 3000;   // board frames from the boss's coming to giving up on its end
constexpr uint64_t kAfterBoss = 120;      // board frames played on after it
constexpr uint64_t kShotsFrom = 300;      // frames of play before a picture is taken
constexpr uint64_t kPinkPokeAt = 700;     // frames after the coin: the hits for a 1UP set
constexpr uint64_t kPinkPokeAgain = 600;  // frames after the last were set, once their 1UP has come: set again
constexpr int kPinkPokes = 3;
// Fast-forwarded: board frames to each drawing (every frame is read). The replays take no pictures.
constexpr int kFramesPerLoop = 24, kReplayFramesPerLoop = 60;
constexpr int kOneUp = 6;
constexpr uint32_t kBossScore = 100000;  // stage 1's boss, in all three games (findings.md)
// Pink Sweets: the ship's state (0xCE in play), the hits toward a 1UP and what is taken from them.
constexpr uint32_t kPinkShip = 0x0C49C5DC, kPinkHits = 0x0C4A3AB6, kPinkHitsLess = 0x0C3AE102;

// This file's own look at each game's items and order (findings.md).
struct Eyes {
  const char *game, *step;
  int phase;                                      // the credit's start
  const char *art;                                // the folder whose art it copies ("": the first start's)
  uint32_t pool, slots, size, mask, live, kinds;  // in the air: flags & mask == live, kind < kinds
  uint32_t up;                                    // the item's place up (16.16); across is the long after it
  uint32_t place, index, kills;                   // bytes: the order's place and the kills counted, at + the index byte
  bool pink;
};
constexpr Eyes kEyes[] = {
    {"ibara", "next-drop-ibara", kDropIbaraSelftestPhase, "", 0x0C38C064, 0x140, 0x54, 0xF0000000, 0xD0000000, 8, 0x28,
     0x0C275DC8, 0x0C21CA15, 0x0C27DFF4, false},
    {"ibarablk", "next-drop-blk", kDropBlkSelftestPhase, "selftest-blk", 0x0C3BC7CC, 0x140, 0x60, 0xF0000000,
     0xD0000000, 8, 0x28, 0x0C28F608, 0x0C22E015, 0x0C297A38, false},
    {"pinkswts", "next-drop-pink", kDropPinkSelftestPhase, "selftest-pink", 0x0C5B68EC, 0x160, 0x6C, 0xC0800000,
     0xC0800000, 5, 0x2C, 0x0C4240A4, 0x0C3AE11C, 0x0C453AAC, true},
};
// Pink Sweets' kinds as the gadgets number them.
constexpr int kPinkKinds[5] = {0, 1, 3, kOneUp, 7};

bool credit_phase(int phase) {
  return phase == kDropIbaraSelftestPhase || phase == kDropBlkSelftestPhase || phase == kDropPinkSelftestPhase;
}

struct Mem {
  const std::vector<uint8_t> &ram;
  explicit Mem(const ibara::Machine &m) : ram(m.work_ram()) {}
  uint32_t u8(uint32_t a) const { return ram[a - ibara::Machine::kWorkRamBase]; }
  uint32_t u16(uint32_t a) const { return u8(a) << 8 | u8(a + 1); }
  uint32_t u32(uint32_t a) const { return u16(a) << 16 | u16(a + 2); }
};

struct Slot {
  int kind = -1;  // in the gadgets' numbers, -1 when not in the air
  int up = 0, across = 0;
};

// What one part (a credit, a replay) found.
struct Part {
  bool ran = false;
  std::string what;
  int frames = 0;  // frames of play compared
  int claimed = 0, claimed_wrong = 0, at_once = 0, ups = 0;
  int others = 0, others_wrong = 0;
  int follow_wrong = 0, kills_wrong = 0;
  std::map<std::string, int> claimed_kinds, other_kinds;
  std::string first_wrong;
  uint64_t boss_at = 0, boss_gone = 0;
  bool boss_beaten = false;
  int pokes = 0;
  bool exact = true;  // a replay's end as it was recorded
  void wrong(uint64_t frame, const std::string &s) {
    if (first_wrong.empty()) first_wrong = "frame " + std::to_string(frame) + ": " + s;
  }
  bool clean() const { return !claimed_wrong && !others_wrong && !follow_wrong && !kills_wrong; }
  std::string said() const {
    if (!ran) return what + " did NOT run";
    auto list = [](const std::map<std::string, int> &m) {
      std::string s;
      for (const auto &[k, n] : m) s += (s.empty() ? "" : " ") + std::to_string(n) + " " + k;
      return s.empty() ? std::string("none") : s;
    };
    return what + ": " + std::to_string(claimed + others) + " items came into the air in " + std::to_string(frames) +
           " frames of play; " + std::to_string(claimed - claimed_wrong) + " of " + std::to_string(claimed) +
           " the panel claims shown the frame before (" + list(claimed_kinds) +
           (ups ? ", " + std::to_string(ups) + " of them 1UPs from the upper half" : "") + ")" +
           (at_once ? ", " + std::to_string(at_once) + " more taken in the frame they came" : "") + "; " +
           std::to_string(others - others_wrong) + " of " + std::to_string(others) +
           " from elsewhere left the panel as it was (" + list(other_kinds) + "); the panel's place " +
           (follow_wrong ? "NOT the game's in " + std::to_string(follow_wrong) + " frames" : "the game's in every frame") +
           ", its kill count " +
           (kills_wrong ? "NOT the game's in " + std::to_string(kills_wrong) + " frames" : "the game's in every frame") +
           (first_wrong.empty() ? "" : " (first WRONG, " + first_wrong + ")");
  }
};

// The panel as it was the frame before a drop, pictured in the next loop.
struct Shot {
  bool want = true, pending = false, taken = false;
  PlayReading before;
  std::string came, note;
  bool ok = true;
};

struct Probe {
  int phase = 0;  // the start watched
  const Eyes *eyes = nullptr;
  Part part;
  // A credit's start.
  bool driving = false, played = false, done = false;
  uint64_t play_from = 0, in_play = 0;
  bool boss_poked = false;
  uint64_t next_poke = 0;
  Shot carrier, other, extend;
  // The owner's replay's start.
  std::filesystem::path replay;
  // The frame before.
  bool have_prev = false;
  uint64_t prev_frame = 0;
  PlayReading prev;
  std::vector<Slot> slots;
  int place = -1;
};
Probe g;

std::vector<Slot> read_slots(const Mem &ram, const Eyes &e) {
  std::vector<Slot> out(e.slots);
  for (uint32_t i = 0; i < e.slots; ++i) {
    const uint32_t a = e.pool + i * e.size;
    const uint32_t kind = ram.u32(a + 4);
    if ((ram.u32(a) & e.mask) != e.live || kind >= e.kinds) continue;
    out[i].kind = e.pink ? kPinkKinds[kind] : static_cast<int>(kind);
    out[i].up = static_cast<int32_t>(ram.u32(a + e.up)) >> 16;
    out[i].across = static_cast<int32_t>(ram.u32(a + e.up + 4)) >> 16;
  }
  return out;
}

// The panel's order without Pink Sweets' 1UP before it.
std::vector<uint8_t> order_part(const PlayReading &p) {
  if (p.extend_next && !p.next_codes.empty()) return {p.next_codes.begin() + 1, p.next_codes.end()};
  return p.next_codes;
}

// Where the owner's replays are: ROSEGARDEN_OWNER_REPLAYS, else a folder `_owner-replays` here or above.
std::filesystem::path owner_folder() {
  std::error_code ec;
  if (const char *d = SDL_getenv("ROSEGARDEN_OWNER_REPLAYS"); d && *d) return path_from_utf8(d);
  for (std::filesystem::path at = std::filesystem::current_path(ec); !at.empty(); at = at.parent_path()) {
    const std::filesystem::path f = at / "_owner-replays";
    if (std::filesystem::is_directory(f, ec)) return f;
    if (at == at.parent_path()) break;
  }
  return {};
}

std::filesystem::path owner_replay(const std::string &game, std::string &why) {
  const std::filesystem::path dir = owner_folder();
  if (dir.empty()) {
    why = "skipped: no _owner-replays folder in the working folder or above it, and ROSEGARDEN_OWNER_REPLAYS is not set";
    return {};
  }
  std::error_code ec;
  std::vector<std::filesystem::path> found;
  for (const auto &f : std::filesystem::directory_iterator(dir, ec)) {
    const std::string name = path_to_utf8(f.path().filename());
    if (name.rfind(game + "-", 0) == 0 && f.path().extension() == ".toml") found.push_back(f.path());
  }
  if (found.empty()) {
    why = "skipped: the owner's replays have none of this game";
    return {};
  }
  std::sort(found.begin(), found.end());
  return found.back();
}

// The start's options for game `e`, its set found; else why not.
bool options_for(const Eyes &e, const Options &options, Options &o, std::string &why) {
  std::error_code ec;
  o = options;
  if (!e.pink && std::string(e.game) == "ibara") return true;
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  const std::filesystem::path zip =
      roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(e.game)->mame_set) + ".zip") : std::filesystem::path();
  if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
    why = zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                      : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms;
    return false;
  }
  o.game.reset();
  o.play = e.game;
  o.roms = {{e.game, zip}};
  return true;
}

// A data folder of its own, the guide done, with the art of the group before it.
std::filesystem::path fresh_data(const Options &options, const std::filesystem::path &first, const Eyes &e, const std::string &name) {
  std::error_code ec;
  const std::filesystem::path d = options.data / name;
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(game_dir(d, e.game) / "cache", ec);
  const std::filesystem::path art = game_dir(*e.art ? options.data / e.art : first, e.game) / "cache";
  if (std::filesystem::is_directory(art, ec))
    for (const auto &f : std::filesystem::directory_iterator(art, ec))
      std::filesystem::copy_file(f.path(), game_dir(d, e.game) / "cache" / f.path().filename(), ec);
  Settings set;
  set.first_run_done = true;
  save_settings(d, set);
  return d;
}

void run_start(SelftestLog &log, const Options &o, int phase, const std::filesystem::path &data) {
  Options run = o;
  run.selftest_phase = phase;
  run.log = &log;
  run.data = data;
  App app(std::move(run));
  app.run();
}

}  // namespace

void drop_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase) {
  if (phase != kDropReplaySelftestPhase) {
    // A game's credit.
    const Eyes *pe = nullptr;
    for (const Eyes &e : kEyes)
      if (e.phase == phase) pe = &e;
    if (!pe) return;
    const Eyes &e = *pe;
    Options o;
    std::string why;
    if (!options_for(e, options, o, why)) {
      log.steps.push_back({e.step, true, "", why});
      return;
    }
    g = Probe{};
    g.phase = phase;
    g.eyes = &e;
    g.part.what = "a credit with the achievements' presses, continued, to stage 1's boss";
    run_start(log, o, phase, fresh_data(options, first, e, std::string("selftest-drop-") + e.game));
    const Part &c = g.part;
    const bool claims = c.claimed >= 3 && c.at_once * 4 <= c.claimed && (!e.pink || c.ups >= 1);
    std::string missing, shot;
    for (Shot *s : {&g.carrier, &g.other, &g.extend}) {
      if (s == &g.extend && !e.pink) continue;
      if (!s->taken)
        missing += std::string(s == &g.carrier ? "NO picture before a drop from the order"
                                               : s == &g.other ? "NO picture before a drop from elsewhere"
                                                               : "NO picture of the 1UP shown") + "; ";
      if (shot.empty() && s->taken) shot = std::string("next-drop-") + e.game + (s == &g.carrier ? "-order.png" : s == &g.other ? "-other.png" : "-1up.png");
    }
    const bool shots_ok = g.carrier.ok && g.other.ok && g.extend.ok && missing.empty();
    const bool ok = c.ran && c.clean() && c.boss_at && c.boss_gone && claims && c.others >= 1 && shots_ok;
    std::string boss = c.boss_at ? "; stage 1's boss came at frame " + std::to_string(c.boss_at) +
                                       (c.boss_gone ? std::string(c.boss_beaten ? " and was beaten at " : " and went at ") + std::to_string(c.boss_gone)
                                                    : std::string(", its end NOT seen"))
                                 : "; stage 1's boss NOT reached";
    log.steps.push_back({e.step, ok, shot,
                         c.said() + boss + (e.pink ? "; the hits for a 1UP set " + std::to_string(c.pokes) + " times" + (c.ups ? "" : ", NO 1UP came") : "") +
                             (claims ? "" : "; too few drops the panel claims") + ". Pictures: " + g.carrier.note + g.other.note + g.extend.note + missing});
    g = Probe{};
    return;
  }

  // The owner's replays, each game's.
  bool ok = true, any = false;
  std::string note;
  for (const Eyes &e : kEyes) {
    note += (note.empty() ? "" : " || ") + upper(e.game) + ": ";
    Options o;
    std::string why;
    if (!options_for(e, options, o, why)) {
      note += why;
      continue;
    }
    const std::filesystem::path replay = owner_replay(e.game, why);
    if (replay.empty()) {
      note += "the owner's replay " + why;
      continue;
    }
    any = true;
    g = Probe{};
    g.phase = kDropReplaySelftestPhase;
    g.eyes = &e;
    g.replay = replay;
    g.part.what = "the owner's replay " + path_to_utf8(replay.filename());
    run_start(log, o, kDropReplaySelftestPhase, fresh_data(options, first, e, std::string("selftest-drop-replay-") + e.game));
    const Part &r = g.part;
    ok = ok && r.ran && r.clean() && r.exact && r.claimed + r.others > 0;
    note += r.said() + (r.ran && !r.exact ? " (the replay did NOT end as it was recorded)" : "");
    g = Probe{};
  }
  log.steps.push_back({"next-drop-replays", ok, "", (any ? "" : "no owner's replay played: ") + note});
}

// Before each board frame of a credit's start: the achievements' presses from the coin, and a coin and Start every 180
// frames once the credit is over, to go on.
void App::drop_inputs() {
  if (!credit_phase(opt_.selftest_phase) || g.phase != opt_.selftest_phase || !machine_ || !g.driving || mode_ != Mode::kGame || player_)
    return;
  if (g.play_from == 0) g.play_from = std::max<uint64_t>(machine_->frame(), game_->coin_ready_frame);
  const uint64_t f = machine_->frame() + 1, coin = g.play_from + kCoinAfter;
  using B = ibara::Button;
  constexpr B kUsed[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right};
  const bool go_on = g.played && gadgets_.play().out;
  for (const B b : kUsed) {
    bool down = f >= coin && ach_play_held(b, f - coin);
    if (go_on && b == B::coin1) down = down || (f % 180 >= 51 && f % 180 < 55);
    if (go_on && b == B::start1) down = down || (f % 180 >= 57 && f % 180 < 59);
    input_.press(b, down);
  }
}

// After each board frame, once the gadgets have read it: in a credit's start or an owner's replay's. It changes nothing
// but, in a credit, the values the header says it sets.
void App::drop_after_frame() {
  if (!machine_ || mode_ != Mode::kGame || !opt_.selftest || !g.eyes || g.phase != opt_.selftest_phase) return;
  const bool replay = opt_.selftest_phase == kDropReplaySelftestPhase;
  if (replay ? !player_ : (!g.driving || player_ || g.play_from == 0)) return;  // the credit or the replay alone
  const Eyes &e = *g.eyes;
  Part &part = g.part;
  part.ran = true;
  const uint64_t frame = machine_->frame();
  const Mem ram(*machine_);
  const PlayReading &now = gadgets_.play();
  g.played = g.played || now.in_play;
  const uint32_t index = ram.u8(e.index);
  const int place = static_cast<int>(ram.u8(e.place + index));
  std::vector<Slot> slots = read_slots(ram, e);
  const bool next = g.have_prev && frame == g.prev_frame + 1;
  const bool shots = !replay && g.in_play >= kShotsFrom;
  auto want_shot = [&](Shot &s, const PlayReading &before, const std::string &came) {
    if (!shots || !s.want || s.pending) return;
    s.pending = true;
    s.before = before;
    s.came = came;
    st_->stop_loop = true;  // the picture in the next loop, over the board as it is now
  };
  if (next && now.in_play && g.prev.in_play) {
    const PlayReading &p = g.prev;
    ++part.frames;
    ++g.in_play;
    // The panel's place and kills are the game's, in this very frame.
    if (now.drop_place != place) {
      ++part.follow_wrong;
      part.wrong(frame, "the panel at place " + std::to_string(now.drop_place) + ", the game at " + std::to_string(place));
    }
    if (now.kills_every > 0 && now.kills != std::min<int>(static_cast<int>(ram.u8(e.kills + index)), now.kills_every - 1)) {
      ++part.kills_wrong;
      part.wrong(frame, "the panel's kills " + std::to_string(now.kills) + ", the game's " + std::to_string(ram.u8(e.kills + index)));
    }
    // What came into the air: a slot in the air now that was not, or held another kind, or another place far off.
    std::vector<size_t> came;
    for (size_t i = 0; i < slots.size() && i < g.slots.size(); ++i) {
      const Slot &a = g.slots[i], &b = slots[i];
      if (b.kind < 0) continue;
      if (a.kind != b.kind || std::abs(a.up - b.up) > 12 || std::abs(a.across - b.across) > 12) came.push_back(i);
    }
    auto name = [](int k) { return std::string(gadget_item_name(k)); };
    if (place != g.place) {
      // The order moved on: one item of what the panel showed next came (Pink Sweets: never the 1UP, which leaves the
      // order where it was).
      const bool extend = p.extend_next && p.next_codes.size() > 1;
      const int want = p.next_codes.empty() ? -2 : gadget_drop(p.next_codes[extend ? 1 : 0], p.medal_step).kind;
      bool found = false;
      std::string seen;
      for (const size_t i : came) {
        found = found || slots[i].kind == want;
        seen += " " + name(slots[i].kind);
      }
      if (came.empty()) {
        ++part.at_once;
      } else {
        ++part.claimed;
        ++part.claimed_kinds[name(want)];
        if (!found) {
          ++part.claimed_wrong;
          part.wrong(frame, "the order moved on, the panel showed " + name(want) + " next, came" + seen);
        } else {
          want_shot(g.carrier, p, name(want));
        }
      }
      // Any other item in this frame is from elsewhere.
      bool skipped_one = false;
      for (const size_t i : came) {
        if (!skipped_one && slots[i].kind == want) {
          skipped_one = true;
          continue;
        }
        ++part.others;
        ++part.other_kinds[name(slots[i].kind)];
      }
    } else {
      for (const size_t i : came) {
        const int k = slots[i].kind;
        if (k == kOneUp && p.extend_next) {
          // Pink Sweets' 1UP: what the panel showed for the upper half.
          ++part.claimed;
          ++part.ups;
          ++part.claimed_kinds[name(k)];
          if (slots[i].up < 0xA0 - 4) {
            ++part.claimed_wrong;
            part.wrong(frame, "a 1UP came " + std::to_string(slots[i].up) + " up, not in the upper half");
          }
          continue;
        }
        ++part.others;
        ++part.other_kinds[name(k)];
        if (order_part(now) != order_part(p) || now.drop_place != p.drop_place) {
          ++part.others_wrong;
          part.wrong(frame, "a " + name(k) + " from elsewhere, and the panel's order changed");
        } else if (!p.next_codes.empty() && !p.extend_next) {
          want_shot(g.other, p, name(k));
        }
      }
    }
    if (e.pink && now.extend_next && !p.extend_next) want_shot(g.extend, now, "");
  }
  g.slots = std::move(slots);
  g.place = place;
  g.prev = now;
  g.prev_frame = frame;
  g.have_prev = true;
  if (replay) return;

  // The credit: the hits for Pink Sweets' 1UP set, the boss sped on, the end.
  if (e.pink && part.pokes < kPinkPokes && now.in_play && !now.extend_next && ram.u8(kPinkShip) == 0xCE) {
    if (g.next_poke == 0) g.next_poke = g.play_from + kCoinAfter + kPinkPokeAt;
    if (frame >= g.next_poke) {
      const uint32_t hits = ram.u16(kPinkHitsLess) + kExtendHits + 100;
      machine_->poke_work_ram(kPinkHits, static_cast<uint8_t>(hits >> 8));
      machine_->poke_work_ram(kPinkHits + 1, static_cast<uint8_t>(hits));
      ++part.pokes;
      g.next_poke = frame + kPinkPokeAgain;  // and again a while after this 1UP has come
    }
  }
  const BossWatch &b = gadgets_.boss();
  const bool boss_here = b.state() == BossWatch::State::kHere && b.core().score == kBossScore;
  if (!part.boss_at && boss_here) part.boss_at = frame;
  if (part.boss_at && !part.boss_gone && !boss_here) {
    part.boss_gone = frame;
    part.boss_beaten = b.state() == BossWatch::State::kBeaten;
  }
  if (boss_here && !g.boss_poked && b.elapsed() >= kFightFor) {
    if (const GadgetMemory *mem = gadget_memory(game_id()); mem && mem->enemies) {
      const uint32_t slot = mem->enemies + static_cast<uint32_t>(b.core().slot) * mem->enemy.size;
      machine_->poke_work_ram(slot + mem->enemy.health, 0);
      machine_->poke_work_ram(slot + mem->enemy.health + 1, 2);
    }
    g.boss_poked = true;
  }
  g.done = (part.boss_gone && frame >= part.boss_gone + kAfterBoss) || (part.boss_at && frame >= part.boss_at + kFightGiveUp) ||
           frame > g.play_from + kCoinAfter + kGiveUp;
}

// Each loop of a credit's start: the pictures its frames asked for, the panel as it was the frame before such a drop,
// over the board as it is now (the frame after), and its words. It leaves the panel and the ink log as it found them.
void App::drop_tick() {
  if (!st_) return;
  st_->stop_loop = false;
  if (!g.eyes || g.phase != opt_.selftest_phase || !credit_phase(opt_.selftest_phase) || !machine_ || mode_ != Mode::kGame) return;
  const std::string id = g.eyes->game;
  auto picture = [this](Shot &s, const std::string &file) {
    s.pending = false;
    s.want = false;
    s.taken = true;
    std::vector<std::string> must{"DROP ORDER", gadget_item_name(gadget_drop(s.before.next_codes[0], s.before.medal_step).kind)};
    if (s.before.extend_next && s.before.next_codes.size() > 1)
      must.insert(must.end(), {"TOP HALF", "LOWER", gadget_item_name(gadget_drop(s.before.next_codes[1], s.before.medal_step).kind)});
    const PlayReading real = gadgets_.play();
    gadgets_.show_for_test(s.before);
    InkLog &log = ink_log();
    const bool was_on = log.on;
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = was_on;
    std::vector<InkBox> words = std::move(log.boxes);
    log.boxes.clear();
    log.regions.clear();
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = read_canvas(rgb, w, h);
    present();
    gadgets_.show_for_test(real);
    const bool wrote = read && write_png(st_->out / file, rgb, w, h);
    std::string missing, said;
    for (const std::string &m : must) {
      if (std::none_of(words.begin(), words.end(), [&](const InkBox &b) { return b.region == "the item gadget" && b.text == m; }))
        missing += (missing.empty() ? "" : ", ") + m;
      said += (said.empty() ? "" : ", ") + m;
    }
    s.ok = wrote && missing.empty();
    s.note = file + (wrote ? "" : " NOT written") + " (" + (s.came.empty() ? "" : s.came + " came; ") + "the panel says " + said +
             (missing.empty() ? "" : "; NOT said: " + missing) + "); ";
  };
  if (g.carrier.pending) picture(g.carrier, "next-drop-" + id + "-order.png");
  if (g.other.pending) picture(g.other, "next-drop-" + id + "-other.png");
  if (g.extend.pending) picture(g.extend, "next-drop-" + id + "-1up.png");
}

// A credit's start, or the owner's replay's: from power-on to its end, fast-forwarded.
void App::add_drop_steps() {
  auto &S_ = st_->script;
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto fast = [this](bool on) {
    st_->fast_frames = !on ? 0 : opt_.selftest_phase == kDropReplaySelftestPhase ? kReplayFramesPerLoop : kFramesPerLoop;
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), on);
  };
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back(wait(30));
  if (opt_.selftest_phase == kDropReplaySelftestPhase) {
    // The replay powers a board of its own on: the title's need not be waited for.
    S_.push_back([this] { return machine_ && game_; });
    S_.push_back([this] {
      if (!g.eyes || !watch_replay(g.replay)) quit_ = true;
      return true;
    });
    S_.push_back([fast] {
      fast(true);
      return true;
    });
    S_.push_back([this] { return replay_done_; });
    S_.push_back([this, fast] {
      fast(false);
      g.part.exact = replay_exact_;
      quit_ = true;
      return true;
    });
    return;
  }
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  S_.push_back([this] {
    // Play, the title menu's first entry.
    const int at = ui_->selection(ui_->page());
    if (at == 0 || st_->stage_frames > 120) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, SDL_SCANCODE_UP, true);
      push_key(window_, SDL_SCANCODE_UP, false);
    }
    return false;
  });
  S_.push_back(wait(3));
  S_.push_back([this] {
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
  S_.push_back([this, fast] {
    if (mode_ != Mode::kGame) return false;
    g.driving = true;
    fast(true);
    return true;
  });
  S_.push_back([] { return g.done; });
  S_.push_back([this, fast] {
    fast(false);
    g.driving = false;
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct DropSteps;
}  // namespace

template <>
void App::group_steps<DropSteps>() {
  add_drop_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kDropIbaraSelftestPhase && p <= kDropPinkSelftestPhase; }, &App::group_steps<DropSteps>);
[[maybe_unused]] const bool kDropIbaraGroup = selftest_group("drop-ibara", 300, [](SelftestRun &r) {
  drop_selftests(r.log, r.options, r.art, kDropIbaraSelftestPhase);
});
[[maybe_unused]] const bool kDropBlkGroup = selftest_group("drop-blk", 310, [](SelftestRun &r) {
  drop_selftests(r.log, r.options, r.art, kDropBlkSelftestPhase);
});
[[maybe_unused]] const bool kDropPinkGroup = selftest_group("drop-pink", 320, [](SelftestRun &r) {
  drop_selftests(r.log, r.options, r.art, kDropPinkSelftestPhase);
});
[[maybe_unused]] const bool kDropReplaysGroup = selftest_group("drop-replays", 330, [](SelftestRun &r) {
  drop_selftests(r.log, r.options, r.art, kDropReplaySelftestPhase);
});

}  // namespace

}  // namespace rg
