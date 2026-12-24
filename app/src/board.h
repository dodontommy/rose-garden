// The replay board (docs/notes/findings.md, "The replay board"): players share replays through a small web service
// made elsewhere. This is the program's side of it, with no screen: share a replay, open one by its code, list a
// game's runs, remove one's own. Each request runs on a thread of its own (BoardJob), can be cancelled, has a time
// limit, and its answer is taken when ready; every way it can fail is told apart (BoardProblem) in words of both
// languages.
//
// Where the board is: asked of https://raw.githubusercontent.com/dodontommy/rose-garden/main/board.json when the board
// is first used in a session (never at start), {"format": 1, "url": "https://...", "message": ""}; an empty url means
// it is switched off, and the message (plain text, at most 200 characters) says why. The environment variable
// ROSEGARDEN_BOARD names it instead when set (there alone http://127.0.0.1:PORT is allowed: a board on this computer).
//
// The protocol, version 1: JSON in UTF-8 over HTTPS, no cookies, no redirects followed, User-Agent
// RoseGarden/<version>. Errors are {"error": "<word>"}.
//   POST /v1/runs {"format":1,"game","name","version","replay"}  201 {"code","delete_key"}; 400 bad_request,
//        403 name_blocked, 409 already_shared (with "code"), 413 too_big, 429 too_many, 503 closed
//   GET /v1/runs/CODE  200 {"code","game","name","state","listed","score","stage","continues","frames","shared",
//        "replay"}; 404 not_found
//   GET /v1/games/GAME/top?page=N and /new?page=N  200 {"runs":[those without "replay"],"more":bool}, 20 a page
//   DELETE /v1/runs/CODE, header X-Delete-Key  204; 403 wrong_key, 404 not_found
// `replay` is the replay file's text (without its `recorded` line), zlib-deflated, in base64: at most 256 KiB deflated
// and 4 MiB of text.
//
// All that comes from the board is from strangers: an answer's size and a replay's unpacked length are limited before
// memory is taken, every number and text is bounded, a replay goes through a strict reading (strict_replay), and
// nothing from an answer becomes a path or a link. Nothing is sent before a share is asked for.
//
// Kept in the data folder:
//   {data}/<game id>/board/shared.json   the runs this player shared: code, delete key, name, when (own replays)
//   {data}/<game id>/board/runs/         runs fetched from the board, apart from the player's own replays: never
//                                        their best run, best pace or records (those read replays/ and their credits)
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "http.h"
#include "replay.h"

namespace rg {

// What the board's address is asked of, and the protocol's limits.
constexpr const char *kBoardConfigUrl = "https://raw.githubusercontent.com/dodontommy/rose-garden/main/board.json";
constexpr const char *kBoardEnv = "ROSEGARDEN_BOARD";
constexpr size_t kBoardMaxDeflated = 256u * 1024;        // a replay deflated, at most
constexpr size_t kBoardMaxText = 4u * 1024 * 1024;       // a replay's text, at most
constexpr size_t kBoardMaxMessage = 200;                 // board.json's message, in characters
constexpr int kBoardPageSize = 20;
constexpr int kBoardMaxPage = 10000;
constexpr const char *kBoardCodeAlphabet = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
constexpr size_t kBoardCodeLength = 8;
constexpr size_t kBoardMaxName = 12;
// The strict reading's limits: six hours of frames (at 60.024 a second), presses, and a practice credit's writes.
constexpr uint64_t kBoardMaxFrames = 6ull * 3600 * 60024 / 1000;
// (80,000 presses: what 4 MiB of replay text holds at most, written as the program writes it, is a little more.)
constexpr size_t kBoardMaxPresses = 80000;
constexpr size_t kBoardMaxPokes = 4096, kBoardMaxPokeBytes = 1024, kBoardMaxPokeTotal = 64u * 1024;

// Every way a request can end, told apart for the screen (board_problem_text).
enum class BoardProblem {
  kNone,
  kOffline,       // no answer: no network, the name not found, refused, TLS failed
  kNoTransport,   // this system has no way to ask (no libcurl)
  kTimedOut,      // no answer within the time limit
  kCancelled,
  kSwitchedOff,   // board.json has no address (its message says why)
  kNewerFormat,   // board.json or the board speaks a later version than this program
  kBadAddress,    // board.json's or ROSEGARDEN_BOARD's address is not one the program asks
  kBadRequest,    // 400 bad_request
  kNameBlocked,   // 403 name_blocked
  kAlreadyShared, // 409 already_shared (the run's code comes with it)
  kTooBig,        // 413 too_big
  kTooMany,       // 429 too_many
  kClosed,        // 503 closed
  kNotFound,      // 404 not_found
  kWrongKey,      // 403 wrong_key
  kServerError,   // another error from the board (5xx, a word not known)
  kNonsense,      // an answer that is not the protocol's
  kBadCode,       // the code given is not a code (nothing asked)
  kBadName,       // the name given is not a name (nothing asked)
  kReplayTooBig,  // the replay is too long to share (nothing asked)
  kBadReplay,     // the replay the board gave cannot be unpacked or is not one this program plays safely
  kOtherGame,     // the board answered with another game's run than was asked
};
constexpr int kBoardProblems = static_cast<int>(BoardProblem::kOtherGame) + 1;
// In the language in use, and its name for the log ("offline", "name_blocked").
std::string board_problem_text(BoardProblem p);
const char *board_problem_name(BoardProblem p);

// A code as the player may type it (lower case, spaces or dashes anywhere), as the board writes it; null when it is not
// eight of the alphabet's characters.
std::optional<std::string> board_code(std::string_view typed);
// "ABCD-EFGH", for the screen.
std::string board_code_shown(std::string_view code);
// A name: 1 to 12 printable ASCII characters, no space at either end.
bool board_name_ok(std::string_view name);

// The text shared of a replay: its file's text without its `recorded` line (written from what was read, so nothing
// else of the file goes either).
std::string board_shared_text(const Replay &r);
// That text deflated (zlib) and in base64; null when the text is longer than kBoardMaxText or deflates to more than
// kBoardMaxDeflated.
std::optional<std::string> board_pack(std::string_view text);
// Back: kNone and the text, or kBadReplay (not base64, too long before or after unpacking, damaged).
BoardProblem board_unpack(std::string_view packed, std::string &text);
// The strict reading of a stranger's replay: parse_replay, then a known game, 1 to kBoardMaxFrames frames, no more than
// kBoardMaxPresses presses (each let go inside the run, none overlapping another of its button), pokes into work RAM
// alone and limited in count and size, and every text bounded. Returns why not, or "".
std::string strict_replay(std::string_view text, Replay &out);

// A run as the board tells it.
struct BoardRun {
  std::string code, game, name;
  std::string state;  // "waiting", "checked" or "failed"
  bool listed = false;
  // Known once checked.
  std::optional<long long> score;
  std::optional<int> stage, continues;
  std::optional<uint64_t> frames;
  std::string shared;  // the day, "2026-12-23"
  // GET /v1/runs/CODE alone: the replay, read strictly.
  std::string replay_text;
  Replay replay;
};

enum class BoardList { kTop, kNew };

struct BoardResult {
  BoardProblem problem = BoardProblem::kNone;
  std::string message;           // kSwitchedOff: board.json's message, plain text, cut to 200 characters
  std::string code, delete_key;  // share: the run's; kAlreadyShared: its code
  BoardRun run;                  // open
  std::vector<BoardRun> runs;    // list
  bool more = false;             // list: a page after this one
  int status = 0;                // the HTTP status the board answered with, for the log
  bool ok() const { return problem == BoardProblem::kNone; }
};

// One request under way. Movable; dropping it cancels it.
class BoardJob {
 public:
  BoardJob() = default;
  BoardJob(BoardJob &&) noexcept = default;
  BoardJob &operator=(BoardJob &&other) noexcept;
  BoardJob(const BoardJob &) = delete;
  BoardJob &operator=(const BoardJob &) = delete;
  ~BoardJob() { cancel(); }

  // Something was asked and not yet taken.
  bool active() const { return s_ != nullptr; }
  // Still waiting for its answer (false once it is in, out of time or cancelled).
  bool running() const;
  // Stops it: the request ends as soon as it can, and take() answers kCancelled.
  void cancel();
  // Once the answer is in (or the time limit passed: kTimedOut), the result, once. Empty while it is under way.
  std::optional<BoardResult> take();

 private:
  friend class Board;
  struct Shared;
  std::shared_ptr<Shared> s_;
};

// The board as this session knows it: its address once asked, and the requests. Requests may run side by side.
class Board {
 public:
  // `transport`: how requests go (http::fetch unless given: the self-test gives a stand-in). `address`: the board's
  // address as ROSEGARDEN_BOARD gives it (plain HTTP to 127.0.0.1 allowed), read from the environment when not given
  // and `read_env`; with neither, board.json is asked.
  explicit Board(http::Transport transport = {}, std::optional<std::string> address = std::nullopt,
                 bool read_env = true);
  void set_time_limit(std::chrono::milliseconds limit);  // each request's, from its start (default 20 s)

  BoardJob share(const std::string &game, const std::string &name, const Replay &replay);
  BoardJob open(std::string_view typed_code);
  BoardJob list(const std::string &game, BoardList which, int page);
  BoardJob remove(std::string_view code, const std::string &delete_key);

  // The address in use once one was had ("" before).
  std::string address() const;

  struct Session;  // board.cpp's own

 private:
  using Work = std::function<BoardResult(Session &, const std::atomic<bool> &)>;
  static BoardJob finished(BoardResult r);  // a job answered at once (nothing asked)
  static BoardJob start(const std::shared_ptr<Session> &session, Work work);
  std::shared_ptr<Session> s_;
};

// The request's answer read as the protocol says (for the jobs and the self-test): each takes the answer's status and
// body.
BoardResult board_read_config(const http::Response &a, std::string &address);
BoardResult board_read_share(const http::Response &a);
BoardResult board_read_run(const http::Response &a, const std::string &code);
BoardResult board_read_list(const http::Response &a, const std::string &game);
BoardResult board_read_remove(const http::Response &a);
// A request's body for a share.
std::string board_share_body(const std::string &game, const std::string &name, const std::string &packed);

// The data folder's records.
struct SharedRun {
  std::string code, delete_key, name;
  std::string replay;  // the own replay's file name in replays/ (no folder)
  std::string shared;  // local time it was shared, "YYYY-MM-DDTHH:MM:SS"
};
std::filesystem::path board_dir(const std::filesystem::path &data, const std::string &game);
std::filesystem::path shared_runs_file(const std::filesystem::path &data, const std::string &game);
// The runs shared from this data folder for the game; an unreadable file reads as none (`problem` says why).
std::vector<SharedRun> load_shared_runs(const std::filesystem::path &data, const std::string &game,
                                        std::string &problem);
// Adds one (replacing one of the same code) or drops one. Return an error text, or "". Neither writes over a file
// that could not be read: remembering sets it aside first as shared-damaged-<time>.json (its keys kept for a person
// to recover) and fails if it cannot; forgetting leaves it and says why.
std::string remember_shared_run(const std::filesystem::path &data, const std::string &game, const SharedRun &run);
std::string forget_shared_run(const std::filesystem::path &data, const std::string &game, const std::string &code);

// A run fetched from the board, kept in {data}/<game>/board/runs/ under a name of the program's own (the time it was
// kept), its replay written from the strict reading and what the board said of it beside it (.json). `written`: the
// replay's file. Returns an error text, or "".
std::filesystem::path fetched_runs_dir(const std::filesystem::path &data, const std::string &game);
std::string keep_fetched_run(const std::filesystem::path &data, const BoardRun &run, std::filesystem::path &written);
struct FetchedRun {
  std::filesystem::path file;
  BoardRun run;  // what the board said (no replay)
  std::string problem;
};
std::vector<FetchedRun> list_fetched_runs(const std::filesystem::path &data, const std::string &game);

}  // namespace rg
