#include "board.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <thread>

#include "file_replace.h"
#include "games.h"
#include "json.h"
#include "miniz.h"
#include "strings.h"
#include "update.h"
#include "utf8.h"

namespace rg {
namespace {

using Clock = std::chrono::steady_clock;
using Outcome = http::Response::Outcome;
using T = json::Value::Type;

// The most an answer may hold: a run's replay at its largest in base64 and the rest of its answer; a page of runs;
// anything else (an error, board.json, a share's code).
constexpr size_t kMaxPacked = (kBoardMaxDeflated + 2) / 3 * 4;
constexpr size_t kMaxRunAnswer = kMaxPacked + 8192;
constexpr size_t kMaxListAnswer = 64u * 1024;
constexpr size_t kMaxSmallAnswer = 8192;
constexpr size_t kMaxDeleteKey = 128;
constexpr long long kMaxScore = 99'999'999'999LL;
constexpr int kMaxStage = 99, kMaxContinues = 9999;

// ---------------------------------------------------------------------------------------------------------------
// Small pieces

std::string json_quoted(std::string_view s) {
  std::string out = "\"";
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += ch;
    } else if (c < 0x20) {
      char u[8];
      std::snprintf(u, sizeof u, "\\u%04x", c);
      out += u;
    } else {
      out += ch;
    }
  }
  return out + "\"";
}

bool key_char(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

bool delete_key_ok(std::string_view k) {
  return !k.empty() && k.size() <= kMaxDeleteKey && std::all_of(k.begin(), k.end(), key_char);
}

bool printable_ascii(std::string_view s) {
  return std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c <= 0x7e; });
}

// A whole number in [lo, hi] (JSON numbers are doubles; every bound here is well inside their exact range).
bool whole(const json::Value *v, long long lo, long long hi, long long &out) {
  if (!v || !v->is(T::kNumber) || !std::isfinite(v->number) || std::floor(v->number) != v->number) return false;
  if (v->number < static_cast<double>(lo) || v->number > static_cast<double>(hi)) return false;
  out = static_cast<long long>(v->number);
  return true;
}

bool day_ok(std::string_view d) {
  if (d.size() != 10 || d[4] != '-' || d[7] != '-') return false;
  for (size_t i : {0, 1, 2, 3, 5, 6, 8, 9})
    if (d[i] < '0' || d[i] > '9') return false;
  const int month = (d[5] - '0') * 10 + (d[6] - '0'), day = (d[8] - '0') * 10 + (d[9] - '0');
  return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

// board.json's message as plain text: whole code points, no control characters (each a space), at most 200.
std::string plain_message(std::string_view s) {
  std::string out;
  size_t count = 0;
  for (size_t i = 0; i < s.size() && count < kBoardMaxMessage;) {
    char32_t cp = next_code_point(s, i);
    if (cp < 0x20 || (cp >= 0x7f && cp < 0xa0) || cp == 0x2028 || cp == 0x2029 || (cp >= 0x202a && cp <= 0x202e) ||
        (cp >= 0x2066 && cp <= 0x2069))
      cp = ' ';
    out += utf8_of(cp);
    ++count;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  while (!out.empty() && out.front() == ' ') out.erase(out.begin());
  return out;
}

const char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64(const std::vector<uint8_t> &d) {
  std::string out;
  out.reserve((d.size() + 2) / 3 * 4);
  for (size_t i = 0; i < d.size(); i += 3) {
    const uint32_t n = static_cast<uint32_t>(d[i]) << 16 | (i + 1 < d.size() ? static_cast<uint32_t>(d[i + 1]) << 8 : 0) |
                       (i + 2 < d.size() ? d[i + 2] : 0);
    out += kBase64[n >> 18 & 63];
    out += kBase64[n >> 12 & 63];
    out += i + 1 < d.size() ? kBase64[n >> 6 & 63] : '=';
    out += i + 2 < d.size() ? kBase64[n & 63] : '=';
  }
  return out;
}

bool unbase64(std::string_view s, std::vector<uint8_t> &out) {
  out.clear();
  if (s.empty() || s.size() % 4 != 0) return false;
  out.reserve(s.size() / 4 * 3);
  for (size_t i = 0; i < s.size(); i += 4) {
    uint32_t n = 0;
    int pad = 0;
    for (size_t k = 0; k < 4; ++k) {
      const char c = s[i + k];
      int v = -1;
      if (c >= 'A' && c <= 'Z') v = c - 'A';
      else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
      else if (c >= '0' && c <= '9') v = c - '0' + 52;
      else if (c == '+') v = 62;
      else if (c == '/') v = 63;
      else if (c == '=' && i + 4 == s.size() && k >= 2) v = 0, ++pad;
      if (v < 0 || (pad && c != '=')) return false;
      n = n << 6 | static_cast<uint32_t>(v);
    }
    out.push_back(static_cast<uint8_t>(n >> 16));
    if (pad < 2) out.push_back(static_cast<uint8_t>(n >> 8));
    if (pad < 1) out.push_back(static_cast<uint8_t>(n));
  }
  return true;
}

std::string write_file(const std::filesystem::path &path, const std::string &text) {
  std::filesystem::path temp = path;
  temp += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (!out) return format(tr(S::kIoCannotWrite), {path_to_utf8(temp)});
  }
  std::error_code ec;
  replace_file(temp, path, ec);
  if (ec) return format(tr(S::kIoCannotReplace), {path_to_utf8(path), ec.message()});
  return {};
}

bool read_small_file(const std::filesystem::path &p, std::string &out, size_t limit) {
  std::error_code ec;
  const uintmax_t size = std::filesystem::file_size(p, ec);
  if (ec || size > limit) return false;
  std::ifstream in(p, std::ios::binary);
  if (!in) return false;
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Answers

BoardResult problem(BoardProblem p, int status = 0) {
  BoardResult r;
  r.problem = p;
  r.status = status;
  return r;
}

BoardProblem from_outcome(Outcome o) {
  switch (o) {
    case Outcome::kAnswered: return BoardProblem::kNone;
    case Outcome::kOffline: return BoardProblem::kOffline;
    case Outcome::kNoTransport: return BoardProblem::kNoTransport;
    case Outcome::kTimedOut: return BoardProblem::kTimedOut;
    case Outcome::kTooBig: return BoardProblem::kNonsense;  // no answer of the protocol's is so long
    case Outcome::kCancelled: return BoardProblem::kCancelled;
    case Outcome::kBadUrl: return BoardProblem::kBadAddress;
  }
  return BoardProblem::kOffline;
}

struct Word {
  const char *word;
  int status;
  BoardProblem problem;
};
constexpr Word kWords[] = {
    {"bad_request", 400, BoardProblem::kBadRequest}, {"name_blocked", 403, BoardProblem::kNameBlocked},
    {"already_shared", 409, BoardProblem::kAlreadyShared}, {"too_big", 413, BoardProblem::kTooBig},
    {"too_many", 429, BoardProblem::kTooMany}, {"closed", 503, BoardProblem::kClosed},
    {"not_found", 404, BoardProblem::kNotFound}, {"wrong_key", 403, BoardProblem::kWrongKey},
};

// An answer that is not the request's success: the error word it names (at the status the protocol gives it, and one
// this request can have), else by its status.
BoardResult error_answer(const http::Response &a, std::initializer_list<BoardProblem> possible) {
  std::string err;
  const std::optional<json::Value> v = a.body.size() <= kMaxSmallAnswer ? json::parse(a.body, err) : std::nullopt;
  if (v && v->is(T::kObject))
    if (const json::Value *w = v->get("error"); w && w->is(T::kString))
      for (const Word &k : kWords)
        if (w->string == k.word) {
          const bool here = std::find(possible.begin(), possible.end(), k.problem) != possible.end() ||
                            k.problem == BoardProblem::kBadRequest || k.problem == BoardProblem::kTooMany ||
                            k.problem == BoardProblem::kClosed;
          if (k.status != a.status || !here) return problem(BoardProblem::kNonsense, a.status);
          BoardResult r = problem(k.problem, a.status);
          if (k.problem == BoardProblem::kAlreadyShared) {
            const std::optional<std::string> code = board_code(v->str("code"));
            if (!code || *code != v->str("code")) return problem(BoardProblem::kNonsense, a.status);
            r.code = *code;
          }
          return r;
        }
  return problem(a.status >= 500 && a.status <= 599 ? BoardProblem::kServerError : BoardProblem::kNonsense, a.status);
}

std::optional<json::Value> object_of(const http::Response &a, size_t limit) {
  if (a.body.size() > limit) return std::nullopt;
  std::string err;
  std::optional<json::Value> v = json::parse(a.body, err);
  if (!v || !v->is(T::kObject)) return std::nullopt;
  return v;
}

// A run as an answer gives it (`with_replay`: the replay too, read strictly). False when anything is not as the
// protocol says, `bad_replay` set when it was the replay.
bool read_run(const json::Value &v, bool with_replay, BoardRun &out, bool &bad_replay) {
  bad_replay = false;
  if (!v.is(T::kObject)) return false;
  BoardRun r;
  const json::Value *code = v.get("code"), *game = v.get("game"), *name = v.get("name"), *state = v.get("state"),
                    *listed = v.get("listed"), *shared = v.get("shared");
  if (!code || !code->is(T::kString) || code->string.size() != kBoardCodeLength) return false;
  const std::optional<std::string> c = board_code(code->string);
  if (!c || *c != code->string) return false;
  r.code = *c;
  if (!game || !game->is(T::kString) || !game_by_id(game->string)) return false;
  r.game = game_by_id(game->string)->id;  // the table's own id
  if (!name || !name->is(T::kString) || !board_name_ok(name->string)) return false;
  r.name = name->string;
  if (!state || !state->is(T::kString) ||
      (state->string != "waiting" && state->string != "checked" && state->string != "failed"))
    return false;
  r.state = state->string;
  if (!listed || !listed->is(T::kBool)) return false;
  r.listed = listed->boolean;
  if (!shared || !shared->is(T::kString) || !day_ok(shared->string)) return false;
  r.shared = shared->string;
  const json::Value *score = v.get("score"), *stage = v.get("stage"), *cont = v.get("continues"),
                    *frames = v.get("frames");
  if (r.state == "checked") {
    long long s = 0, st = 0, co = 0, fr = 0;
    if (!whole(score, 0, kMaxScore, s) || !whole(stage, 0, kMaxStage, st) || !whole(cont, 0, kMaxContinues, co) ||
        !whole(frames, 0, static_cast<long long>(kBoardMaxFrames), fr))
      return false;
    r.score = s;
    r.stage = static_cast<int>(st);
    r.continues = static_cast<int>(co);
    r.frames = static_cast<uint64_t>(fr);
  } else {
    for (const json::Value *n : {score, stage, cont, frames})
      if (n && !n->is(T::kNull)) return false;
  }
  if (with_replay) {
    const json::Value *replay = v.get("replay");
    if (!replay || !replay->is(T::kString)) return false;
    bad_replay = true;
    if (board_unpack(replay->string, r.replay_text) != BoardProblem::kNone) return false;
    if (!strict_replay(r.replay_text, r.replay).empty()) return false;
    bad_replay = false;
  }
  out = std::move(r);
  return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Files

std::string runs_json(const std::vector<SharedRun> &runs) {
  std::string o = "{\"format\": 1, \"runs\": [";
  for (size_t i = 0; i < runs.size(); ++i) {
    const SharedRun &r = runs[i];
    o += i ? ",\n  " : "\n  ";
    o += "{\"code\": " + json_quoted(r.code) + ", \"delete_key\": " + json_quoted(r.delete_key) +
         ", \"name\": " + json_quoted(r.name) + ", \"replay\": " + json_quoted(r.replay) +
         ", \"shared\": " + json_quoted(r.shared) + "}";
  }
  return o + (runs.empty() ? "]}\n" : "\n]}\n");
}

std::string run_json(const BoardRun &r, const std::string &kept) {
  auto num = [](const auto &v) { return v ? std::to_string(*v) : std::string("null"); };
  return "{\"code\": " + json_quoted(r.code) + ", \"game\": " + json_quoted(r.game) + ", \"name\": " +
         json_quoted(r.name) + ", \"state\": " + json_quoted(r.state) + ", \"listed\": " +
         (r.listed ? "true" : "false") + ", \"score\": " + num(r.score) + ", \"stage\": " + num(r.stage) +
         ", \"continues\": " + num(r.continues) + ", \"frames\": " + num(r.frames) + ", \"shared\": " +
         json_quoted(r.shared) + ", \"kept\": " + json_quoted(kept) + "}\n";
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Words

std::string board_problem_text(BoardProblem p) {
  switch (p) {
    case BoardProblem::kNone: return {};
    case BoardProblem::kOffline: return tr(S::kBoardOffline);
    case BoardProblem::kNoTransport: return tr(S::kBoardNoTransport);
    case BoardProblem::kTimedOut: return tr(S::kBoardTimedOut);
    case BoardProblem::kCancelled: return tr(S::kBoardCancelled);
    case BoardProblem::kSwitchedOff: return tr(S::kBoardSwitchedOff);
    case BoardProblem::kNewerFormat: return tr(S::kBoardNewerFormat);
    case BoardProblem::kBadAddress: return tr(S::kBoardBadAddress);
    case BoardProblem::kBadRequest: return tr(S::kBoardBadRequest);
    case BoardProblem::kNameBlocked: return tr(S::kBoardNameBlocked);
    case BoardProblem::kAlreadyShared: return tr(S::kBoardAlreadyShared);
    case BoardProblem::kTooBig: return tr(S::kBoardTooBig);
    case BoardProblem::kTooMany: return tr(S::kBoardTooMany);
    case BoardProblem::kClosed: return tr(S::kBoardClosed);
    case BoardProblem::kNotFound: return tr(S::kBoardNotFound);
    case BoardProblem::kWrongKey: return tr(S::kBoardWrongKey);
    case BoardProblem::kServerError: return tr(S::kBoardServerError);
    case BoardProblem::kNonsense: return tr(S::kBoardNonsense);
    case BoardProblem::kBadCode: return tr(S::kBoardBadCode);
    case BoardProblem::kBadName: return tr(S::kBoardBadName);
    case BoardProblem::kReplayTooBig: return tr(S::kBoardReplayTooBig);
    case BoardProblem::kBadReplay: return tr(S::kBoardBadReplay);
    case BoardProblem::kOtherGame: return tr(S::kBoardOtherGame);
  }
  return tr(S::kBoardNonsense);
}

const char *board_problem_name(BoardProblem p) {
  static const char *const names[kBoardProblems] = {
      "none",         "offline",  "no_transport", "timed_out", "cancelled",   "switched_off",
      "newer_format", "bad_address", "bad_request", "name_blocked", "already_shared", "too_big",
      "too_many",     "closed",   "not_found",    "wrong_key", "server_error", "nonsense",
      "bad_code",     "bad_name", "replay_too_big", "bad_replay", "other_game"};
  const int i = static_cast<int>(p);
  return i >= 0 && i < kBoardProblems ? names[i] : "?";
}

// ---------------------------------------------------------------------------------------------------------------
// Codes, names, replays

std::optional<std::string> board_code(std::string_view typed) {
  if (typed.size() > 64) return std::nullopt;
  std::string code;
  const std::string_view alphabet = kBoardCodeAlphabet;
  for (char c : typed) {
    if (c == ' ' || c == '-') continue;
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (alphabet.find(c) == std::string_view::npos) return std::nullopt;
    code += c;
    if (code.size() > kBoardCodeLength) return std::nullopt;
  }
  if (code.size() != kBoardCodeLength) return std::nullopt;
  return code;
}

std::string board_code_shown(std::string_view code) {
  if (code.size() != kBoardCodeLength) return std::string(code);
  return std::string(code.substr(0, 4)) + "-" + std::string(code.substr(4));
}

bool board_name_ok(std::string_view name) {
  return !name.empty() && name.size() <= kBoardMaxName && printable_ascii(name) && name.front() != ' ' &&
         name.back() != ' ';
}

std::string board_shared_text(const Replay &r) {
  Replay shared = r;
  shared.recorded.clear();
  return replay_text(shared, false);
}

std::optional<std::string> board_pack(std::string_view text) {
  if (text.empty() || text.size() > kBoardMaxText) return std::nullopt;
  mz_ulong size = mz_compressBound(static_cast<mz_ulong>(text.size()));
  std::vector<uint8_t> z(size);
  if (mz_compress2(z.data(), &size, reinterpret_cast<const unsigned char *>(text.data()),
                   static_cast<mz_ulong>(text.size()), MZ_BEST_COMPRESSION) != MZ_OK)
    return std::nullopt;
  if (size > kBoardMaxDeflated) return std::nullopt;
  z.resize(size);
  return base64(z);
}

BoardProblem board_unpack(std::string_view packed, std::string &text) {
  text.clear();
  // The sizes before any memory is taken: the base64 no longer than the most deflated, the text as it unpacks.
  if (packed.size() > kMaxPacked) return BoardProblem::kBadReplay;
  std::vector<uint8_t> z;
  if (!unbase64(packed, z) || z.size() > kBoardMaxDeflated) return BoardProblem::kBadReplay;
  tinfl_decompressor d;
  tinfl_init(&d);
  std::vector<uint8_t> window(TINFL_LZ_DICT_SIZE);
  size_t in_at = 0, out_at = 0;
  for (;;) {
    size_t in_size = z.size() - in_at, out_size = window.size() - out_at;
    const tinfl_status st =
        tinfl_decompress(&d, z.data() + in_at, &in_size, window.data(), window.data() + out_at, &out_size,
                         TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_COMPUTE_ADLER32);
    in_at += in_size;
    if (text.size() + out_size > kBoardMaxText) {
      text.clear();
      return BoardProblem::kBadReplay;
    }
    text.append(reinterpret_cast<const char *>(window.data() + out_at), out_size);
    out_at = (out_at + out_size) & (TINFL_LZ_DICT_SIZE - 1);
    if (st == TINFL_STATUS_DONE) break;
    if (st != TINFL_STATUS_HAS_MORE_OUTPUT) {  // damaged, cut short, or a checksum that does not hold
      text.clear();
      return BoardProblem::kBadReplay;
    }
  }
  if (in_at != z.size() || text.empty()) {  // something after the stream
    text.clear();
    return BoardProblem::kBadReplay;
  }
  return BoardProblem::kNone;
}

std::string strict_replay(std::string_view text, Replay &out) {
  out = Replay{};
  if (text.empty()) return "it is empty";
  if (text.size() > kBoardMaxText) return "it is longer than 4 MiB";
  for (const char c : text)
    if (static_cast<unsigned char>(c) < 0x20 && c != '\n' && c != '\r' && c != '\t') return "it holds a control character";
  Replay r;
  if (std::string e = parse_replay(std::string(text), r, false); !e.empty()) return e;
  const GameDesc *g = game_by_id(r.game);
  if (!g) return "it is of no game this program knows";
  r.game = g->id;
  if (r.frames == 0 || r.frames > kBoardMaxFrames) return "its length is outside one frame to six hours";
  for (const uint64_t at : r.down_at)
    if (at) return "a press in it is never let go";
  if (r.inputs.size() > kBoardMaxPresses) return "it holds more presses than a run can";
  for (const ReplayInput &in : r.inputs)
    if (in.frame == 0 || in.hold == 0 || in.hold > r.frames || in.frame > r.frames + 1 - in.hold)
      return "a press in it lies outside its frames";
  std::vector<ReplayInput> by_button = r.inputs;
  std::sort(by_button.begin(), by_button.end(), [](const ReplayInput &a, const ReplayInput &b) {
    return a.button != b.button ? a.button < b.button : a.frame < b.frame;
  });
  for (size_t i = 1; i < by_button.size(); ++i)
    if (by_button[i].button == by_button[i - 1].button &&
        by_button[i].frame < by_button[i - 1].frame + by_button[i - 1].hold)
      return "two presses of one button overlap";
  if (r.pokes.size() > kBoardMaxPokes) return "it writes to memory more often than a practice credit can";
  size_t total = 0;
  for (const ReplayPoke &p : r.pokes) {
    if (p.bytes.empty() || p.bytes.size() > kBoardMaxPokeBytes || p.frame > r.frames)
      return "a write to memory in it is out of bounds";
    total += p.bytes.size();
    // parse_pokes holds each inside work RAM.
    if (p.address < ibara::Machine::kWorkRamBase ||
        p.address - ibara::Machine::kWorkRamBase + p.bytes.size() > ibara::Machine::kWorkRamSize)
      return "a write to memory in it is outside work RAM";
  }
  if (total > kBoardMaxPokeTotal) return "it writes more memory than a practice credit can";
  if (r.stage.size() > 40 || !printable_ascii(r.stage)) return "its stage's name is not one a game shows";
  if (r.recorded.size() > 32 || !printable_ascii(r.recorded)) return "its time is not a time";
  if (r.practice.size() > 200) return "its practice note is too long";
  for (size_t i = 0; i < r.practice.size();) {
    const char32_t cp = next_code_point(r.practice, i);
    if (cp == 0xFFFD || cp < 0x20 || cp == 0x7f) return "its practice note is not plain text";
  }
  if (r.score < -1 || r.score > kMaxScore) return "its score is out of bounds";
  if (r.clock.year < 2000 || r.clock.year > 2099) return "its clock is outside the years the board's clock holds";
  out = std::move(r);
  return {};
}

// ---------------------------------------------------------------------------------------------------------------
// Reading answers

BoardResult board_read_config(const http::Response &a, std::string &address) {
  address.clear();
  if (a.outcome != Outcome::kAnswered) return problem(from_outcome(a.outcome));
  if (a.status != 200) return problem(a.status >= 500 ? BoardProblem::kServerError : BoardProblem::kOffline, a.status);
  const std::optional<json::Value> v = object_of(a, kMaxSmallAnswer);
  long long format = 0;
  if (!v || !whole(v->get("format"), 0, 1'000'000, format)) return problem(BoardProblem::kNonsense, a.status);
  if (format > 1) return problem(BoardProblem::kNewerFormat, a.status);
  if (format != 1) return problem(BoardProblem::kNonsense, a.status);
  const json::Value *url = v->get("url"), *message = v->get("message");
  if (!url || !url->is(T::kString) || (message && !message->is(T::kString) && !message->is(T::kNull)))
    return problem(BoardProblem::kNonsense, a.status);
  if (url->string.empty()) {
    BoardResult r = problem(BoardProblem::kSwitchedOff, a.status);
    if (message && message->is(T::kString)) r.message = plain_message(message->string);
    return r;
  }
  const std::optional<http::Url> u = http::parse_url(url->string, false);
  if (!u || !u->query.empty()) return problem(BoardProblem::kBadAddress, a.status);  // the paths go after it
  address = http::url_text(*u);
  BoardResult r;
  r.status = a.status;
  return r;
}

BoardResult board_read_share(const http::Response &a) {
  if (a.outcome != Outcome::kAnswered) return problem(from_outcome(a.outcome));
  if (a.status != 201)
    return error_answer(a, {BoardProblem::kNameBlocked, BoardProblem::kAlreadyShared, BoardProblem::kTooBig});
  const std::optional<json::Value> v = object_of(a, kMaxSmallAnswer);
  if (!v) return problem(BoardProblem::kNonsense, a.status);
  const std::string code = v->str("code"), key = v->str("delete_key");
  const std::optional<std::string> c = board_code(code);
  if (!c || *c != code || !delete_key_ok(key)) return problem(BoardProblem::kNonsense, a.status);
  BoardResult r;
  r.status = a.status;
  r.code = *c;
  r.delete_key = key;
  return r;
}

BoardResult board_read_run(const http::Response &a, const std::string &code) {
  if (a.outcome != Outcome::kAnswered) return problem(from_outcome(a.outcome));
  if (a.status != 200) return error_answer(a, {BoardProblem::kNotFound});
  const std::optional<json::Value> v = object_of(a, kMaxRunAnswer);
  if (!v) return problem(BoardProblem::kNonsense, a.status);
  BoardResult r;
  r.status = a.status;
  bool bad_replay = false;
  if (!read_run(*v, true, r.run, bad_replay))
    return problem(bad_replay ? BoardProblem::kBadReplay : BoardProblem::kNonsense, a.status);
  if (r.run.code != code) return problem(BoardProblem::kNonsense, a.status);
  if (r.run.replay.game != r.run.game) return problem(BoardProblem::kOtherGame, a.status);
  return r;
}

BoardResult board_read_list(const http::Response &a, const std::string &game) {
  if (a.outcome != Outcome::kAnswered) return problem(from_outcome(a.outcome));
  if (a.status != 200) return error_answer(a, {BoardProblem::kNotFound});
  const std::optional<json::Value> v = object_of(a, kMaxListAnswer);
  if (!v) return problem(BoardProblem::kNonsense, a.status);
  const json::Value *runs = v->get("runs"), *more = v->get("more");
  if (!runs || !runs->is(T::kArray) || runs->array.size() > static_cast<size_t>(kBoardPageSize) || !more ||
      !more->is(T::kBool))
    return problem(BoardProblem::kNonsense, a.status);
  BoardResult r;
  r.status = a.status;
  r.more = more->boolean;
  for (const json::Value &e : runs->array) {
    BoardRun run;
    bool bad_replay = false;
    if (!read_run(e, false, run, bad_replay)) return problem(BoardProblem::kNonsense, a.status);
    if (run.game != game) return problem(BoardProblem::kOtherGame, a.status);
    r.runs.push_back(std::move(run));
  }
  return r;
}

BoardResult board_read_remove(const http::Response &a) {
  if (a.outcome != Outcome::kAnswered) return problem(from_outcome(a.outcome));
  if (a.status != 204) return error_answer(a, {BoardProblem::kWrongKey, BoardProblem::kNotFound});
  BoardResult r;
  r.status = a.status;
  return r;
}

std::string board_share_body(const std::string &game, const std::string &name, const std::string &packed) {
  return "{\"format\":1,\"game\":" + json_quoted(game) + ",\"name\":" + json_quoted(name) +
         ",\"version\":" + json_quoted(program_version()) + ",\"replay\":" + json_quoted(packed) + "}";
}

// ---------------------------------------------------------------------------------------------------------------
// Jobs

struct BoardJob::Shared {
  std::mutex m;
  bool done = false;
  BoardResult result;
  std::atomic<bool> cancel{false};
  Clock::time_point deadline;
};

BoardJob &BoardJob::operator=(BoardJob &&other) noexcept {
  if (this != &other) {
    cancel();
    s_ = std::move(other.s_);
  }
  return *this;
}

bool BoardJob::running() const {
  if (!s_) return false;
  std::lock_guard<std::mutex> lock(s_->m);
  return !s_->done && !s_->cancel.load() && Clock::now() <= s_->deadline;
}

void BoardJob::cancel() {
  if (s_) s_->cancel.store(true);
}

std::optional<BoardResult> BoardJob::take() {
  if (!s_) return std::nullopt;
  const std::shared_ptr<Shared> s = s_;
  std::lock_guard<std::mutex> lock(s->m);
  BoardResult r;
  if (s->cancel.load() && !s->done) {
    r.problem = BoardProblem::kCancelled;
  } else if (s->done) {
    r = std::move(s->result);
    if (s->cancel.load() && r.ok()) r = problem(BoardProblem::kCancelled);
  } else if (Clock::now() > s->deadline) {
    s->cancel.store(true);  // the request stops as soon as it can; its answer is no longer waited for
    r.problem = BoardProblem::kTimedOut;
  } else {
    return std::nullopt;
  }
  s_.reset();  // taken once
  return r;
}

struct Board::Session {
  http::Transport transport;
  std::optional<std::string> env;
  std::mutex m;
  std::string address;  // once had
  std::chrono::milliseconds limit{20000};
};

Board::Board(http::Transport transport, std::optional<std::string> address, bool read_env)
    : s_(std::make_shared<Session>()) {
  s_->transport = transport ? std::move(transport) : http::Transport(http::fetch);
  if (address) {
    s_->env = std::move(address);
  } else if (const char *e = read_env ? SDL_getenv(kBoardEnv) : nullptr; e && *e) {
    s_->env = std::string(e);
  }
}

void Board::set_time_limit(std::chrono::milliseconds limit) {
  std::lock_guard<std::mutex> lock(s_->m);
  s_->limit = limit;
}

std::string Board::address() const {
  std::lock_guard<std::mutex> lock(s_->m);
  return s_->address;
}

namespace {

// A request to the board: the session's transport, this program's headers, the time limit.
http::Response ask(Board::Session &s, http::Request q, const std::atomic<bool> &cancel) {
  std::chrono::milliseconds limit;
  {
    std::lock_guard<std::mutex> lock(s.m);
    limit = s.limit;
  }
  const int seconds = static_cast<int>(std::max<long long>(1, (limit.count() + 999) / 1000));
  q.follow_redirects = false;
  q.total_seconds = seconds;
  q.connect_seconds = std::min(seconds, 10);
  q.receive_seconds = seconds;
  q.cancel = &cancel;
  q.headers.insert(q.headers.begin(), {"Accept", "application/json"});
  return s.transport(q);
}

// The board's address: ROSEGARDEN_BOARD's, else the one this session had, else board.json's.
BoardResult resolve(Board::Session &s, const std::atomic<bool> &cancel, std::string &address) {
  if (s.env) {
    const std::optional<http::Url> u = http::parse_url(*s.env, true);
    if (!u || !u->query.empty()) return problem(BoardProblem::kBadAddress);
    address = http::url_text(*u);
  } else {
    {
      std::lock_guard<std::mutex> lock(s.m);
      address = s.address;
    }
    if (address.empty()) {
      http::Request q;
      q.url = kBoardConfigUrl;
      q.max_answer = kMaxSmallAnswer;
      BoardResult r = board_read_config(ask(s, q, cancel), address);
      if (!r.ok()) return r;
    }
  }
  while (!address.empty() && address.back() == '/') address.pop_back();
  std::lock_guard<std::mutex> lock(s.m);
  s.address = address;
  return {};
}

}  // namespace

BoardJob Board::share(const std::string &game, const std::string &name, const Replay &replay) {
  const GameDesc *g = game_by_id(game);
  if (!g || replay.game != game) return Board::finished(problem(BoardProblem::kOtherGame));
  if (!board_name_ok(name)) return Board::finished(problem(BoardProblem::kBadName));
  std::optional<std::string> packed = board_pack(board_shared_text(replay));
  if (!packed) return Board::finished(problem(BoardProblem::kReplayTooBig));
  const std::string body = board_share_body(g->id, name, *packed);
  return Board::start(s_, [body](Session &s, const std::atomic<bool> &cancel) {
    std::string address;
    if (BoardResult r = resolve(s, cancel, address); !r.ok()) return r;
    http::Request q;
    q.method = "POST";
    q.url = address + "/v1/runs";
    q.allow_local_plain = s.env.has_value();
    q.headers = {{"Content-Type", "application/json; charset=utf-8"}};
    q.body = body;
    q.max_answer = kMaxSmallAnswer;
    return board_read_share(ask(s, q, cancel));
  });
}

BoardJob Board::open(std::string_view typed_code) {
  const std::optional<std::string> code = board_code(typed_code);
  if (!code) return Board::finished(problem(BoardProblem::kBadCode));
  return Board::start(s_, [c = *code](Session &s, const std::atomic<bool> &cancel) {
    std::string address;
    if (BoardResult r = resolve(s, cancel, address); !r.ok()) return r;
    http::Request q;
    q.url = address + "/v1/runs/" + c;
    q.allow_local_plain = s.env.has_value();
    q.max_answer = kMaxRunAnswer;
    return board_read_run(ask(s, q, cancel), c);
  });
}

BoardJob Board::list(const std::string &game, BoardList which, int page) {
  const GameDesc *g = game_by_id(game);
  if (!g) return Board::finished(problem(BoardProblem::kOtherGame));
  if (page < 0 || page > kBoardMaxPage) return Board::finished(problem(BoardProblem::kBadRequest));
  const std::string path = std::string("/v1/games/") + g->id + (which == BoardList::kTop ? "/top" : "/new") +
                           "?page=" + std::to_string(page);
  return Board::start(s_, [path, id = std::string(g->id)](Session &s, const std::atomic<bool> &cancel) {
    std::string address;
    if (BoardResult r = resolve(s, cancel, address); !r.ok()) return r;
    http::Request q;
    q.url = address + path;
    q.allow_local_plain = s.env.has_value();
    q.max_answer = kMaxListAnswer;
    return board_read_list(ask(s, q, cancel), id);
  });
}

BoardJob Board::remove(std::string_view typed_code, const std::string &delete_key) {
  const std::optional<std::string> code = board_code(typed_code);
  if (!code) return Board::finished(problem(BoardProblem::kBadCode));
  if (!delete_key_ok(delete_key)) return Board::finished(problem(BoardProblem::kWrongKey));
  return Board::start(s_, [c = *code, delete_key](Session &s, const std::atomic<bool> &cancel) {
    std::string address;
    if (BoardResult r = resolve(s, cancel, address); !r.ok()) return r;
    http::Request q;
    q.method = "DELETE";
    q.url = address + "/v1/runs/" + c;
    q.allow_local_plain = s.env.has_value();
    q.headers = {{"X-Delete-Key", delete_key}};
    q.max_answer = kMaxSmallAnswer;
    return board_read_remove(ask(s, q, cancel));
  });
}

BoardJob Board::finished(BoardResult r) {
  BoardJob job;
  job.s_ = std::make_shared<BoardJob::Shared>();
  job.s_->done = true;
  job.s_->result = std::move(r);
  job.s_->deadline = Clock::now();
  return job;
}

BoardJob Board::start(const std::shared_ptr<Session> &session, Work work) {
  BoardJob job;
  auto shared = std::make_shared<BoardJob::Shared>();
  {
    std::lock_guard<std::mutex> lock(session->m);
    shared->deadline = Clock::now() + session->limit;
  }
  job.s_ = shared;
  // Detached: a request still waiting on the network when the player quits does not hold the program open; it holds
  // what it needs (the session, its job's shared part) itself.
  std::thread([shared, session, work = std::move(work)] {
    BoardResult r = work(*session, shared->cancel);
    std::lock_guard<std::mutex> lock(shared->m);
    shared->result = std::move(r);
    shared->done = true;
  }).detach();
  return job;
}

// ---------------------------------------------------------------------------------------------------------------
// The data folder

std::filesystem::path board_dir(const std::filesystem::path &data, const std::string &game) {
  return game_dir(data, game) / "board";
}

std::filesystem::path shared_runs_file(const std::filesystem::path &data, const std::string &game) {
  return board_dir(data, game) / "shared.json";
}

std::filesystem::path fetched_runs_dir(const std::filesystem::path &data, const std::string &game) {
  return board_dir(data, game) / "runs";
}

std::vector<SharedRun> load_shared_runs(const std::filesystem::path &data, const std::string &game,
                                        std::string &problem_text) {
  problem_text.clear();
  std::vector<SharedRun> out;
  const std::filesystem::path file = shared_runs_file(data, game);
  std::error_code ec;
  if (!std::filesystem::exists(file, ec)) return out;
  std::string text, err;
  if (!read_small_file(file, text, 4u << 20)) {
    problem_text = tr(S::kIoCannotRead);
    return out;
  }
  const std::optional<json::Value> v = json::parse(text, err);
  const json::Value *runs = v && v->is(T::kObject) ? v->get("runs") : nullptr;
  if (!runs || !runs->is(T::kArray)) {
    problem_text = err.empty() ? "it holds no list of runs" : err;
    return out;
  }
  for (const json::Value &e : runs->array) {
    SharedRun r;
    r.code = e.str("code");
    r.delete_key = e.str("delete_key");
    r.name = e.str("name");
    r.replay = e.str("replay");
    r.shared = e.str("shared");
    const std::optional<std::string> c = board_code(r.code);
    if (!c || *c != r.code || !delete_key_ok(r.delete_key)) continue;
    out.push_back(std::move(r));
  }
  return out;
}

// A shared.json that could not be read, renamed shared-damaged-<time>.json beside it. Returns the new name, or none
// with `error` said.
static std::filesystem::path set_aside_shared_runs(const std::filesystem::path &data, const std::string &game,
                                                   std::string &error) {
  error.clear();
  const std::filesystem::path file = shared_runs_file(data, game);
  std::string stamp = "shared-damaged-";
  for (const char c : local_time_now())
    if (c >= '0' && c <= '9') stamp += c;
  std::error_code ec;
  std::filesystem::path aside = board_dir(data, game) / (stamp + ".json");
  for (int n = 2; std::filesystem::exists(aside, ec) && n < 1000; ++n)
    aside = board_dir(data, game) / (stamp + "-" + std::to_string(n) + ".json");
  if (std::filesystem::exists(aside, ec)) {
    error = format(tr(S::kIoCannotReplace), {path_to_utf8(file), path_to_utf8(aside)});
    return {};
  }
  std::filesystem::rename(file, aside, ec);
  if (ec) {
    error = format(tr(S::kIoCannotReplace), {path_to_utf8(file), ec.message()});
    return {};
  }
  return aside;
}

std::string remember_shared_run(const std::filesystem::path &data, const std::string &game, const SharedRun &run) {
  std::string why;
  std::vector<SharedRun> runs = load_shared_runs(data, game, why);
  if (!why.empty()) {
    // The file is there but could not be read: its keys may still be in it. It is set aside whole (a person can read
    // it back), and the new run starts a file of its own; where it cannot be set aside, nothing is written over it.
    std::string error;
    set_aside_shared_runs(data, game, error);
    if (!error.empty()) return error;
    runs.clear();
  }
  runs.erase(std::remove_if(runs.begin(), runs.end(), [&](const SharedRun &r) { return r.code == run.code; }),
             runs.end());
  runs.push_back(run);
  std::error_code ec;
  std::filesystem::create_directories(board_dir(data, game), ec);
  if (ec) return format(tr(S::kIoCannotMakeFolder), {path_to_utf8(board_dir(data, game)), ec.message()});
  return write_file(shared_runs_file(data, game), runs_json(runs));
}

std::string forget_shared_run(const std::filesystem::path &data, const std::string &game, const std::string &code) {
  std::string why;
  std::vector<SharedRun> runs = load_shared_runs(data, game, why);
  // An unreadable file is left as it is: the other runs' keys may be in it.
  if (!why.empty()) return path_to_utf8(shared_runs_file(data, game)) + ": " + why;
  const size_t before = runs.size();
  runs.erase(std::remove_if(runs.begin(), runs.end(), [&](const SharedRun &r) { return r.code == code; }), runs.end());
  if (runs.size() == before) return {};
  return write_file(shared_runs_file(data, game), runs_json(runs));
}

std::string keep_fetched_run(const std::filesystem::path &data, const BoardRun &run, std::filesystem::path &written) {
  const GameDesc *g = game_by_id(run.replay.game);
  if (!g || run.game != g->id) return board_problem_text(BoardProblem::kOtherGame);
  // The game's folder by the table's own id, the file by the time it was kept: nothing of the board's in the path.
  const std::filesystem::path dir = fetched_runs_dir(data, g->id);
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec) return format(tr(S::kIoCannotMakeFolder), {path_to_utf8(dir), ec.message()});
  const std::string kept = local_time_now();
  std::string stamp = "run-";
  for (const char c : kept)
    if (c >= '0' && c <= '9') stamp += c;
  if (stamp.size() > 12) stamp.insert(12, "-");
  std::string base = stamp;
  for (int n = 2; std::filesystem::exists(dir / (base + ".toml"), ec); ++n) base = stamp + "-" + std::to_string(n);
  written = dir / (base + ".toml");
  // Written from the strict reading, as this program writes a replay: nothing else of the board's text.
  if (std::string e = write_file(written, replay_text(run.replay, false)); !e.empty()) return e;
  return write_file(dir / (base + ".json"), run_json(run, kept));
}

std::vector<FetchedRun> list_fetched_runs(const std::filesystem::path &data, const std::string &game) {
  std::vector<FetchedRun> out;
  const GameDesc *g = game_by_id(game);
  if (!g) return out;
  std::error_code ec;
  for (const auto &f : std::filesystem::directory_iterator(fetched_runs_dir(data, g->id), ec)) {
    if (f.path().extension() != ".toml") continue;
    FetchedRun e;
    e.file = f.path();
    std::filesystem::path side = f.path();
    side.replace_extension(".json");
    std::string text, err;
    bool bad = false;
    std::optional<json::Value> v;
    if (read_small_file(side, text, kMaxSmallAnswer)) v = json::parse(text, err);
    if (!v || !read_run(*v, false, e.run, bad))
      e.problem = tr(S::kIoCannotRead);
    else if (e.run.game != g->id)
      e.problem = board_problem_text(BoardProblem::kOtherGame);
    out.push_back(std::move(e));
  }
  std::sort(out.begin(), out.end(), [](const FetchedRun &a, const FetchedRun &b) { return a.file > b.file; });
  return out;
}

}  // namespace rg
