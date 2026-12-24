// The program's side of practice (app_practice.cpp): the Practice page's jobs (each stage's and boss's picture, the
// ranks of the player's replays, a replay's moments and the picture of one, a start being made) and the practice credit
// in play (its start kept for Start again, its tries and best, the moment's choice after a life lost).
#pragma once
#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "challenge.h"
#include "challenge_judge.h"
#include "practice.h"
#include "practice_view.h"
#include "replay.h"
#include "replay_seek.h"

#if defined(__APPLE__) && defined(__aarch64__)
#include <pthread.h>
#endif

namespace rg {

// The thread it is called on put back to running the recompiler's code. On macOS arm64 that code lives in one MAP_JIT
// mapping whose writing and running are switched for the whole thread (pthread_jit_write_protect_np), and a recompiler
// made, or one letting its blocks go as a state loads (runner/recomp/exec_memory.cpp), leaves its thread switched to
// writing until that board next makes code. Another board on the same thread that then runs a block it made before
// faults (SIGBUS). Called after a recompiled board is made or seeked beside the board behind the menus, which plays on
// the same thread. Running is the thread's state at rest: making code switches to writing itself first. Elsewhere a
// board's code memory is protected page by page, its own alone, and this does nothing.
inline void jit_run_here() {
#if defined(__APPLE__) && defined(__aarch64__)
  pthread_jit_write_protect_np(1);
#endif
}

// What the pictures' worker shares with the program: the pictures made (each entry's, upright 240 x 320; empty: it
// could not be made), and the asks to stop and to wait while a start is made.
struct PracticePictures {
  std::atomic<bool> stop{false};
  std::atomic<bool> hold{false};
  std::atomic<bool> done{false};
  std::mutex mutex;
  std::vector<std::pair<int, std::vector<uint32_t>>> made;
};

// The moments worth taking over at, with their words and times (the credit's start, stages, bosses, lives lost,
// bombs, extends, continues): `moments` as replay_seek.h finds them.
std::vector<PracticeMomentView> practice_moments(const std::vector<Moment> &moments);

struct PracticeState {
  ~PracticeState();
  // Its workers asked to stop (a start being made, and a stage start the pictures' worker is in, cannot be: they run
  // out), and whether any is still at work.
  void stop_all();
  bool busy() const;
  // Pictures' workers asked to stop while in a stage start, let run out rather than waited for as the page opens
  // again (joined by practice_tick once done, or at the end).
  std::vector<std::pair<std::shared_ptr<PracticePictures>, std::thread>> pictures_retired;
  void join_retired_pictures(bool all);

  const PracticeGame *game = nullptr;
  std::string game_id;
  // The board practice powers on, fixed the first time the page opens for this game in this run (its clock and
  // EEPROM are part of what the kept starts are kept by: PracticeKeep).
  PracticeBoard board;
  bool board_set = false;
  bool choice_loaded = false;  // the choice remembered for this game was given to the page

  // The page.
  bool page = false;
  std::vector<PracticeEntryView> entries;  // the textures are owned here
  uint32_t rank_top = 0xFFFFFF;
  std::shared_ptr<PracticePictures> pictures;
  std::thread pictures_thread;
  RankFile ranks;
  int rank_replays = 0;
  std::future<RankFile> ranks_job;
  std::shared_ptr<std::atomic<bool>> ranks_stop;

  // From your own run.
  std::vector<ReplayEntry> replays;  // the player's own, newest first (not practice credits)
  SDL_Texture *replay_tex = nullptr;
  int replay_tex_for = -1;
  int open = -1;  // the replay whose moments are listed
  Replay open_replay;
  std::unique_ptr<ReplaySeek> seek;
  size_t moments_seen = 0;
  std::vector<Moment> moments_raw;
  std::vector<PracticeMomentView> moments;
  std::string run_problem;
  uint64_t want_moment = 0;  // the moment taken over last, selected once this replay's moments hold it (0: none)
  // The moment selected, as the board shows it there: a board of the replay's, seeked on a worker.
  std::unique_ptr<ibara::Machine> preview;
  std::unique_ptr<ReplayPlayer> preview_player;
  uint64_t preview_at = 0;  // the frame the preview board is at (0: none)
  std::future<bool> preview_job;
  uint64_t preview_job_frame = 0;
  SDL_Texture *moment_tex = nullptr;
  uint64_t moment_tex_for = 0;
  // What the page showed of the moment and what the board taken over held (the pictures' sums; the self-test
  // compares them).
  uint64_t moment_sum = 0, taken_sum = 0;

  // A start being made.
  std::future<std::string> start_job;
  std::unique_ptr<PracticeCredit> making;
  PracticeReport report;
  PracticeSetup making_setup;
  std::string making_what;
  float start_t0 = 0;
  bool cancelled = false;
  std::optional<PracticeSetup> pending;  // asked for while a start let go was still being made
  PracticeKeep keep;
  int kept_bosses = 0;
  std::string problem;

  // In practice.
  bool active = false;
  std::unique_ptr<PracticeCredit> credit;
  std::string what;
  int tries = 0;
  long long best = -1;
  MomentWatch watch;
  std::vector<Moment> watched;
  float prompt_until = 0;
  // What the last start was (the self-test reads them): its setup (a start from a stage or boss), or the frame taken
  // over at (from a replay), and how long it took.
  std::optional<PracticeSetup> last_setup;
  uint64_t last_take_over = 0;
  PracticeReport last_report;
  double last_seconds = 0;

  // Challenges (app_challenge.cpp): the game's challenges folder as read, with the proofs kept of each.
  struct ChallengeFile {
    std::filesystem::path file;
    Challenge c;
    int tries = 0;
    bool done = false;
    std::string done_when;
    std::filesystem::path proof;  // the newest proof's replay (a done one first), or empty
  };
  std::vector<ChallengeFile> challenges;
  std::string challenge_refused;  // the last file refused, in words
  // A start being made is a challenge's; the credit in play is one, judged frame by frame, and how it ended.
  std::optional<Challenge> challenge_making, challenge_pending;
  std::optional<Challenge> challenge;
  ChallengeJudge judge;
  bool challenge_ended = false;
  std::filesystem::path proof_replay;  // the try's replay kept as proof, or empty
  // A proof checked again on a worker: its replay, how far, the result.
  std::future<ProofCheck> proof_job;
  std::shared_ptr<std::atomic<float>> proof_progress;
  std::shared_ptr<std::atomic<bool>> proof_stop;
  std::filesystem::path proof_checking;
  bool proof_checked = false;
  std::filesystem::path proof_checked_of;
  ProofCheck proof_result;
};

}  // namespace rg
