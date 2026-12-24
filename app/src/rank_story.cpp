#include "rank_story.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <sstream>

#include "file_replace.h"
#include "gadgets.h"
#include "machine_engine.h"
#include "miniz.h"
#include "replay.h"

namespace rg {

namespace {

using C = RankCause;

// A store instruction that writes the rank. `by_caller`: it is in a routine the game calls from many places ("harder by
// n", "easier by n"), so the cause is its caller's: the return address in PR when the store runs (the routines are
// leaves and call nothing before it). `sets`: it sets the rank afresh, as a credit is set up.
struct Site {
  uint32_t pc;
  C cause;
  bool by_caller = false;
  bool sets = false;
};
// `creeps`: the caller moves the rank a little every frame (rank_story.h): time and shots always do.
struct Caller {
  uint32_t pr;  // the return address: the instruction after the call's delay slot
  C cause;
  bool creeps = false;
};
// A routine that ends by jumping to a shared routine (a tail call) leaves its own caller's return address in PR, so
// the jump itself is watched: it names the cause of the call it makes.
struct Tail {
  uint32_t jump;  // the JMP
  C cause;
  bool creeps = false;
};
constexpr bool creeping(C cause, bool creeps) { return creeps || cause == C::kTime || cause == C::kShots; }

// Each game's stores, the entries of its shared routines, and every call of them in its program (the static calls
// found by the routine's address in the literal pools and by BSR), checked over whole credits (docs/notes/findings.md,
// "The rank story": the addresses, what each caller is, and how it was verified).
constexpr Site kIbaraSites[] = {
    {0x0C05B770, C::kStage, false, true},  // 0x0C05B740: the rank and its ceiling from the difficulty's entry
    {0x0C06035E, C::kUnknown, true},       // 0x0C060350: harder by R4, while it stays above 0
    {0x0C060D72, C::kLives},               // 0x0C060D60: easier by R4 ...
    {0x0C060D74, C::kLives},               // ... and no easier than the ceiling; called only as a life is lost
    {0x0C0615F8, C::kUnknown},             // 0x0C0615D0: the rank by 3/5; who runs it was not found
};
constexpr Caller kIbaraCallers[] = {
    {0x0C05B7AE, C::kStage},  // the credit's set-up: the first stage's step, (word 0x0C220C36) x 0x4000
    {0x0C05A984, C::kTime},   // the main loop, every frame of play: the long word at 0x0C393068 (16)
    {0x0C0624CE, C::kShots},  // the shot pressed: 16
    {0x0C0628E4, C::kShots},  // a volley: 10 x its size
    {0x0C066DC0, C::kShots},  // the ships' weapons (0x0C066CC0 to 0x0C0679xx, from the dispatchers at 0x0C067AB0)
    {0x0C06700C, C::kShots},
    {0x0C0671D8, C::kShots},
    {0x0C067388, C::kShots},
    {0x0C06756C, C::kShots},
    {0x0C067774, C::kShots},
    {0x0C06797C, C::kShots},
    {0x0C0625F8, C::kBombs},  // a bomb (0x0C0625F0, from the bomb button's routine 0x0C062550)
    {0x0C06264A, C::kBombs},
    {0x0C062752, C::kBombs},
    {0x0C062768, C::kBombs},
    {0x0C06B868, C::kItems},   // the pickup handlers: power (0x0C06B850)
    {0x0C06BB7E, C::kItems},   // option (0x0C06BB60)
    {0x0C06D1B8, C::kItems},   // shot level (0x0C06D1A0)
    {0x0C06D2A8, C::kItems},   // extend (0x0C06D290)
    {0x0C06D394, C::kItems},   // bonus (0x0C06D370)
    {0x0C06D3D8, C::kItems},   // bomb (0x0C06D3C0)
    {0x0C06D4D8, C::kItems},   // bomb piece (0x0C06D4C0)
    {0x0C06BA8E, C::kMedals},  // medal (0x0C06BA60)
    {0x0C0A9C98, C::kEnemies}, // an enemy's end with the ship near (0x0C0A9BB0, from the enemies' handlers)
    {0x0C0A9D38, C::kEnemies}, // a point near the ship (0x0C0A9CC0, from 0x0C0AC000)
};
constexpr uint32_t kIbaraEntries[] = {0x0C060350};
constexpr Tail kIbaraTails[] = {
    {0x0C0A666E, C::kEnemies},  // an enemies' handler, 0x800 after 0x0C0A0E20
};
constexpr Site kBlkSites[] = {
    {0x0C06D300, C::kLives},               // a ship comes back: the rank to its ceiling
    {0x0C06D6FA, C::kStage, false, true},  // 0x0C06D6E0: the rank and its ceiling to 0xFFFFFF
    {0x0C071C9E, C::kUnknown, true},       // 0x0C071C90: harder by R4 ...
    {0x0C071CB8, C::kUnknown, true},       // ... or to 0
    {0x0C071CD2, C::kUnknown, true},       // 0x0C071CC0: easier by R4 ...
    {0x0C071CD4, C::kUnknown, true},       // ... and no easier than the ceiling
};
constexpr Caller kBlkCallers[] = {
    {0x0C07E1A4, C::kItems},    // the pickup dispatcher 0x0C07E160, whose handlers end by jumping to the routine
    {0x0C07E468, C::kItems},    // bonus, the roses bombs leave (0x0C07E440): easier
    {0x0C07E4D8, C::kItems},    // bomb (0x0C07E4C0)
    {0x0C07E5D8, C::kItems},    // bomb piece (0x0C07E5C0)
    {0x0C07D038, C::kMedals},   // medal (0x0C07D010): its step x 0x20000
    {0x0C0A8FCC, C::kEnemies},  // the damage routine 0x0C0A8E90: an enemy's end, its kind's handler
    {0x0C0AE9A2, C::kEnemies},  // the enemies' handlers, each frame
    {0x0C0991BE, C::kEnemies},  // the enemies' own code
    {0x0C0993DE, C::kEnemies},
    {0x0C09F026, C::kEnemies},
    {0x0C09F248, C::kEnemies},
    {0x0C09F2B0, C::kEnemies},
    {0x0C0B02F8, C::kEnemies},
    {0x0C0B0718, C::kEnemies},
    {0x0C0B4C38, C::kEnemies},
    {0x0C0B4DE8, C::kEnemies},
    {0x0C0B5008, C::kEnemies},
    {0x0C0BBFF8, C::kEnemies},  // near the ship, as Ibara's
    {0x0C0BC098, C::kEnemies},
    {0x0C0933C8, C::kEnemies},  // an enemy's end, 0x100000
};
constexpr uint32_t kBlkEntries[] = {0x0C071C90, 0x0C071CC0};
constexpr Tail kBlkTails[] = {
    {0x0C07CF18, C::kItems},  // the pickup handlers, each after 0x0C07D2E0 (the item taken): 0x8000 ...
    {0x0C07D26C, C::kItems},  // ... 0x80000
    {0x0C07E306, C::kItems},  // ... 0x80000
    {0x0C07E3F4, C::kItems},  // ... 0x400000
    {0x0C090BFC, C::kEnemies},  // the enemies' ends: 0x40000 and an amount of their own
    {0x0C093418, C::kEnemies},
    {0x0C096BA6, C::kEnemies},
    {0x0C098FC8, C::kEnemies},
    {0x0C09B886, C::kEnemies},
    {0x0C09EE68, C::kEnemies},
    {0x0C0A259A, C::kEnemies},
    {0x0C0ACAEA, C::kEnemies},
    {0x0C0AE83E, C::kEnemies},  // 0x800 after 0x0C0A9590, as Ibara's 0x0C0A666E
    {0x0C0B0076, C::kEnemies},
    {0x0C0B4A6A, C::kEnemies},
};
constexpr Site kPinkSites[] = {
    {0x0C0725FC, C::kStage, false, true},  // the rank and its ceiling from the difficulty's entry
    {0x0C0781AE, C::kUnknown, true},       // 0x0C0781A0: harder by R4, while it stays above 0
    {0x0C078EB2, C::kLives},               // 0x0C078EA0: easier by R4 ...
    {0x0C078EB4, C::kLives},               // ... and no easier than the ceiling; called only as a ship is lost
    {0x0C079A32, C::kUnknown},             // the rank by 3/4; who runs it was not found
};
constexpr Caller kPinkCallers[] = {
    {0x0C07264E, C::kStage},    // the first stage's step
    {0x0C071BAE, C::kTime},     // the main loop, every frame of play (16)
    {0x0C08C7C0, C::kShots},    // the ships' weapons (0x0C08C000 to 0x0C0905xx)
    {0x0C08CD9A, C::kShots},
    {0x0C08D376, C::kShots},
    {0x0C08D90E, C::kShots},
    {0x0C08DC6A, C::kShots},
    {0x0C08E2C2, C::kShots},
    {0x0C08ECD2, C::kShots},
    {0x0C08FBEE, C::kShots},
    {0x0C090546, C::kShots},
    {0x0C082C76, C::kItems},    // the pickup handlers (the table at 0x0C1087F4, +16): power (0x0C082C60)
    {0x0C0830A6, C::kItems},    // option (0x0C083060)
    {0x0C084716, C::kItems},    // 1UP (0x0C084700)
    {0x0C0847D4, C::kItems},    // bonus (0x0C0847B0)
    {0x0C071FBA, C::kItems, true},  // the main loop: the options kept (0x0C081190, by its tail call below)
    {0x0C082F3E, C::kMedals},   // medal (0x0C082F10)
    {0x0C080D52, C::kShip},     // the options' formation changed by a press (player 1's ship routine), 0x1000
    {0x0C0980FC, C::kBombs, true},  // the rose, as it is readied (64 a frame) ...
    {0x0C0985C2, C::kBombs},    // ... and let go
    {0x0C0885C8, C::kEnemies},  // near the ship, as Ibara's
    {0x0C088778, C::kEnemies},
    {0x0C088898, C::kEnemies},
    {0x0C0F2A0C, C::kEnemies},  // 0x0C0F2980, from the enemies' code: an object of kind 18 made
};
constexpr uint32_t kPinkEntries[] = {0x0C0781A0};
constexpr Tail kPinkTails[] = {
    {0x0C07A926, C::kShip},   // the speed changed (0x0C07A850, shot and button 2 together): 0x4000
    {0x0C08041C, C::kShip},   // the options' formation changed, as 0x0C080D4A, in the twin of that routine: 0x1000
    {0x0C08120A, C::kItems, true},  // the options kept (0x0C081190): 10 a frame for each
    {0x0C08F232, C::kShots},  // the ships' weapons: 6
};

constexpr C kIbaraCauses[] = {C::kStage, C::kTime, C::kShots, C::kItems, C::kMedals, C::kBombs, C::kLives, C::kEnemies};
// Black Label's set-up only begins a credit (the rank it stores is where the story starts) and no stage moves it; it
// has no creep for time or shots, and its bombs move it only as the roses they leave are taken (items).
constexpr C kBlkCauses[] = {C::kItems, C::kMedals, C::kLives, C::kEnemies};
constexpr C kPinkCauses[] = {C::kStage, C::kTime,  C::kShots,   C::kItems, C::kMedals,
                             C::kBombs, C::kLives, C::kEnemies, C::kShip};

constexpr uint64_t kArmFrames = 180;  // a credit's set-up comes within a few frames of its Start
constexpr uint8_t kStateHit = 0xE0, kStateBack = 0xA0;

uint32_t u32(const std::vector<uint8_t> &ram, uint32_t address) {
  const size_t at = (address & 0x1fffffff) - ibara::Machine::kWorkRamBase;
  if (at + 4 > ram.size()) return 0;
  return (static_cast<uint32_t>(ram[at]) << 24) | (static_cast<uint32_t>(ram[at + 1]) << 16) |
         (static_cast<uint32_t>(ram[at + 2]) << 8) | ram[at + 3];
}
uint8_t u8(const std::vector<uint8_t> &ram, uint32_t address) {
  const size_t at = (address & 0x1fffffff) - ibara::Machine::kWorkRamBase;
  return at < ram.size() ? ram[at] : 0;
}

}  // namespace

struct RankStory::Rules {
  const char *game;
  uint32_t rank;
  std::span<const Site> sites;
  std::span<const Caller> callers;
  std::span<const uint32_t> entries;  // the shared routines' first instructions
  std::span<const Tail> tails;
  std::span<const C> causes;
};

namespace {
const RankStory::Rules kRules[] = {
    {"ibara", 0x0C27DFF8, kIbaraSites, kIbaraCallers, kIbaraEntries, kIbaraTails, kIbaraCauses},
    {"ibarablk", 0x0C297A3C, kBlkSites, kBlkCallers, kBlkEntries, kBlkTails, kBlkCauses},
    {"pinkswts", 0x0C453AB0, kPinkSites, kPinkCallers, kPinkEntries, kPinkTails, kPinkCauses},
};
}  // namespace

const char *rank_cause_name(RankCause c) {
  static const char *const names[kRankCauses] = {"stage", "time",  "shots",   "items", "medals",
                                                 "bombs", "lives", "enemies", "ship",  "unknown"};
  const int i = static_cast<int>(c);
  return i >= 0 && i < kRankCauses ? names[i] : "?";
}

void RankSums::add(RankCause c, int32_t change) {
  const auto i = static_cast<size_t>(c);
  if (change < 0)
    harder[i] += -static_cast<int64_t>(change);
  else
    easier[i] += change;
}

void RankSums::consider(const RankJump &m) {
  auto size = [](const RankJump &x) { return std::llabs(static_cast<long long>(x.change)); };
  for (size_t i = 0; i < top.size(); ++i) {
    if (size(m) > size(top[i])) {
      for (size_t j = top.size() - 1; j > i; --j) top[j] = top[j - 1];
      top[i] = m;
      return;
    }
  }
}

int64_t RankSums::net() const {
  int64_t n = 0;
  for (int i = 0; i < kRankCauses; ++i) n += easier[static_cast<size_t>(i)] - harder[static_cast<size_t>(i)];
  return n;
}

void RankStory::attach(ibara::Machine &m, const std::string &game_id) {
  // The board watched before may be gone already (the program makes a new one after the old): it is not touched.
  *this = RankStory{};
  game_ = game_id;
  for (const Rules &r : kRules)
    if (game_id == r.game) rules_ = &r;
  if (!rules_) return;
  machine_ = &m;
  std::vector<uint32_t> pcs;
  for (const Site &s : rules_->sites) pcs.push_back(s.pc);
  for (uint32_t e : rules_->entries) pcs.push_back(e);
  for (const Tail &t : rules_->tails) pcs.push_back(t.jump);
  m.set_watch(std::move(pcs), [this](const ibara::Sh3 &cpu, uint32_t pc) { on_watch(cpu, pc); });
}

void RankStory::detach() {
  if (machine_) machine_->set_watch({}, {});
  machine_ = nullptr;
}

std::vector<RankCause> RankStory::causes() const {
  return rules_ ? std::vector<RankCause>(rules_->causes.begin(), rules_->causes.end()) : std::vector<RankCause>{};
}

int64_t RankSample::creep_sum() const {
  int64_t n = 0;
  for (int32_t v : creep) n += v;
  return n;
}

bool RankStory::by_pr(uint32_t pr, RankCause &cause, bool &creeps) const {
  pr &= 0x1fffffff;
  for (const Caller &c : rules_->callers)
    if (c.pr == pr) {
      cause = c.cause;
      creeps = creeping(c.cause, c.creeps);
      return true;
    }
  return false;
}

void RankStory::on_watch(const ibara::Sh3 &cpu, uint32_t pc) {
  // A tail call's jump: the shared routine it jumps to is entered next.
  for (const Tail &t : rules_->tails)
    if (t.jump == pc) {
      tail_ = true;
      tail_cause_ = t.cause;
      tail_creeps_ = creeping(t.cause, t.creeps);
      return;
    }
  // A shared routine entered: by that jump, or called (its caller's return address in PR).
  for (uint32_t e : rules_->entries)
    if (e == pc) {
      entered_ = true;
      entered_cause_ = tail_cause_;
      entered_creeps_ = tail_creeps_;
      entered_known_ = tail_ || by_pr(cpu.pr(), entered_cause_, entered_creeps_);
      tail_ = false;
      return;
    }
  const Site *site = nullptr;
  for (const Site &s : rules_->sites)
    if (s.pc == pc) site = &s;
  if (!site || !machine_) return;
  const std::vector<uint8_t> &ram = machine_->work_ram();
  const uint32_t op = u32(ram, pc) >> 16;
  const int n = (op >> 8) & 15, m = (op >> 4) & 15;
  uint32_t address = 0;
  switch (op >> 12) {
    case 0x2:  // MOV.L Rm,@Rn
      if ((op & 15) != 2) return;
      address = cpu.r(n);
      break;
    case 0x1:  // MOV.L Rm,@(disp,Rn)
      address = cpu.r(n) + (op & 15) * 4;
      break;
    case 0x0:  // MOV.L Rm,@(R0,Rn)
      if ((op & 15) != 6) return;
      address = cpu.r(n) + cpu.r(0);
      break;
    default: return;  // not a long store: the frame's check counts what it did as unknown
  }
  if ((address & 0x1fffffff) != (rules_->rank & 0x1fffffff)) return;
  const uint32_t value = cpu.r(m), before = u32(ram, rules_->rank);
  Hit h{site->cause, static_cast<int32_t>(value - before), value, site->sets, false};
  if (site->by_caller) {
    // As the routine was entered (its stores come before any call of its own: PR is still its caller's otherwise).
    bool known = false;
    if (entered_) {
      h.cause = entered_cause_;
      h.creeps = entered_creeps_;
      known = entered_known_;
    } else {
      known = by_pr(cpu.pr(), h.cause, h.creeps);
    }
    h.unknown_caller = !known;
    if (!known) {
      h.cause = C::kUnknown;
      h.creeps = false;
    }
  }
  hits_.push_back(h);
}

void RankStory::begin(uint32_t frame, uint32_t rank) {
  in_credit_ = true;
  played_ = false;
  RankCredit c;
  c.from = frame;
  c.rank_from = rank;
  credits_.push_back(c);
  stage_ = 1;
  stage_begin(1, frame, rank);
  creep_.fill(0);
  since_sample_ = 0;
}

void RankStory::stage_begin(int stage, uint32_t frame, uint32_t rank) {
  RankStage s;
  s.stage = stage;
  s.from = frame;
  s.rank_from = rank;
  s.rank_to = rank;
  credits_.back().stages.push_back(s);
}

void RankStory::stage_end(uint32_t frame, uint32_t rank) {
  RankStage &s = credits_.back().stages.back();
  s.to = frame;
  s.rank_to = rank;
}

void RankStory::note(RankCause c, int32_t change, bool creeps) {
  frame_change_[static_cast<size_t>(c)] += change;
  if (creeps) frame_creep_[static_cast<size_t>(c)] += change;
}

void RankStory::after_frame(const ibara::Machine &m) {
  if (!rules_) return;
  const auto frame = static_cast<uint32_t>(m.frame());
  const std::vector<uint8_t> &ram = m.work_ram();
  const uint32_t now = u32(ram, rules_->rank);
  uint32_t before = have_rank_ ? rank_ : now;
  using B = ibara::Button;
  if (m.button(B::start1) || m.button(B::start2)) armed_until_ = frame + kArmFrames;
  // Who is in play, and the stage (as the gadgets read them, gadgets.h).
  const GadgetMemory *mem = gadget_memory(game_);
  bool in_play = false;
  int counter = 0;
  if (mem && mem->plays()) {
    const bool scene = !mem->scene || u8(ram, mem->scene) != 0;
    auto on = [&](uint8_t s) { return scene && (s == mem->state_on || s == kStateHit || s == kStateBack); };
    in_play = on(u8(ram, mem->player)) || on(u8(ram, mem->player + mem->player_size));
    counter = mem->stage_counter ? u8(ram, mem->stage_counter) : scene ? (u8(ram, mem->stage) + 2) & 0xFF : 0;
  }
  size_t first = 0;
  if (!in_credit_ && frame <= armed_until_) {
    // The credit begins with its set-up's store (the rank it sets is where the story starts), or, in a game whose set-up
    // came before the Start, as a player comes into play.
    for (size_t i = 0; i < hits_.size() && !in_credit_; ++i)
      if (hits_[i].sets) {
        begin(frame, hits_[i].value);
        first = i + 1;
        before = hits_[i].value;
      }
    if (!in_credit_ && in_play) begin(frame, before);
  }
  if (in_credit_) {
    // A new stage from this frame on: what this frame did is the new stage's.
    if (counter >= 2 && counter < 0x80 && counter - 1 != stage_) {
      stage_ = counter - 1;
      if (credits_.back().stages.back().from == frame) {
        credits_.back().stages.back().stage = stage_;  // the credit begins in it
      } else {
        stage_end(frame - 1, before);
        stage_begin(stage_, frame, before);
      }
    }
    frame_change_.fill(0);
    frame_creep_.fill(0);
    int64_t seen = 0;
    for (size_t i = first; i < hits_.size(); ++i) {
      const Hit &h = hits_[i];
      ++writes_;
      if (h.unknown_caller) {
        ++unknown_callers_;
        unknown_caller_change_ += h.change;
      }
      note(h.cause, h.change, h.creeps);
      seen += h.change;
    }
    // What no watched store made: unknown.
    const auto unseen = static_cast<int32_t>(now - before - static_cast<uint32_t>(seen));
    if (unseen != 0) {
      ++unseen_frames_;
      unseen_change_ += unseen;
      note(C::kUnknown, unseen, false);
    }
    RankCredit &credit = credits_.back();
    RankStage &stage = credit.stages.back();
    for (int i = 0; i < kRankCauses; ++i) {
      const int32_t change = frame_change_[static_cast<size_t>(i)];
      const int32_t creep = frame_creep_[static_cast<size_t>(i)];
      if (change == 0 && creep == 0) continue;
      const auto c = static_cast<RankCause>(i);
      if (change != 0) {
        stage.sums.add(c, change);
        credit.sums.add(c, change);
      }
      // The creeping callers' part goes to the sample; the rest of the frame's change is a moment.
      creep_[static_cast<size_t>(i)] += creep;
      if (change != creep) {
        const RankJump mo{frame, c, change - creep};
        moments_.push_back(mo);
        stage.sums.consider(mo);
        credit.sums.consider(mo);
      }
    }
    stage.to = frame;
    stage.rank_to = now;
    credit.to = frame;
    credit.rank_to = now;
    if (in_play) played_ = true;
    const bool over = played_ && !in_play && counter < 2;
    if (++since_sample_ >= kSampleEvery || over) {
      samples_.push_back({frame, now, creep_});
      creep_.fill(0);
      since_sample_ = 0;
    }
    if (over) {
      credit.ended = true;
      in_credit_ = false;
      armed_until_ = 0;
    }
  }
  hits_.clear();
  rank_ = now;
  have_rank_ = true;
}

void RankStory::finish() {
  if (!in_credit_) return;
  if (since_sample_ || std::any_of(creep_.begin(), creep_.end(), [](int32_t v) { return v != 0; })) {
    samples_.push_back({credits_.back().to, credits_.back().rank_to, creep_});
    creep_.fill(0);
    since_sample_ = 0;
  }
  in_credit_ = false;
}

// ---------------------------------------------------------------------------------------------------------------
// The file

namespace {

constexpr char kMagic[] = "rank-story 1";

void put_sums(std::ostringstream &o, const RankSums &s) {
  o << "sums";
  for (int64_t v : s.harder) o << ' ' << v;
  for (int64_t v : s.easier) o << ' ' << v;
  for (const RankJump &m : s.top) o << ' ' << m.frame << ' ' << static_cast<int>(m.cause) << ' ' << m.change;
  o << '\n';
}

bool get_sums(std::istringstream &in, RankSums &s) {
  std::string word;
  if (!(in >> word) || word != "sums") return false;
  for (int64_t &v : s.harder) in >> v;
  for (int64_t &v : s.easier) in >> v;
  for (RankJump &m : s.top) {
    int c = 0;
    in >> m.frame >> c >> m.change;
    m.cause = static_cast<RankCause>(std::clamp(c, 0, kRankCauses - 1));
  }
  return static_cast<bool>(in);
}

}  // namespace

std::string RankStory::text() const {
  std::ostringstream o;
  o << kMagic << '\n' << "game " << game_ << '\n' << "whole " << (whole_ ? 1 : 0) << '\n';
  o << "writes " << writes_ << '\n';
  o << "unknown-callers " << unknown_callers_ << ' ' << unknown_caller_change_ << '\n';
  o << "unseen " << unseen_frames_ << ' ' << unseen_change_ << '\n';
  o << "credits " << credits_.size() << '\n';
  for (const RankCredit &c : credits_) {
    o << "credit " << c.from << ' ' << c.to << ' ' << c.rank_from << ' ' << c.rank_to << ' ' << (c.ended ? 1 : 0) << ' '
      << c.stages.size() << '\n';
    put_sums(o, c.sums);
    for (const RankStage &s : c.stages) {
      o << "stage " << s.stage << ' ' << s.from << ' ' << s.to << ' ' << s.rank_from << ' ' << s.rank_to << '\n';
      put_sums(o, s.sums);
    }
  }
  o << "moments " << moments_.size() << '\n';
  for (const RankJump &m : moments_) o << m.frame << ' ' << static_cast<int>(m.cause) << ' ' << m.change << '\n';
  o << "samples " << samples_.size() << '\n';
  // Each: its frame, the rank, and the creeps that are not 0 (how many, then cause and change for each).
  for (const RankSample &s : samples_) {
    o << s.frame << ' ' << s.rank << ' ' << std::count_if(s.creep.begin(), s.creep.end(), [](int32_t v) { return v; });
    for (int i = 0; i < kRankCauses; ++i)
      if (s.creep[static_cast<size_t>(i)]) o << ' ' << i << ' ' << s.creep[static_cast<size_t>(i)];
    o << '\n';
  }
  return o.str();
}

std::string RankStory::parse(const std::string &text, RankStory &out) {
  out = RankStory{};
  std::istringstream in(text);
  std::string line, word;
  if (!std::getline(in, line) || line != kMagic) return "it is not a rank story of this version";
  auto expect = [&](const char *w) { return (in >> word) && word == w; };
  int whole = 0;
  size_t credits = 0;
  if (!expect("game") || !(in >> out.game_) || !expect("whole") || !(in >> whole) || !expect("writes") ||
      !(in >> out.writes_) || !expect("unknown-callers") || !(in >> out.unknown_callers_ >> out.unknown_caller_change_) ||
      !expect("unseen") || !(in >> out.unseen_frames_ >> out.unseen_change_) || !expect("credits") || !(in >> credits))
    return "its head is damaged";
  out.whole_ = whole != 0;
  for (const Rules &r : kRules)
    if (out.game_ == r.game) out.rules_ = &r;
  for (size_t i = 0; i < credits; ++i) {
    RankCredit c;
    int ended = 0;
    size_t stages = 0;
    if (!expect("credit") || !(in >> c.from >> c.to >> c.rank_from >> c.rank_to >> ended >> stages) ||
        !get_sums(in, c.sums))
      return "a credit is damaged";
    c.ended = ended != 0;
    for (size_t k = 0; k < stages; ++k) {
      RankStage s;
      if (!expect("stage") || !(in >> s.stage >> s.from >> s.to >> s.rank_from >> s.rank_to) || !get_sums(in, s.sums))
        return "a stage is damaged";
      c.stages.push_back(s);
    }
    out.credits_.push_back(std::move(c));
  }
  size_t n = 0;
  if (!expect("moments") || !(in >> n)) return "its moments are damaged";
  for (size_t i = 0; i < n; ++i) {
    RankJump m;
    int c = 0;
    if (!(in >> m.frame >> c >> m.change)) return "its moments are damaged";
    m.cause = static_cast<RankCause>(std::clamp(c, 0, kRankCauses - 1));
    out.moments_.push_back(m);
  }
  if (!expect("samples") || !(in >> n)) return "its samples are damaged";
  for (size_t i = 0; i < n; ++i) {
    RankSample s;
    int creeps = 0;
    if (!(in >> s.frame >> s.rank >> creeps) || creeps < 0 || creeps > kRankCauses) return "its samples are damaged";
    for (int k = 0; k < creeps; ++k) {
      int c = -1;
      int32_t v = 0;
      if (!(in >> c >> v) || c < 0 || c >= kRankCauses) return "its samples are damaged";
      s.creep[static_cast<size_t>(c)] = v;
    }
    out.samples_.push_back(s);
  }
  return {};
}

std::filesystem::path rank_story_file(const std::filesystem::path &replay_file) {
  std::filesystem::path p = replay_file;
  p.replace_extension(".rank");
  return p;
}

std::string save_rank_story(const std::filesystem::path &file, const RankStory &story) {
  const std::string text = story.text();
  mz_ulong size = mz_compressBound(static_cast<mz_ulong>(text.size()));
  std::vector<unsigned char> packed(size);
  if (mz_compress2(packed.data(), &size, reinterpret_cast<const unsigned char *>(text.data()),
                   static_cast<mz_ulong>(text.size()), MZ_BEST_COMPRESSION) != MZ_OK)
    return "it could not be compressed";
  // The text's length, then the zlib stream.
  const auto length = static_cast<uint32_t>(text.size());
  const unsigned char head[4] = {static_cast<unsigned char>(length >> 24), static_cast<unsigned char>(length >> 16),
                                 static_cast<unsigned char>(length >> 8), static_cast<unsigned char>(length)};
  std::filesystem::path temp = file;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(head), 4);
    out.write(reinterpret_cast<const char *>(packed.data()), static_cast<std::streamsize>(size));
    if (!out) return "it could not be written";
  }
  std::error_code ec;
  replace_file(temp, file, ec);
  if (ec) {
    std::filesystem::remove(temp, ec);
    return "it could not be put in place";
  }
  return {};
}

std::string load_rank_story(const std::filesystem::path &file, RankStory &out) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return "it cannot be read";
  const std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(in), {}};
  if (bytes.size() < 4) return "it is too short";
  const uint32_t length = static_cast<uint32_t>(bytes[0]) << 24 | static_cast<uint32_t>(bytes[1]) << 16 |
                          static_cast<uint32_t>(bytes[2]) << 8 | bytes[3];
  if (length > (64u << 20)) return "it is damaged";
  std::string text(length, '\0');
  mz_ulong got = length;
  if (mz_uncompress(reinterpret_cast<unsigned char *>(text.data()), &got, bytes.data() + 4,
                    static_cast<mz_ulong>(bytes.size() - 4)) != MZ_OK ||
      got != length)
    return "it is damaged";
  return RankStory::parse(text, out);
}

std::string rank_story_of_replay(const Replay &r, const ibara::Roms &roms, bool recompiler, RankStory &out) {
  if (roms.game == nullptr) return "no ROM set";
  auto m = std::make_unique<ibara::Machine>(roms, r.clock);
  m->set_cpu_timing(r.cpu_timing);
  if (recompiler) ibara::recomp::use_recompiler(*m);
  m->set_eeprom(r.eeprom);
  out.attach(*m, r.game);
  if (!out.known()) return "the game has no rank story";
  ReplayPlayer player(r);
  while (m->frame() < player.frames()) {
    player.apply(*m);
    m->run_frame();
    out.after_frame(*m);
  }
  out.finish();
  out.detach();
  return {};
}

}  // namespace rg
