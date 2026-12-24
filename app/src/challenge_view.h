// What the menus are told of challenges (challenge.h): the Practice page's Challenges tab, the page that makes one, the
// plate in play and the page at its end. The program's side is app_challenge.cpp, the pages ui_challenge.cpp.
#pragma once
#include <string>
#include <vector>

#include "challenge.h"

namespace rg {

// One challenge as the Challenges tab lists it.
struct ChallengeEntryView {
  std::string file;       // its file's name in the challenges folder
  Challenge c;            // as read (its name and line shown through challenge_shown)
  int entry = 0;          // its place among the Practice page's entries: (stage - 1) * 2, + 1 for a boss
  int tries = 0;          // its proofs kept, done or failed
  bool done = false;      // one of them is done
  std::string done_when;  // the newest done proof's date, as shown
  bool has_proof = false;  // a proof is kept (the newest is checked)
};

struct ChallengeView {
  std::vector<ChallengeEntryView> list;
  std::string refused;  // the last file refused, in words; empty: none
  // A proof being checked (its replay played again), and the last result.
  bool checking = false;
  float check_progress = 0;
  bool checked = false, check_held = false;
  std::string check_words;
  // In play.
  bool active = false;
  Challenge c;
  long long score = 0;
  long long frames_left = -1;  // -1: no limit
  bool bombed = false, missed = false;
  // Its end, over the frozen game.
  bool ended = false;
  ChallengeVerdict verdict;
  bool proof_kept = false;
};

// A challenge's words, in the language shown (ui_challenge.cpp): its place ("Stage 2 boss"), each rule, and what
// ended a try.
std::string challenge_rule_words(const Challenge &c, ChallengeRule r);
std::string challenge_why_words(const Challenge &c, const ChallengeVerdict &v);

}  // namespace rg
