#include "ach_tracker.h"

#include <algorithm>
#include <array>

#include "gadgets.h"
#include "machine.h"

namespace rg {
namespace {

// Each game's row (findings.md, "Achievements and leaderboards"). Ibara Kuro Black Label and Pink Sweets add theirs
// once their addresses are found and verified; until then they fire nothing.
constexpr std::array<AchMemory, 1> kMemory = {{
    {"ibara", 0x0C392B08, 100000, 6, 4, 9, 18},
}};

constexpr uint32_t kStateOffset = 0x000, kLivesOffset = 0x253, kBombsOffset = 0x256, kPiecesOffset = 0x257,
                   kScoreOffset = 0x270;
// Player 2's block follows player 1's (findings.md: in a credit started with Start 2 its state, lives and score move
// as player 1's do in theirs, while player 1's state stays 0).
constexpr uint32_t kPlayer2Offset = 0x280;
constexpr uint8_t kStateHit = 0xE0, kStatePlay = 0xDC;
// GUESS: marks a good one-credit run reaches, picked without a known one-credit score (findings.md).
constexpr uint32_t kScoreMarks[] = {1000000, 5000000};
constexpr const char *kScoreEvents[] = {"score_1m", "score_5m"};

uint32_t u8(const std::vector<uint8_t> &ram, uint32_t a) {
  const size_t i = a - ibara::Machine::kWorkRamBase;
  return a >= ibara::Machine::kWorkRamBase && i < ram.size() ? ram[i] : 0;
}

uint32_t u32(const std::vector<uint8_t> &ram, uint32_t a) {
  return (u8(ram, a) << 24) | (u8(ram, a + 1) << 16) | (u8(ram, a + 2) << 8) | u8(ram, a + 3);
}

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
    e.push_back("stage_" + std::to_string(s) + "_clear");
    e.push_back("boss_" + std::to_string(s));
  }
  for (const char *n : {"game_clear", "one_credit_stage_1", "one_credit_stage_3", "one_credit_clear", "stage_no_miss",
                        "stage_no_bomb", "stage_clean", "last_life_clear", "game_no_miss", "game_no_bomb",
                        "medal_1000", "medal_top", "medal_top_clear", "bomb_built", "bombs_full"})
    e.emplace_back(n);
  for (const char *n : kScoreEvents) e.emplace_back(n);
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
  if (const GadgetMemory *g = mem_ ? gadget_memory(game_id) : nullptr) {
    player_ = g->player;
    medal_step_ = g->medal_step;
  }
}

void AchTracker::read(const ibara::Machine &m, Reading &r) const {
  const std::vector<uint8_t> &ram = m.work_ram();
  r.counter = static_cast<int>(u8(ram, mem_->stage_counter));
  r.top = mem_->stages + 1;
  r.state = static_cast<int>(u8(ram, player_ + kStateOffset));
  r.lives = static_cast<int>(u8(ram, player_ + kLivesOffset));
  r.bombs = static_cast<int>(u8(ram, player_ + kBombsOffset));
  r.pieces = static_cast<int>(u8(ram, player_ + kPiecesOffset));
  r.score = u32(ram, player_ + kScoreOffset);
  r.medal = static_cast<int>(u8(ram, medal_step_));
  r.p2_state = static_cast<int>(u8(ram, player_ + kPlayer2Offset + kStateOffset));
}

bool AchTracker::counts() const {
  // Player 1 alone: what the tracker reads is player 1's, so a credit player 2 plays (alone or beside them) counts
  // for nothing from the frame player 2 is seen in play.
  return p1_seen_ && !p2_seen_;
}

void AchTracker::fire(const char *event, uint64_t frame, std::vector<AchHappening> &out) {
  if (!counts()) return;
  // Once a credit: a second bomb built in it unlocks nothing new.
  if (std::find(fired_.begin(), fired_.end(), event) != fired_.end()) return;
  fired_.emplace_back(event);
  out.push_back({event, 0, 0, frame});
}

void AchTracker::send(uint32_t board, uint32_t value, uint64_t frame, std::vector<AchHappening> &out) const {
  if (!counts()) return;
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
    continues_ = 0;
    fired_.clear();
    credit_miss_ = credit_bomb_ = credit_over_ = cleared_ = false;
    stage_seen_ = true;
    stage_miss_ = stage_bomb_ = false;
    return;
  }
  if (!r.in_credit()) {
    // Out of the credit (back to the title after a clear, or the board's own reset): its score goes if not yet sent.
    if (p.in_credit() && cleared_) credit_done(f, p.score, out);  // the score as the credit was (0 from this frame)
    from_start_ = stage_seen_ = false;
    return;
  }
  if (!p.in_credit()) return;

  // The stage moves on: the one before is cleared (its boss beaten or gone), and the next is followed from its start.
  if (r.counter == p.counter + 1) {
    stage_ends_++;
    stage_end_frame_ = f;
    if (!cleared_) stage_done(p.counter - 1, f, out);
    stage_seen_ = true;
    stage_miss_ = stage_bomb_ = false;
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
    return;  // the lives, bombs and score start again: nothing to compare in this frame
  }
  // The game over: player 1 leaves play with no life left.
  if (p.playing() && r.state == 0) {
    game_overs_++;
    game_over_frame_ = f;
    credit_done(f, r.score, out);
  }
  if (!p.playing() || !r.playing()) return;

  if (r.state == kStateHit && p.state != kStateHit) stage_miss_ = credit_miss_ = true;
  // A bomb: whole bombs go down, or pieces do without making a whole bomb (one without a whole bomb takes the pieces).
  const bool built = r.bombs > p.bombs && r.pieces < p.pieces;
  if (r.bombs < p.bombs || (r.pieces < p.pieces && !built)) stage_bomb_ = credit_bomb_ = true;
  // Built from pieces picked up: in play both frames and no life taken. Coming back after a life lost also adds 20
  // pieces, and their overflow builds one in the frame the lives go down (findings.md); that is not collecting.
  if (built && p.state == kStatePlay && r.state == kStatePlay && r.lives == p.lives) fire("bomb_built", f, out);
  if (r.bombs >= mem_->bomb_top && p.bombs < mem_->bomb_top) fire("bombs_full", f, out);
  if (r.medal >= mem_->medal_1000 && p.medal < mem_->medal_1000) fire("medal_1000", f, out);
  if (r.medal >= mem_->medal_top && p.medal < mem_->medal_top) fire("medal_top", f, out);
  for (size_t i = 0; i < std::size(kScoreMarks); ++i)
    if (r.score >= kScoreMarks[i] && p.score < kScoreMarks[i]) fire(kScoreEvents[i], f, out);

  // A boss beaten: its bonus lands in one frame.
  if (r.score >= p.score + mem_->boss_bonus && !cleared_) {
    bosses_++;
    boss_frame_ = f;
    const int stage = r.counter - 1;
    if (stage >= 1 && stage < mem_->stages) fire(("boss_" + std::to_string(stage)).c_str(), f, out);
    // The last stage's boss ends the game as it falls: its bonus (300,000) is followed by the ending and the title,
    // with no game over (findings.md, "Achievements and leaderboards").
    if (stage >= mem_->stages) stage_done(stage, f, out);
  }
}

void AchTracker::stage_done(int stage, uint64_t frame, std::vector<AchHappening> &out) {
  const bool last = stage >= mem_->stages;
  if (stage < 1) return;
  if (last) {
    cleared_ = true;
    fire("game_clear", frame, out);
  } else {
    fire(("stage_" + std::to_string(stage) + "_clear").c_str(), frame, out);
  }
  if (stage_seen_) {
    if (!stage_miss_) fire("stage_no_miss", frame, out);
    if (!stage_bomb_) fire("stage_no_bomb", frame, out);
    if (!stage_miss_ && !stage_bomb_) fire("stage_clean", frame, out);
  }
  if (now_.lives == 0 && now_.playing()) fire("last_life_clear", frame, out);
  if (now_.medal >= mem_->medal_top) fire("medal_top_clear", frame, out);
  if (!from_start_ || continues_ != 0) return;
  if (stage == 1) fire("one_credit_stage_1", frame, out);
  if (stage == 3) fire("one_credit_stage_3", frame, out);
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
