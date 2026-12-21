#include "ach_tracker.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>

#include "gadgets.h"
#include "machine.h"

namespace rg {
namespace {

constexpr uint8_t kStateHit = 0xE0, kStateBack = 0xA0;

// Each game's own events, beside each stage's clear. The tracker works all of them out the same way for every game and
// fires those its row names.
constexpr const char *kIbaraEvents[] = {
    "game_clear",      "one_credit_stage_1", "one_credit_stage_3", "one_credit_clear", "stage_no_miss", "stage_no_bomb",
    "stage_clean",     "last_life_clear",    "game_no_miss",       "game_no_bomb",     "medal_1000",    "medal_top",
    "medal_top_clear", "bomb_built",         "bombs_full",         "score_1m",         "score_5m"};
constexpr const char *kBlackLabelEvents[] = {
    "game_clear",     "one_credit_stage_1", "one_credit_stage_3", "one_credit_clear", "boss_1",       "boss_no_miss",
    "boss_rank_half", "rank_half",          "rank_full",          "graze_25",         "graze_100",    "rose_300",
    "rose_300_big",       "stage_no_miss",      "stage_no_bomb",      "last_life_clear",  "game_no_miss", "power_top",
    "medal_top",      "score_1m",           "score_10m"};
constexpr const char *kPinkSweetsEvents[] = {
    "game_clear",     "one_credit_stage_1", "one_credit_stage_4", "one_credit_clear", "boss_1",       "boss_no_miss",
    "shield_full",    "shield_rose",        "shield_rose_10",     "stage_no_rose",    "speed_top",    "speed_top_clear",
    "speed_low_clear", "extend",            "stage_no_miss",      "last_life_clear",  "game_no_miss", "score_1m",
    "score_3m"};

// Each game's row (findings.md, "Achievements and leaderboards", "Achievements for Black Label and Pink Sweets").
constexpr AchMemory kMemory[] = {
    {.game = "ibara",
     .stages = 6,
     .events = kIbaraEvents,
     .event_count = std::size(kIbaraEvents),
     .boss_events = true,
     .boss_bonus = 100000,
     .bomb_top = 4,
     .medal_1000 = 9,
     .medal_top = 18,
     // GUESS: marks a good one-credit run reaches, picked without a known one-credit score (findings.md).
     .score_marks = {1000000, 5000000},
     .score_events = {"score_1m", "score_5m"}},
    {.game = "ibarablk",
     .stages = 6,
     .events = kBlackLabelEvents,
     .event_count = std::size(kBlackLabelEvents),
     .last_worth = 300000,
     .medal_top = 18,
     .power_top = 6,
     // The last and the first place of the game's own table as it comes (findings.md).
     .score_marks = {1000000, 10000000},
     .score_events = {"score_1m", "score_10m"},
     .mode = 0x0C297490,
     .rank = 0x0C297A3C,
     .grazes = 0x280},
    {.game = "pinkswts",
     .stages = 7,
     .events = kPinkSweetsEvents,
     .event_count = std::size(kPinkSweetsEvents),
     .one_credit_mid = 4,
     .endless_stock = 6,
     // GUESS: marks a good one-credit run reaches: the game's own table tops out at 10,000, and the long run of the
     // research passed a million in its fourth stage (findings.md).
     .score_marks = {1000000, 3000000},
     .score_events = {"score_1m", "score_3m"},
     .mode = 0x0C4535F6,
     .mode_last = 2},
};

// A boss told by its health: its core is worth this in its slot. Every stage's boss's is, in both games, and no
// mid-boss's (50,000: findings.md).
constexpr uint32_t kBossWorth = 100000;
// The core of a boss's second form, still fixed to the first: linked (0x4000) and big (0x8000) at once.
constexpr uint32_t kWaitingCore = 0x8000C000;
bool waits(const EnemySlot &e) { return (e.flags & kWaitingCore) == kWaitingCore && e.health > 0; }
// Black Label's gauge from which it is half full (0 to 255, 256 full), and what the events ask of a rose and a chain.
// A rose is worth what the gauge is at as it comes, 300 from a full one (the number the game
// shows), and doubles with each size it grows as it takes others in, three at the most.
constexpr int kGaugeHalf = 128, kGaugeFull = 256, kRoseWorth = 300, kRoseSize = 3, kGrazes[] = {25, 100};
constexpr const char *kGrazeEvents[] = {"graze_25", "graze_100"};
// A rose is an item of this kind; what it is worth and the chain it adds are in its slot, and it is collected when it
// goes out this near the ship as the score rises by them (elsewhere it has faded).
constexpr uint32_t kRoseKind = 7, kRoseWorthAt = 0x54, kRoseChainAt = 0x58, kRoseSizeAt = 8, kItemUp = 0x28, kItemAcross = 0x2C,
                   kShipUp = 0x10, kShipAcross = 0x14;
constexpr int kRoseReach = 64;
// Pink Sweets: the speeds go 0 to 3; ten full shields let go in one credit; and how long the ship takes off at the
// most, should the stage's set-up be missed (258 frames, seen each time).
constexpr int kTopSpeed = 3, kManyShields = 10;
constexpr uint64_t kLaunchFrames = 600;

uint32_t u8(const std::vector<uint8_t> &ram, uint32_t a) {
  const size_t i = a - ibara::Machine::kWorkRamBase;
  return a >= ibara::Machine::kWorkRamBase && i < ram.size() ? ram[i] : 0;
}

uint32_t u32(const std::vector<uint8_t> &ram, uint32_t a) {
  return (u8(ram, a) << 24) | (u8(ram, a + 1) << 16) | (u8(ram, a + 2) << 8) | u8(ram, a + 3);
}

int whole(uint32_t fixed) { return static_cast<int>(static_cast<int32_t>(fixed) >> 16); }

std::string stage_event(int stage) { return "stage_" + std::to_string(stage) + "_clear"; }
std::string boss_event(int stage) { return "boss_" + std::to_string(stage); }

}  // namespace

const AchMemory *ach_memory(std::string_view game_id) {
  for (const AchMemory &m : kMemory)
    if (game_id == m.game) return gadget_memory(game_id) && gadget_play_known(game_id) ? &m : nullptr;
  return nullptr;
}

std::vector<std::string> ach_tracker_events(std::string_view game_id) {
  const AchMemory *m = ach_memory(game_id);
  if (!m) return {};
  std::vector<std::string> e;
  for (int s = 1; s < m->stages; ++s) {
    e.push_back(stage_event(s));
    if (m->boss_events) e.push_back(boss_event(s));
  }
  e.insert(e.end(), m->events, m->events + m->event_count);
  return e;
}

std::vector<uint32_t> ach_tracker_boards(std::string_view game_id) {
  const AchMemory *m = ach_memory(game_id);
  if (!m) return {};
  std::vector<uint32_t> b = {1};
  for (int s = 1; s < m->stages; ++s) b.push_back(1 + static_cast<uint32_t>(s));
  return b;
}

void AchTracker::reset(std::string_view game_id) {
  *this = AchTracker{};
  mem_ = ach_memory(game_id);
  play_ = mem_ ? gadget_memory(game_id) : nullptr;
}

void AchTracker::read(const ibara::Machine &m, Reading &r) {
  const std::vector<uint8_t> &ram = m.work_ram();
  const uint32_t me = play_->player;
  r.on = play_->state_on;
  r.top = mem_->stages + 1;
  if (play_->stage_counter) {
    r.counter = static_cast<int>(u8(ram, play_->stage_counter));
  } else {
    // The scene of a stage, and its stage byte, 0 the first. The scene begins with the ship taking off, the byte
    // reading 0 already; the stage begins as it is set up (0xFF, for a frame).
    const bool scene = u8(ram, play_->scene) != 0;
    r.counter = scene ? static_cast<int>((u8(ram, play_->stage) + 2) & 0xFF) : 0;
    if (have_ && now_.counter == 0 && r.counter == 2) {
      launching_ = true;
      launch_frame_ = m.frame();
    }
    if (r.counter != 2 || m.frame() > launch_frame_ + kLaunchFrames) launching_ = false;
    if (launching_) r.counter = 1;
  }
  r.state = static_cast<int>(u8(ram, me));
  r.p2_state = static_cast<int>(u8(ram, me + play_->player_size));
  r.lives = static_cast<int>(u8(ram, me + play_->lives));
  r.score = u32(ram, me + play_->score);
  if (play_->bombs) {
    r.bombs = static_cast<int>(u8(ram, me + play_->bombs));
    r.pieces = static_cast<int>(u8(ram, me + play_->pieces));
  }
  if (play_->medal_step) r.medal = static_cast<int>(u8(ram, play_->medal_step));
  if (play_->power) r.power = static_cast<int>(u8(ram, me + play_->power));
  if (play_->charge) {
    r.charge = static_cast<int>(u8(ram, me + play_->charge));
    const int round = static_cast<int>(u8(ram, me + play_->ship_speed)) % 6;  // 0 1 2 3 2 1 (gadgets_play.cpp)
    r.speed = round <= kTopSpeed ? round : 6 - round;
  }
  if (mem_->mode) r.mode = static_cast<int>(u8(ram, mem_->mode));
  if (mem_->rank) r.gauge = std::clamp(static_cast<int>((0x1000000 - (u32(ram, mem_->rank) & 0xFFFFFF)) >> 16), 0, kGaugeFull);
  if (mem_->grazes) r.grazes = static_cast<int>(u32(ram, me + mem_->grazes) >> 2);
}

void AchTracker::read_roses(const ibara::Machine &m, std::vector<Rose> &out) const {
  const std::vector<uint8_t> &ram = m.work_ram();
  out.assign(play_->item_slots, Rose{});
  for (uint32_t i = 0; i < play_->item_slots; ++i) {
    const uint32_t a = play_->item_pool + i * play_->item_size;
    if ((u32(ram, a) & play_->item_mask) != play_->item_live || u32(ram, a + 4) != kRoseKind) continue;
    out[i] = {true, static_cast<int>(u32(ram, a + kRoseWorthAt)), static_cast<int>(u32(ram, a + kRoseChainAt)),
              static_cast<int>(u32(ram, a + kRoseSizeAt) & 3),
              whole(u32(ram, a + kItemUp)), whole(u32(ram, a + kItemAcross))};
  }
}

bool AchTracker::counts() const {
  // Player 1 alone: what the tracker reads is player 1's, so a credit player 2 plays (alone or beside them) counts
  // for nothing from the frame player 2 is seen in play.
  return p1_seen_ && !p2_seen_ && mem_ && now_.mode <= mem_->mode_last;
}

void AchTracker::fire(const char *event, uint64_t frame, std::vector<AchHappening> &out) {
  if (!counts()) return;
  // Once a credit: a second bomb built in it unlocks nothing new.
  if (std::find(fired_.begin(), fired_.end(), event) != fired_.end()) return;
  // Only what this game has (each stage's clear and, where they have events, its boss are all of them's).
  const std::string_view e = event;
  const auto *end = mem_->events + mem_->event_count;
  const bool stage = e.starts_with("stage_") && e.ends_with("_clear");
  const bool boss = mem_->boss_events && e.starts_with("boss_");
  if (!stage && !boss && std::find(mem_->events, end, e) == end) return;
  fired_.emplace_back(event);
  out.push_back({event, 0, 0, frame});
}

void AchTracker::send(uint32_t board, uint32_t value, uint64_t frame, std::vector<AchHappening> &out) const {
  if (!counts() || now_.mode != 0) return;  // another mode's scores are not the ordinary one's
  out.push_back({std::string(), board, static_cast<int32_t>(value > 0x7fffffffu ? 0x7fffffffu : value), frame});
}

void AchTracker::after_frame(const ibara::Machine &m, std::vector<AchHappening> &out) {
  if (!mem_) return;
  Reading r;
  read(m, r);
  const uint64_t f = m.frame();
  if (!have_) {  // the first frame after a reset: nothing to compare with
    now_ = r;
    have_ = true;
    return;
  }
  const Reading p = now_;
  now_ = r;
  // Who plays: the game sets the other player's state to 0 as a credit starts, so neither is stale here.
  if (r.in_credit()) {
    p1_seen_ = p1_seen_ || r.playing();
    p2_seen_ = p2_seen_ || r.p2_playing();
  }

  // A credit begins: the counter goes from the ship select (1) to the first stage (2). In the attract demo it stays 0.
  if (p.counter < 2 && r.counter == 2) {
    p1_seen_ = r.playing();
    p2_seen_ = r.p2_playing();
    from_start_ = true;
    continues_ = shields_ = 0;
    fired_.clear();
    credit_miss_ = credit_bomb_ = credit_over_ = cleared_ = free_ship_ = false;
    stage_seen_ = true;
    stage_miss_ = stage_bomb_ = stage_shield_ = false;
    cores_.clear();
    boss_here_ = boss_form_ = false;
    roses_.clear();
    return;
  }
  if (!r.in_credit()) {
    // Out of the credit (back to the title after a clear, or the board's own reset): its score goes if not yet sent.
    if (p.in_credit() && cleared_) credit_done(f, p.score, out);  // the score as the credit was (0 from this frame)
    from_start_ = stage_seen_ = false;
    cores_.clear();
    boss_here_ = boss_form_ = false;
    roses_.clear();
    return;
  }
  if (!p.in_credit()) return;

  // The stage moves on: the one before is cleared (its boss beaten or gone), and the next is followed from its start.
  if (r.counter == p.counter + 1) {
    stage_ends_++;
    stage_end_frame_ = f;
    if (!cleared_) stage_done(p.counter - 1, f, out);
    stage_seen_ = true;
    stage_miss_ = stage_bomb_ = stage_shield_ = false;
  } else if (r.counter != p.counter) {
    stage_seen_ = false;  // a jump the tracker does not follow
  }

  // A continue: after the game over, the player is back on, and the score starts again from the continues made (it
  // never goes down otherwise in a credit). Either is a continue, so one taken without the state seen at 0 counts.
  if ((p.state == 0 && r.playing()) || r.score < p.score) {
    // Straight from coming back (0xA0), with no game over before it: the run without continuing ended at the frame
    // before, with the score it had then.
    credit_done(f, p.score, out);
    continues_++;
    credit_over_ = false;
    roses_.clear();
    return;  // the lives, bombs and score start again: nothing to compare in this frame
  }
  // The game over: player 1 leaves play with no life left.
  if (p.playing() && r.state == 0) {
    game_overs_++;
    game_over_frame_ = f;
    credit_done(f, r.score, out);
  }
  // A ship lost that the game did not take (Pink Sweets at six in stock, a fault: findings.md): the ship is back and
  // the stock as it was. Such a credit has no end, so its run on one credit ends here as at a continue, with the score
  // it had without the fault's help.
  if (mem_->endless_stock && p.state == kStateBack && r.state == r.on && r.lives >= mem_->endless_stock && !free_ship_) {
    credit_done(f, r.score, out);
    free_ship_ = true;
  }
  if (r.playing() && p.playing() && r.state == kStateHit && p.state != kStateHit)
    stage_miss_ = credit_miss_ = boss_miss_ = true;
  // The bosses are followed whether the player is out for now or not: one may come while they are.
  if (!mem_->boss_bonus) watch_boss(read_enemies(m, play_), f, out);
  if (!p.playing() || !r.playing()) {
    roses_.clear();
    return;
  }

  // A bomb: whole bombs go down, or pieces do without making a whole bomb (one without a whole bomb takes the pieces).
  const bool built = r.bombs > p.bombs && r.pieces < p.pieces;
  if (r.bombs < p.bombs || (r.pieces < p.pieces && !built)) stage_bomb_ = credit_bomb_ = true;
  // Built from pieces picked up: in play both frames and no life taken. Coming back after a life lost also adds 20
  // pieces, and their overflow builds one in the frame the lives go down (findings.md); that is not collecting.
  const bool on = p.state == p.on && r.state == r.on;
  if (built && on && r.lives == p.lives) fire("bomb_built", f, out);
  if (mem_->bomb_top && r.bombs >= mem_->bomb_top && p.bombs < mem_->bomb_top) fire("bombs_full", f, out);
  if (mem_->medal_1000 && r.medal >= mem_->medal_1000 && p.medal < mem_->medal_1000) fire("medal_1000", f, out);
  if (mem_->medal_top && r.medal >= mem_->medal_top && p.medal < mem_->medal_top) fire("medal_top", f, out);
  for (size_t i = 0; i < std::size(mem_->score_marks); ++i)
    if (!free_ship_ && r.score >= mem_->score_marks[i] && p.score < mem_->score_marks[i]) fire(mem_->score_events[i], f, out);
  own_events(m, p, r, f, out);

  // A boss beaten, where its bonus lands in one frame.
  if (mem_->boss_bonus && r.score >= p.score + mem_->boss_bonus && !cleared_) boss_done(f, out);
}

void AchTracker::own_events(const ibara::Machine &m, const Reading &p, const Reading &r, uint64_t f,
                            std::vector<AchHappening> &out) {
  const bool on = p.state == p.on && r.state == r.on;
  if (mem_->power_top && r.power >= mem_->power_top && p.power < mem_->power_top) fire("power_top", f, out);
  if (mem_->rank) {
    if (r.gauge >= kGaugeHalf && p.gauge < kGaugeHalf) fire("rank_half", f, out);
    if (r.gauge >= kGaugeFull && p.gauge < kGaugeFull) fire("rank_full", f, out);
  }
  if (mem_->grazes) {
    for (size_t i = 0; i < std::size(kGrazes); ++i)
      if (r.grazes >= kGrazes[i] && p.grazes < kGrazes[i]) fire(kGrazeEvents[i], f, out);
    // The roses: one that went out beside the ship, the score up by what it is worth.
    std::vector<Rose> roses;
    read_roses(m, roses);
    const std::vector<uint8_t> &ram = m.work_ram();
    const int up = whole(u32(ram, play_->player + kShipUp)), across = whole(u32(ram, play_->player + kShipAcross));
    for (size_t i = 0; i < roses_.size() && i < roses.size(); ++i) {
      const Rose &was = roses_[i];
      if (!was.live || roses[i].live || was.worth != kRoseWorth << was.size) continue;
      if (std::abs(was.up - up) >= kRoseReach || std::abs(was.across - across) >= kRoseReach) continue;
      if (r.score - p.score < static_cast<uint32_t>(was.worth + was.chain) * 10u) continue;
      fire("rose_300", f, out);
      if (was.size >= kRoseSize) fire("rose_300_big", f, out);
    }
    roses_ = std::move(roses);
  }
  if (play_->charge) {
    if (r.charge >= kFullCharge && p.charge < kFullCharge) fire("shield_full", f, out);
    // A full one goes to nothing in the frame the shot is pressed: the rose. A ship hit is not on in both frames.
    if (on && p.charge >= kFullCharge && r.charge == 0) {
      stage_shield_ = true;
      fire("shield_rose", f, out);
      if (++shields_ >= kManyShields) fire("shield_rose_10", f, out);
    }
    if (on && r.speed >= kTopSpeed && p.speed < kTopSpeed) fire("speed_top", f, out);
  }
  // A 1UP: the stock up in play (a continue is not, and is left above). How many there are is not asked: at six the
  // game's stock never goes down, a fault that no achievement rewards (findings.md).
  if (on && r.lives == p.lives + 1) fire("extend", f, out);
}

void AchTracker::watch_boss(const EnemySlots &slots, uint64_t f, std::vector<AchHappening> &out) {
  // A boss may be of two forms, each with a core: the second's health is its own only from the frame the first's runs
  // out (Pink Sweets' last) or two frames later (Black Label's fifth). Until then that one's core waits, fixed to the
  // first but big, as no other part of a boss is. So the boss is there while any core has health of its own, or waits.
  std::vector<Core> alive;
  for (size_t i = 0; i < slots.size(); ++i)
    if ((slots[i].own() || waits(slots[i])) && slots[i].score >= kBossWorth) alive.push_back({i, slots[i].generation, slots[i].kind, slots[i].score});
  if (!alive.empty()) {
    // It has come once any of it is in the fight inside the playfield.
    const bool come = std::any_of(slots.begin(), slots.end(), [&](const EnemySlot &e) {
      return e.live() && e.fights() && e.in_field() && std::any_of(alive.begin(), alive.end(), [&](const Core &c) { return c.kind == e.kind; });
    });
    if (come && !boss_here_) {
      // One already there as the watch began was not seen whole; a second form goes on from the first.
      if (!boss_form_) boss_miss_ = !stage_seen_;
      boss_here_ = true;
    }
    cores_ = std::move(alive);
    return;
  }
  if (!boss_here_) {
    cores_.clear();
    return;
  }
  // None left: beaten when a core's own health ran out, in its slot still or as it was left; else it went.
  bool beaten = false;
  uint32_t worth = 0;
  for (const Core &c : cores_) {
    const EnemySlot &e = slots[c.slot];
    if (e.generation != c.generation || e.kind != c.kind || e.health > 0) continue;
    beaten = true;
    worth = std::max(worth, c.worth);
  }
  boss_here_ = false;
  cores_.clear();
  if (!beaten || cleared_) return;
  // The last boss: its first form falls some frames before the second comes, and only that one ends the game.
  if (now_.counter - 1 >= mem_->stages && worth < mem_->last_worth) {
    boss_form_ = true;
    return;
  }
  boss_done(f, out);
}

void AchTracker::boss_done(uint64_t frame, std::vector<AchHappening> &out) {
  bosses_++;
  boss_frame_ = frame;
  const int stage = now_.counter - 1;
  if (!now_.playing()) return;  // the player is out, waiting at the continue: nobody beat it
  if (stage >= 1 && stage < mem_->stages) fire(boss_event(stage).c_str(), frame, out);
  if (!boss_miss_) fire("boss_no_miss", frame, out);
  if (now_.gauge >= kGaugeHalf) fire("boss_rank_half", frame, out);
  // The last stage's boss ends the game as it falls: what comes after is the ending and the title, with no game over
  // (findings.md, "Achievements and leaderboards").
  if (stage >= mem_->stages) stage_done(stage, frame, out);
}

void AchTracker::stage_done(int stage, uint64_t frame, std::vector<AchHappening> &out) {
  const bool last = stage >= mem_->stages;
  if (stage < 1) return;
  if (last) {
    cleared_ = true;
    fire("game_clear", frame, out);
  } else {
    fire(stage_event(stage).c_str(), frame, out);
  }
  if (stage_seen_) {
    if (!stage_miss_) fire("stage_no_miss", frame, out);
    if (!stage_bomb_) fire("stage_no_bomb", frame, out);
    if (!stage_miss_ && !stage_bomb_) fire("stage_clean", frame, out);
    if (!stage_shield_) fire("stage_no_rose", frame, out);
  }
  if (now_.lives == 0 && now_.playing()) fire("last_life_clear", frame, out);
  if (mem_->medal_top && now_.medal >= mem_->medal_top) fire("medal_top_clear", frame, out);
  if (now_.playing() && now_.speed >= kTopSpeed) fire("speed_top_clear", frame, out);
  if (now_.playing() && now_.speed == 0) fire("speed_low_clear", frame, out);
  if (!from_start_ || continues_ != 0 || free_ship_) return;
  if (stage == 1) fire("one_credit_stage_1", frame, out);
  if (stage == mem_->one_credit_mid) fire(("one_credit_stage_" + std::to_string(stage)).c_str(), frame, out);
  if (last) {
    fire("one_credit_clear", frame, out);
    if (!credit_miss_) fire("game_no_miss", frame, out);
    if (!credit_bomb_) fire("game_no_bomb", frame, out);
  } else {
    send(1 + static_cast<uint32_t>(stage), now_.score, frame, out);
  }
}

void AchTracker::credit_done(uint64_t frame, uint32_t score, std::vector<AchHappening> &out) {
  if (credit_over_) return;
  credit_over_ = true;
  if (from_start_ && continues_ == 0) send(1, score, frame, out);
}

}  // namespace rg
