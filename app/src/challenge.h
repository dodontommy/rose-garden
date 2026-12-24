// Challenges (docs/plans/m5, `challenge-files`): a practice start with rules, shared as a small file. Nothing here
// draws: the file, its strict reading, the judge that follows a credit frame by frame, and the proof (the credit's
// replay, kept with what the judge said) checked again by playing it.
//
// The file, plain UTF-8 text, a key a line (docs/notes/findings.md, "Challenges"):
//
//   # A RoseGarden challenge. Open it from the Practice page, or drop it on the window.
//   challenge = 1
//   game = "ibara"
//   name = "No bombs on the second boss"
//   text = "This boss, this rank, no bombs."
//   stage = 2
//   boss = true
//   lives = 2
//   bombs = 1
//   ...                              the start's values, only those the game has (practice.h, PracticeGame::has)
//   rank = "C00000"
//   goal = "boss"                    "boss" (the stage's boss beaten), "stage" (the next stage reached), "score"
//   rules = ["no-bombs", "no-miss", "score 2000000", "time 120", "same-ship", "same-shot"]
//   check = "0123456789abcdef"
//
// It holds the game's id, the start's numbers and the rules, never game data nor anything of the player's (no EEPROM,
// no clock, no path, no replay). `check` is the first 16 hex digits of the SHA-256 of the canonical text of the rest
// (challenge_canonical): any change to a value is caught, while spaces and comments are not part of it.
//
// A file comes from strangers: it is read strictly (parse_challenge). It must be at most kChallengeFileMost bytes of
// UTF-8 with no NUL; every line a comment, blank, or `key = value` with a key known once; every value of its kind and
// within what the game allows; a newer format and an unknown rule are refused in words, as is anything else. The name
// and the line of text are kept as written (the check is over them) and shown through challenge_shown: plain text,
// control characters taken out, cut to kNameMost and kTextMost characters.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "machine.h"
#include "practice.h"
#include "replay.h"
#include "strings.h"

namespace rg {

struct GadgetMemory;  // gadgets.h

constexpr int kChallengeFormat = 1;
constexpr size_t kChallengeFileMost = 8192;
constexpr size_t kNameMost = 40, kTextMost = 120;  // characters shown
constexpr long long kChallengeScoreMost = 999999990;
constexpr int kChallengeSecondsMost = 3600;
// The extension the program writes; any file is read by what it holds, not by its name.
constexpr const char *kChallengeExt = ".rgchallenge";

enum class ChallengeGoal { kBoss, kStage, kScore };
const char *goal_name(ChallengeGoal g);  // "boss", "stage", "score"

struct Challenge {
  std::string game;        // GameDesc::id
  std::string name, text;  // as written (challenge_shown shows them)
  PracticeSetup start;     // the place and the values set (only those the game has)
  ChallengeGoal goal = ChallengeGoal::kBoss;
  bool no_bombs = false, no_miss = false;
  bool same_ship = false;  // the ship (and its custom type) of the start, throughout
  bool same_shot = false;  // Ibara: the options' type of the start, throughout (another type taken breaks it)
  long long score = 0;     // the score to reach (0: none): with the goal "score" the goal itself, else by the goal
  int seconds = 0;         // the goal within this many seconds of play (0: no limit)
};

// The file's text, and the canonical text the check is over (the same without the comment and the check line).
std::string challenge_text(const Challenge &c);
std::string challenge_canonical(const Challenge &c);
std::string challenge_check(const Challenge &c);  // 16 hex digits
// The file a challenge is kept as in a folder: its name made safe and short, and the check, so two differ.
std::string challenge_file_name(const Challenge &c);

// Why a file was refused: the words (strings.h) and what they name, shown as plain text.
struct ChallengeRefusal {
  S why = S::kChallengeBadNotOne;
  std::string what;  // the value, key, rule or game named (already cut and made plain), or ""
  std::string words() const;     // in the language shown
  std::string words_en() const;  // in English, for the log
};

// Reads a challenge strictly. `out` is filled only when nothing is refused.
std::optional<ChallengeRefusal> parse_challenge(std::string_view text, Challenge &out);
// The same from a file (too big, missing or unreadable is refused in words too).
std::optional<ChallengeRefusal> load_challenge(const std::filesystem::path &file, Challenge &out);
// Whether `text` looks like a challenge at all (its first key is `challenge`): a file dropped on the window that does
// not is left to the other readers of dropped files.
bool looks_like_challenge(std::string_view text);
// A file dropped on the window meant as a challenge: named .rgchallenge (any case), or its first 4 KB looking like one.
bool challenge_file_like(const std::filesystem::path &file);

// Text as the menus show it: control characters and line breaks taken out (a run of them becomes one space), spaces
// at the ends trimmed, and cut to `most` characters with an ellipsis.
std::string challenge_shown(std::string_view text, size_t most);

// The rules in the order they are listed (the goal first), each as the menus name them.
enum class ChallengeRule { kGoal, kScore, kTime, kNoBombs, kNoMiss, kSameShip, kSameShot };
std::vector<ChallengeRule> challenge_rules(const Challenge &c);

// --- The judge -------------------------------------------------------------------------------------------------------

enum class ChallengeState { kPlaying, kDone, kFailed };
// What ended it: the goal reached, or the rule broken (or the credit ended before the goal).
enum class ChallengeWhy { kNone, kGoal, kBomb, kLifeLost, kTime, kScoreShort, kGameOver, kBossGone, kShip, kShot };
const char *why_name(ChallengeWhy w);  // "goal", "bomb", "life-lost"...

struct ChallengeVerdict {
  ChallengeState state = ChallengeState::kPlaying;
  ChallengeWhy why = ChallengeWhy::kNone;
  uint64_t frame = 0;       // the board's frame it was decided after (Machine::frame())
  uint64_t played = 0;      // frames of play from the start to there
  long long score = 0;      // player 1's score then
  int value = 0;            // what broke it, where it says (the ship or type held)
  bool operator==(const ChallengeVerdict &) const = default;
};

// The judge itself, ChallengeJudge, is in challenge_judge.h (it follows MomentWatch's moments).

// The frames a limit in seconds gives (at the board's 60.024 frames a second, rounded down).
uint64_t challenge_frames(int seconds);

// --- The proof -------------------------------------------------------------------------------------------------------

// Beside a challenge's replay, `{replay}.challenge`: the challenge as its file holds it, the frame the player took over
// after, the verdict, and the replay's fingerprint (replay_check.h) so a changed replay is seen before it is played.
struct ChallengeProof {
  Challenge challenge;
  uint64_t start_frame = 0;
  ChallengeVerdict verdict;
  std::string fingerprint;
};
std::filesystem::path proof_file(const std::filesystem::path &replay_file);
std::string proof_text(const ChallengeProof &p);
// Strict as parse_challenge is; returns why not, in English, or "".
std::string parse_proof(std::string_view text, ChallengeProof &out);
std::string save_proof(const std::filesystem::path &replay_file, const ChallengeProof &p);
std::string load_proof(const std::filesystem::path &replay_file, ChallengeProof &out);

// A proof checked again: the replay read strictly, its fingerprint, then played from power-on on a board of its own,
// the board at the start held against what the challenge sets, the judge run on it, and its end held against what the
// replay says. `held` true when all of it agrees.
struct ProofCheck {
  bool held = false;
  ChallengeVerdict verdict;  // what the judge said this time
  S why = S::kProofHolds;    // in words (strings.h)
  std::string detail;        // for the log and the self-test, in English
};
ProofCheck check_proof(const std::filesystem::path &replay_file, const ibara::Roms &roms,
                       const std::function<void(ibara::Machine &)> &engine = {},
                       const std::function<bool(float)> &progress = {});

// The board at a challenge's start holds what the challenge sets (the values, ship and custom type, the stage): the
// first difference in English, or "".
std::string start_differs(const ibara::Machine &m, const Challenge &c);

// The board a challenge's start is made on: the same for everyone (a factory-fresh EEPROM, a fixed clock), so a file
// starts the same credit on any computer.
PracticeBoard challenge_board(const ibara::Roms &roms, ibara::Machine::CpuTiming timing,
                              const std::function<void(ibara::Machine &)> &engine);

}  // namespace rg
