// The judge of a challenge (challenge.h), apart from it because it follows MomentWatch's moments (replay_seek.h), which
// the menus' headers do not include.
#pragma once
#include <cstdint>
#include <vector>

#include "challenge.h"
#include "replay_seek.h"

namespace rg {

// Follows a challenge's credit after each board frame from its start, and decides it the frame it is decided: the goal
// reached with every rule kept is done; a rule broken, the time run out, or the credit gone on past what the goal asks
// (its boss gone, a game over, the next stage with the score short) is failed. Once decided it stays so.
class ChallengeJudge {
 public:
  // `start_frame`: the board's frame the player takes over after (PracticeCredit::start_frame).
  void begin(const Challenge &c, uint64_t start_frame);
  // After each board frame of the credit: the moments of that frame (MomentWatch, fed from the same board).
  void after_frame(const ibara::Machine &m, const std::vector<Moment> &moments);
  const ChallengeVerdict &verdict() const { return v_; }
  bool decided() const { return v_.state != ChallengeState::kPlaying; }
  // While it plays: the frames played, the score, the time left in frames (-1: no limit), and what has happened.
  uint64_t played() const { return played_; }
  long long score() const { return score_; }
  long long frames_left() const;
  bool bombed() const { return bombs_ > 0; }
  bool missed() const { return misses_ > 0; }

 private:
  void decide(ChallengeState s, ChallengeWhy w, const ibara::Machine &m, int value = 0);
  Challenge c_;
  const PracticeGame *g_ = nullptr;
  const GadgetMemory *gm_ = nullptr;
  uint64_t start_ = 0, played_ = 0;
  long long score_ = 0;
  int bombs_ = 0, misses_ = 0;
  bool boss_came_ = false;
  ChallengeVerdict v_;
};

}  // namespace rg
