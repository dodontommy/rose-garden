// Challenges (docs/plans/m5, `challenge-files`): the program's side. The file, the judge and the proof are challenge.h
// (used as they are); the pages ui_challenge.cpp; the state beside practice's, practice_state.h. A challenge is a
// practice start (app_practice.cpp) made on the board that is the same for everyone, judged after each frame of its
// credit; at its end the credit's replay is kept with what the judge said, as its proof, which can be played again.
#include <algorithm>
#include <chrono>
#include <fstream>

#include "app.h"
#include "challenge.h"
#include "challenge_judge.h"
#include "machine_engine.h"
#include "practice_state.h"
#include "replay_check.h"
#include "run_log.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {
namespace {

void warn(const std::string &s) { runlog::warn(s); }

constexpr char kProofExt[] = ".challenge";  // challenge.h, proof_file

// The replay a proof stands beside, from the proof's own name ("{replay}.challenge"), or empty.
std::filesystem::path replay_of_proof(const std::filesystem::path &proof) {
  const std::string name = path_to_utf8(proof.filename());
  const size_t n = sizeof kProofExt - 1;
  if (name.size() <= n || name.compare(name.size() - n, n, kProofExt) != 0) return {};
  return proof.parent_path() / path_from_utf8(name.substr(0, name.size() - n));
}

// The date a replay was recorded, as shown (its head only), or "".
std::string recorded_on(const std::filesystem::path &replay) {
  std::ifstream in(replay, std::ios::binary);
  if (!in) return "";
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  Replay r;
  if (!parse_replay(text, r, true).empty()) return "";
  return shown_date(r.recorded);
}

}  // namespace

std::filesystem::path App::challenges_dir() const { return game_dir(opt_.data, game_id()) / "challenges"; }

bool App::challenge_held() const { return practice_ && practice_->challenge && practice_->challenge_ended; }

void App::challenge_list() {
  if (!game_ || !practice_game(game_id())) return;
  PracticeState &p = practice();
  p.challenges.clear();
  std::error_code ec;
  for (const auto &f : std::filesystem::directory_iterator(challenges_dir(), ec)) {
    std::error_code fe;
    if (!f.is_regular_file(fe)) continue;
    Challenge c;
    if (const std::optional<ChallengeRefusal> r = load_challenge(f.path(), c)) {
      warn("challenge: " + path_to_utf8(f.path().filename()) + " in the folder is refused: " + r->words_en());
      continue;
    }
    if (c.game != game_id()) continue;
    PracticeState::ChallengeFile cf;
    cf.file = f.path();
    cf.c = std::move(c);
    p.challenges.push_back(std::move(cf));
  }
  std::sort(p.challenges.begin(), p.challenges.end(), [](const auto &a, const auto &b) {
    const std::string na = challenge_shown(a.c.name, kNameMost), nb = challenge_shown(b.c.name, kNameMost);
    return na != nb ? na < nb : a.file < b.file;
  });
  // The proofs kept beside the replays: each counts as a try of the challenge it holds (by its check), the newest done
  // one (else the newest) offered to be checked again.
  std::vector<std::string> checks;
  for (const auto &cf : p.challenges) checks.push_back(challenge_check(cf.c));
  std::vector<std::filesystem::path> proofs;
  for (const auto &f : std::filesystem::directory_iterator(replays_dir(opt_.data, game_id()), ec)) {
    const std::filesystem::path replay = replay_of_proof(f.path());
    if (!replay.empty()) proofs.push_back(replay);
  }
  std::sort(proofs.begin(), proofs.end());  // the replays' names begin with when they were recorded
  for (const std::filesystem::path &replay : proofs) {
    ChallengeProof pr;
    if (const std::string e = load_proof(replay, pr); !e.empty()) {
      warn("challenge: the proof beside " + path_to_utf8(replay.filename()) + " is not read: " + e);
      continue;
    }
    const std::string check = challenge_check(pr.challenge);
    for (size_t i = 0; i < p.challenges.size(); ++i) {
      if (checks[i] != check) continue;
      PracticeState::ChallengeFile &cf = p.challenges[i];
      ++cf.tries;
      const bool done = pr.verdict.state == ChallengeState::kDone;
      if (done) {
        cf.done = true;
        cf.proof = replay;
      } else if (!cf.done) {
        cf.proof = replay;
      }
    }
  }
  for (PracticeState::ChallengeFile &cf : p.challenges)
    if (cf.done && !cf.proof.empty()) cf.done_when = recorded_on(cf.proof);
}

void App::challenge_select(const Challenge &c) {
  if (!machine_ || !game_ || !practice_game(game_id())) return;
  if (!(mode_ == Mode::kMenu && ui_->page() == Page::kPractice)) {
    ui_->open(Page::kTitle);
    ui_->push(Page::kPractice);
    practice_open();
  } else {
    challenge_list();
  }
  PracticeChoice ch = ui_->practice_choice();
  ch.tab = 2;
  ui_->set_practice_choice(ch);
  ui_->practice_changed = true;
  const PracticeState &p = *practice_;
  const std::string check = challenge_check(c);
  int at = static_cast<int>(p.challenges.size());  // not among them: Open a challenge file, with the refusal
  for (size_t i = 0; i < p.challenges.size(); ++i)
    if (challenge_check(p.challenges[i].c) == check) at = static_cast<int>(i);
  ui_->set_challenge_selected(at);
}

bool App::challenge_open_file(const std::filesystem::path &file, bool dropped) {
  if (!machine_ || !game_) return false;
  const std::string name = path_to_utf8(file.filename());
  if (!practice_game(game_id())) {
    ui_->toast(ChallengeRefusal{S::kChallengeBadGame, challenge_shown(game_id(), 40)}.words());
    return false;
  }
  PracticeState &p = practice();
  Challenge c;
  const std::optional<ChallengeRefusal> r = load_challenge(file, c);
  std::string refused, refused_en;
  if (r) {
    refused = r->words();
    refused_en = r->words_en();
  } else if (c.game != game_id()) {
    std::string title = c.game;
    for (const GameDesc &g : games())
      if (c.game == g.id) title = japanese() ? g.title_ja : g.title_en;
    refused = format(tr(S::kChallengeOtherGame), {title});
    refused_en = "it is for " + c.game;
  }
  // In play, in the first-start guide or making a challenge, what is open stays open: a toast says what came of it.
  const bool in_play = mode_ == Mode::kGame || (mode_ == Mode::kMenu && ui_->covers_game());
  const bool stay = in_play || (dropped && (!settings_.first_run_done || ui_->page() == Page::kChallengeMake));
  if (!refused.empty()) {
    warn("challenge: " + name + " is refused: " + refused_en);
    p.challenge_refused = refused;
    audio_.ui(UiSound::kLocked);
    if (stay || (dropped && ui_->page() != Page::kPractice)) {
      ui_->toast(refused);
      return false;
    }
    // The page says so in full, where a file is opened.
    challenge_select(Challenge{});
    ui_->set_challenge_selected(static_cast<int>(p.challenges.size()));
    return false;
  }
  // Kept in the folder as the program writes it: what was read, written again (nothing else of the file's is kept).
  std::error_code ec;
  std::filesystem::create_directories(challenges_dir(), ec);
  const std::filesystem::path kept = challenges_dir() / path_from_utf8(challenge_file_name(c));
  {
    std::ofstream out(kept, std::ios::binary | std::ios::trunc);
    out << challenge_text(c);
    out.close();
    if (!out) {
      warn("challenge: " + path_to_utf8(kept) + " could not be written");
      ui_->toast(format(tr(S::kChallengeSaveFailed), {path_to_utf8(kept.filename())}));
      return false;
    }
  }
  runlog::line("challenge opened: " + name + ", kept as " + path_to_utf8(kept.filename()));
  p.challenge_refused.clear();
  audio_.ui(UiSound::kConfirm);
  if (stay) {
    // A credit in play (or the guide, or the maker) is not left for it: the challenge waits on the Practice page.
    challenge_list();
    ui_->toast(tr(S::kChallengeKept));
    return true;
  }
  challenge_select(c);
  return true;
}

void App::challenge_pick_file() { pick(PickFor::kChallenge, -1); }

void App::challenge_start(int index) {
  if (!machine_ || !game_) return;
  PracticeState &p = practice();
  if (index < 0 || index >= static_cast<int>(p.challenges.size())) return;
  // Read again from its file: what starts is what the file holds now.
  Challenge c;
  if (const std::optional<ChallengeRefusal> r = load_challenge(p.challenges[static_cast<size_t>(index)].file, c);
      r || c.game != game_id()) {
    p.challenge_refused = r ? r->words() : ChallengeRefusal{S::kChallengeBadGame, challenge_shown(c.game, 40)}.words();
    warn("challenge: " + path_to_utf8(p.challenges[static_cast<size_t>(index)].file.filename()) + " is refused now");
    challenge_list();
    ui_->set_challenge_selected(static_cast<int>(p.challenges.size()));
    audio_.ui(UiSound::kLocked);
    return;
  }
  runlog::line("challenge: starting \"" + challenge_shown(c.name, kNameMost) + "\" (" + challenge_check(c) + ")");
  practice_start_now(c.start, c);
}

void App::challenge_begin(const Challenge &c) {
  if (!practice_ || !practice_->credit || !machine_) return;
  PracticeState &p = *practice_;
  p.challenge = c;
  p.challenge_ended = false;
  p.proof_replay.clear();
  p.proof_checked = false;
  p.judge.begin(c, p.credit->start_frame);
  p.what = challenge_shown(c.name, kNameMost);
  // The start as made, held against what the challenge sets (practice_start made it so: a difference is a fault).
  if (const std::string d = start_differs(*machine_, c); !d.empty()) warn("challenge: the start differs: " + d);
}

void App::challenge_decided() {
  PracticeState &p = *practice_;
  p.challenge_ended = true;
  const ChallengeVerdict v = p.judge.verdict();
  const bool done = v.state == ChallengeState::kDone;
  runlog::line(std::string("challenge ") + (done ? "done" : "failed") + " (" + why_name(v.why) + ") at frame " +
               std::to_string(v.frame) + ", " + std::to_string(v.played) + " frames played, score " +
               std::to_string(v.score));
  // The try's replay, and beside it the proof: the challenge, where play began, the verdict, the replay's fingerprint
  // as read back from the file.
  const std::filesystem::path before = last_replay_;
  finish_credit();
  p.proof_replay.clear();
  if (last_replay_ != before && !last_replay_.empty()) {
    Replay r;
    if (const std::string e = read_checked_replay(last_replay_, r); !e.empty()) {
      warn("challenge: the replay kept as proof does not read back: " + e);
    } else {
      ChallengeProof pr;
      pr.challenge = *p.challenge;
      pr.start_frame = p.credit ? p.credit->start_frame : 0;
      pr.verdict = v;
      pr.fingerprint = replay_fingerprint(r);
      if (const std::string e2 = save_proof(last_replay_, pr); !e2.empty())
        warn("challenge: " + e2);
      else
        p.proof_replay = last_replay_;
    }
  }
  p.proof_checked = false;
  fast_ = slow_ = stepping_ = false;
  steps_ = 0;
  ahead_shown_ = false;  // the end shows the frame decided on, not a run-ahead's
  mode_ = Mode::kMenu;
  ui_->open(Page::kChallengeEnd);
  input_.release_keys();
  SDL_ShowCursor();
  audio_.ui(UiSound::kConfirm, done ? 1.2f : 0.7f);
}

void App::challenge_save() {
  if (!machine_ || !game_) return;
  // Held to what a stranger's file is held to: written, then read back strictly.
  const Challenge made = ui_->challenge_draft();
  Challenge c;
  if (const std::optional<ChallengeRefusal> r = parse_challenge(challenge_text(made), c)) {
    warn("challenge: the one made is refused: " + r->words_en());
    ui_->toast(format(tr(S::kChallengeSaveFailed), {r->words()}));
    audio_.ui(UiSound::kLocked);
    return;
  }
  std::error_code ec;
  std::filesystem::create_directories(challenges_dir(), ec);
  const std::filesystem::path file = challenges_dir() / path_from_utf8(challenge_file_name(c));
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << challenge_text(c);
  out.close();
  if (!out) {
    warn("challenge: " + path_to_utf8(file) + " could not be written");
    ui_->toast(format(tr(S::kChallengeSaveFailed), {path_to_utf8(file.filename())}));
    audio_.ui(UiSound::kLocked);
    return;
  }
  runlog::line("challenge saved: " + path_to_utf8(file.filename()));
  if (ui_->page() == Page::kChallengeMake) ui_->back();
  challenge_select(c);
  ui_->toast(tr(S::kChallengeSaved));
}

void App::challenge_check_proof(int index) {
  if (!machine_ || !game_) return;
  PracticeState &p = practice();
  if (p.proof_job.valid()) return;  // one at a time
  std::filesystem::path replay;
  if (index < 0)
    replay = p.proof_replay;
  else if (index < static_cast<int>(p.challenges.size()))
    replay = p.challenges[static_cast<size_t>(index)].proof;
  if (replay.empty()) {
    ui_->toast(tr(S::kProofNone));
    audio_.ui(UiSound::kLocked);
    return;
  }
  p.proof_checking = replay;
  p.proof_checked = false;
  p.proof_progress = std::make_shared<std::atomic<float>>(0.0f);
  p.proof_stop = std::make_shared<std::atomic<bool>>(false);
  std::function<void(ibara::Machine &)> engine;
  if (settings_.cpu_engine_auto) engine = [](ibara::Machine &m) { ibara::recomp::use_recompiler(m); };
  p.proof_job = std::async(std::launch::async, [replay, roms = machine_->roms(), engine, prog = p.proof_progress,
                                                stop = p.proof_stop, low = !selftest_mode()] {
    if (low) SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    return check_proof(replay, roms, engine, [prog, stop](float f) {
      *prog = f;
      return !stop->load();
    });
  });
}

bool App::challenge_tick() {
  if (!practice_) return false;
  PracticeState &p = *practice_;
  if (!p.proof_job.valid() || p.proof_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
  p.proof_result = p.proof_job.get();
  p.proof_checked = true;
  p.proof_checked_of = p.proof_checking;
  p.proof_checking.clear();
  runlog::line("challenge: the proof " + path_to_utf8(p.proof_checked_of.filename()) +
               (p.proof_result.held ? " holds: " : " does not hold: ") + p.proof_result.detail);
  audio_.ui(p.proof_result.held ? UiSound::kConfirm : UiSound::kLocked, p.proof_result.held ? 1.2f : 0.8f);
  return true;
}

ChallengeView App::challenge_view() const {
  ChallengeView v;
  if (!game_ || !practice_ || practice_->game_id != game_id()) return v;
  const PracticeState &p = *practice_;
  const PracticeGame *g = practice_game(game_id());
  const int entries = g ? 2 * g->stages : 0;
  for (const PracticeState::ChallengeFile &cf : p.challenges) {
    ChallengeEntryView e;
    e.file = path_to_utf8(cf.file.filename());
    e.c = cf.c;
    e.entry = std::clamp((cf.c.start.stage - 1) * 2 + (cf.c.start.boss ? 1 : 0), 0, std::max(0, entries - 1));
    e.tries = cf.tries;
    e.done = cf.done;
    e.done_when = cf.done_when;
    e.has_proof = !cf.proof.empty();
    v.list.push_back(std::move(e));
  }
  v.refused = p.challenge_refused;
  // A proof's check is shown with what it is of: the challenge selected on the page, or the try just ended.
  std::filesystem::path shown;
  if (p.challenge_ended)
    shown = p.proof_replay;
  else if (const int sel = ui_->challenge_selected(); sel >= 0 && sel < static_cast<int>(p.challenges.size()))
    shown = p.challenges[static_cast<size_t>(sel)].proof;
  v.checking = p.proof_job.valid() && !shown.empty() && p.proof_checking == shown;
  v.check_progress = p.proof_progress ? p.proof_progress->load() : 0.0f;
  v.checked = p.proof_checked && !shown.empty() && p.proof_checked_of == shown;
  v.check_held = p.proof_result.held;
  v.check_words = v.checked ? std::string(tr(p.proof_result.why)) : std::string();
  if (p.challenge && p.active) {
    v.active = true;
    v.c = *p.challenge;
    v.score = p.judge.score();
    v.frames_left = p.judge.frames_left();
    v.bombed = p.judge.bombed();
    v.missed = p.judge.missed();
    v.ended = p.challenge_ended;
    v.verdict = p.judge.verdict();
    v.proof_kept = !p.proof_replay.empty();
  }
  return v;
}

}  // namespace rg
