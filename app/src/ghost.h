// A ghost: another run of the same game shown beside the player's, in step with it (the engine; nothing here draws).
//
// From a replay, a track of player 1's ship: its place in every board frame of the credit, whether it is on, hit,
// coming back or out, the frames a bomb is set off, the shot held, the score, and the marks that keep two runs in step:
// each stage's start and each boss's (or mid-boss's) coming and end, counted in the game's own frames (its frame
// counter, which stands still in slowdown). docs/notes/findings.md, "The ghost".
//
// The track is made on a worker thread (GhostJob): the replay played on a board of its own from its power-on, as the
// replay list plays it, and kept beside the replay:
//
//   {data}/<game id>/replays/<game id>-YYYYMMDD-HHMMSS.ghost
//
// A versioned binary file with a CRC-32, deflated: 0.5 to 1.5 bytes a board frame in the self-test's credits (7 to 15
// KB for a three-to-four-minute credit, under 350 KB for an hour at the worst of them), at most kGhostMaxFrames frames
// (an hour) and kGhostMaxFile (1 MiB, refused above). It holds
// no game data (places, states and scores the program read, no byte of the ROM set or of the board's memory) and can be
// shared: every number in it is checked before use, as it may come from a stranger, and a file that is damaged, from a
// newer version or for another game is refused with words that say which.
//
// Following (GhostFollower): given the present credit after each of its board frames, where the ghost is now. At each
// mark the present passes, the ghost is put at its own same mark, so a run that was faster or slower somewhere does
// not drift away; between marks both go on by the game's frames. When the ghost reached the present's next mark
// earlier (it beat this boss sooner, or met it sooner), it goes on along its own run past it and says so (kAhead) until
// the present gets there too. At each mark: the difference in score, and in the game's frames from the credit's start.
//
// It only reads the machines: nothing here presses a button or writes memory, and a credit with a ghost is no less
// plain (not Casual).
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "boss_watch.h"
#include "machine.h"

namespace rg {

struct GadgetMemory;
struct Replay;

constexpr uint32_t kGhostFormat = 1;
constexpr uint32_t kGhostMaxFrames = 60 * 60 * 60;  // board frames a track holds at the most: an hour of play
constexpr size_t kGhostMaxFile = 1u << 20;          // a file larger than this is refused unread
constexpr uint32_t kGhostMaxMarks = 4096, kGhostMaxScores = kGhostMaxFrames;
// A credit is over once the board has been out of the stages this many frames: longer than any moment inside a credit
// where the stage reads as none (Pink Sweets' stage byte reads 0xFF for a frame as a stage is set up).
// GUESS: two seconds; nothing in a credit but its end leaves the stages that long (findings.md, "The ghost").
constexpr uint32_t kGhostOutFrames = 120;
// A place, in the game's own whole pixels, kept inside this range (and refused outside it in a file).
constexpr int kGhostPlaceMin = -2048, kGhostPlaceMax = 2047;

// Player 1's ship in a frame.
enum class GhostShip : uint8_t { kOut = 0, kOn = 1, kHit = 2, kBack = 3 };

// Where the game keeps what a track is made of (findings.md, "The ghost"), beside the gadgets' table (gadgets.h).
struct GhostMemory {
  const char *game;
  uint32_t up = 0, across = 0;  // in player 1's block: the ship's place, 16.16 (up from the playfield's foot; across)
  uint32_t pan = 0;             // 16.16: the playfield's across at the screen's left edge (it is wider than the screen)
  int stages = 0;               // stages in a credit
};
const GhostMemory *ghost_memory(std::string_view game_id);

// One board frame of the credit.
struct GhostFrame {
  int16_t across = 0, up = 0;  // the ship's place in the playfield, whole pixels
  GhostShip ship = GhostShip::kOut;
  bool bomb = false;   // a bomb set off in this frame (Pink Sweets: the full shield let go as the rose)
  bool shot = false;   // the shot held, as the game received it
  uint8_t advance = 0;  // the game's frame counter moved on by this much in this frame (0 in slowdown; at most 3)
  bool operator==(const GhostFrame &) const = default;
};

// The score from frame `frame` of the track on.
struct GhostScore {
  uint32_t frame = 0, score = 0;
  bool operator==(const GhostScore &) const = default;
};

enum class GhostMarkKind : uint8_t { kStage = 0, kBossComes = 1, kBossEnds = 2 };
struct GhostMark {
  GhostMarkKind kind = GhostMarkKind::kStage;
  uint8_t stage = 1;  // from 1
  uint8_t boss = 0;   // the boss's number in its stage, from 1 (mid-bosses count); 0 for a stage's start
  bool beaten = false;  // an end: its health ran out (else it left, or the game emptied its slots)
  uint32_t frame = 0;   // the track's board frame it came in (from 0)
  uint32_t at = 0;      // the game's frames from the track's start to it
  uint32_t score = 0;   // the score after that frame
  // The same mark of another run of the same game.
  bool same_place(const GhostMark &o) const { return kind == o.kind && stage == o.stage && boss == o.boss; }
  bool operator==(const GhostMark &) const = default;
};

struct GhostTrack {
  std::string game;  // GameDesc::id
  // The replay it was made from: its length and what its board held after its last frame (Replay::end_ram/picture).
  uint64_t replay_frames = 0;
  uint32_t replay_ram = 0, replay_picture = 0;
  uint64_t first_frame = 0;  // the replay's board frame the track's frame 0 is (the first stage's start)
  bool cut = false;          // the credit went on past kGhostMaxFrames: the track stops there
  std::vector<GhostFrame> frames;
  std::vector<GhostScore> scores;  // frame 0 first, then each change, in order
  std::vector<GhostMark> marks;    // in order; the first is stage 1's start at frame 0

  // Built from `frames` (by the recorder and by the reader): the game's frames from the track's start at each frame.
  std::vector<uint32_t> at;
  void index();
  uint32_t score_at(uint32_t frame) const;
  // The frame `held` board frames after the first one at game frame `game_at` (the last frame there at most); the
  // frames' count when the track ends before it.
  uint32_t frame_at(uint32_t game_at, uint32_t held) const;
  bool same(const GhostTrack &o) const;
};

// A frame read from a board (the same reading makes a track and follows the present).
struct GhostSample {
  GhostFrame frame;
  uint32_t counter = 0;  // the game's frame counter
  int stage = 0;         // 1 to the game's stages while a stage is played; 0 otherwise
  bool in_play = false;  // player 1 on, hit or coming back
  uint32_t score = 0;
  int pan = 0;           // the playfield's across at the screen's left edge, whole pixels
  // Read for the bomb's rule.
  int bombs = 0, pieces = 0, charge = 0;
};

// Reads a board after each of its frames and finds the marks: the same code for a track and for the present.
//
// A credit is followed from a stage's start: its beginning (stage 1 after a while out of the stages: the title, the
// ship select), or, on a board taken up inside a credit, the next stage's. It is over once the board has been out of
// the stages for kGhostOutFrames (a game over not continued, the ending). Then the present's next credit is followed
// afresh, from nothing; a track (`keep`) is its replay's first credit alone.
class GhostRecorder {
 public:
  // `keep`: keep every frame (a track); else only the marks and the score (the present).
  void reset(std::string_view game_id, bool keep);
  bool known() const { return mem_ != nullptr; }
  // After each board frame, from power-on (or a state loaded: the credit then counts from the next stage's start).
  void frame(const ibara::Machine &m);

  const GhostSample &sample() const { return now_; }
  bool started() const { return started_; }  // a credit is followed (or was, when over)
  bool over() const { return over_; }        // it has ended (out of the stages this long)
  uint32_t credit() const { return credit_; }  // credits followed since the reset: a new one starts everything again
  bool from_start() const { return from_start_; }  // this one was seen from its beginning (its times are known)
  uint64_t first_frame() const { return first_frame_; }
  uint32_t frames() const { return frames_; }     // the credit's board frames so far
  uint32_t game_at() const { return game_at_; }   // its game frames so far
  uint32_t held() const { return held_; }         // board frames since the game's counter last moved on
  const std::vector<GhostMark> &marks() const { return marks_; }
  bool in_boss() const { return boss_.state() == BossWatch::State::kHere; }
  const GhostTrack &track() const { return track_; }  // `keep`: the frames so far (end() trims and indexes it)
  // The credit's end, or the replay's: the track as it stands.
  GhostTrack finish();

 private:
  GhostSample read(const ibara::Machine &m) const;
  void add_mark(GhostMarkKind kind, bool beaten);
  // A credit followed from this frame: everything of the one before forgotten.
  void begin(const ibara::Machine &m, bool from_start);

  const GadgetMemory *gmem_ = nullptr;
  const GhostMemory *mem_ = nullptr;
  std::string game_;
  bool keep_ = false;
  bool have_ = false, started_ = false, over_ = false, from_start_ = false;
  GhostSample now_, prev_;
  BossWatch boss_;
  int stage_ = 0, boss_number_ = 0;
  uint32_t credit_ = 0;
  uint64_t first_frame_ = 0;
  uint32_t frames_ = 0, game_at_ = 0, held_ = 0, last_in_credit_ = 0;
  uint32_t out_for_ = 0;  // board frames out of the stages, up to this one
  std::vector<GhostMark> marks_;
  GhostTrack track_;
};

// The file's bytes, and a track read back from them. `expect_game`: the game it must be for (empty: any). Returns an
// error text in the player's language, or an empty string.
std::string ghost_bytes(const GhostTrack &t);
std::string parse_ghost(const std::string &bytes, std::string_view expect_game, GhostTrack &out);
// Why a file is refused, as a code: the self-test holds the words to it.
enum class GhostProblem { kNone, kUnreadable, kNotGhost, kTooNew, kDamaged, kOtherGame };
GhostProblem ghost_problem(const std::string &bytes, std::string_view expect_game, GhostTrack *out = nullptr);
std::string ghost_problem_text(GhostProblem p, std::string_view file_game, std::string_view expect_game);

// Beside a replay: its .ghost.
std::filesystem::path ghost_file(const std::filesystem::path &replay_file);
std::string save_ghost(const std::filesystem::path &file, const GhostTrack &t);
std::string load_ghost(const std::filesystem::path &file, std::string_view expect_game, GhostTrack &out);

// Plays a replay on a board of its own and makes the track of its first credit (a replay holds a session: what came
// after that credit's end is not in it). `stop` is looked at every frame. Returns an error text, or
// an empty string with the track in `out`. The board plays it as recorded (the replay's clock, EEPROM and CPU timing,
// on the recompiler where the system allows); a replay that does not end on its recorded work RAM and picture made a
// different run here, and gives no track.
// `roms` (some 140 MB) becomes the board's.
std::string make_ghost(ibara::Roms roms, const Replay &r, GhostTrack &out, const std::atomic<bool> *stop = nullptr);

// make_ghost on a worker thread, the track saved beside the replay.
class GhostJob {
 public:
  GhostJob() = default;
  GhostJob(const GhostJob &) = delete;
  GhostJob &operator=(const GhostJob &) = delete;
  ~GhostJob();
  // Reads the replay and starts, on a board of its own with `roms` (the player's own board keeps its: pass a copy).
  // False (with `problem()` saying why) when the replay cannot be read.
  bool start(ibara::Roms roms, const std::filesystem::path &replay_file);
  bool running() const { return thread_.joinable() && !done_.load(); }
  bool done() const { return done_.load(); }
  // Waits for it. The track (when no problem) and where it was saved.
  void wait();
  void cancel();
  const std::string &problem() const { return problem_; }
  const GhostTrack &track() const { return track_; }
  const std::filesystem::path &file() const { return file_; }
  double seconds() const { return seconds_; }

 private:
  std::thread thread_;
  std::atomic<bool> done_{false}, stop_{false};
  std::string problem_;
  GhostTrack track_;
  std::filesystem::path file_;
  double seconds_ = 0;
};

// Where the ghost is, after a board frame of the present credit.
struct GhostNow {
  enum class Relation {
    kWaiting,   // no credit yet in the present (or followed from a state, before its next stage's start)
    kTogether,  // in the same stretch: the same stage, and both in its boss or both not
    kAhead,     // the ghost already passed the present's next mark: it met (or ended) this stretch's boss sooner
    kOver,      // the ghost's run ended before this point, or never came to it
  };
  Relation relation = Relation::kWaiting;
  uint32_t frame = 0;   // the track's frame shown
  GhostFrame ship;      // the ghost's ship there
  int x = 0, y = 0;     // on the present's screen, upright pixels (240 x 320): its place less the present's pan
  bool on_screen = false;  // inside the 240 x 320 picture
  bool bombing = false;    // a bomb set off within kBombShown of the game's frames
  bool present_in_boss = false, ghost_in_boss = false;
  uint32_t ahead_by = 0;   // kAhead: the game's frames since the ghost passed that mark
  uint32_t score = 0;      // the ghost's score there
  int64_t difference = 0;  // the present's score less the ghost's
  static constexpr uint32_t kBombShown = 120;
};

// The present at a mark, against the ghost at the same.
struct GhostSplit {
  GhostMark mark;          // the present's
  bool ghost_has = false;  // the ghost came to it
  GhostMark ghost;
  int64_t score_difference = 0;  // the present's score less the ghost's, there
  // The present's game frames from the credit's start less the ghost's (negative: the present was sooner). Only when
  // the present was followed from its first stage's start (`timed`).
  bool timed = false;
  int64_t frames_difference = 0;
};

class GhostFollower {
 public:
  // A new present board (power-on, a replay's, a state loaded), against `track` (null: none).
  void reset(std::string_view game_id, std::shared_ptr<const GhostTrack> track);
  // After each board frame of the present.
  void frame(const ibara::Machine &m);
  const GhostNow &now() const { return now_; }
  const std::vector<GhostSplit> &splits() const { return splits_; }
  const GhostRecorder &present() const { return present_; }

 private:
  void place();
  std::shared_ptr<const GhostTrack> track_;
  GhostRecorder present_;
  GhostNow now_;
  std::vector<GhostSplit> splits_;
  size_t marks_seen_ = 0;
  uint32_t credit_ = 0;   // the present's credit the marks seen are of (GhostRecorder::credit)
  int ghost_mark_ = -1;   // the track's mark matched to the present's last
};

}  // namespace rg
