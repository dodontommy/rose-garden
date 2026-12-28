// The replay board's screens' self-test, the group `board-screen` (one start of Ibara, phase 108). The program's Board
// asks a stand-in board kept here (SelfTest::board_transport: the protocol of board.h in memory, never the network),
// and its clipboard is the self-test's string. A plain replay and a casual one of the player's own are made first; the
// stand-in holds 25 listed runs of that replay (more than a page), one not checked yet and one that failed its check.
//
//   closed         the title menu and the replays page shown: no Board made, nothing asked of anyone
//   share-tell     Share on a casual replay (Q): the page that says what is sent and that anyone can see it, why it
//                  will not be ranked; nothing sent; Not now (the mouse) leaves it unsent and unsaid
//   share-name     Share by the pad (LB), Yes; the name by the pad's letter wheel, then the mouse on the field and the
//                  keyboard; sent as typed, remembered
//   share-code     the code, large, copied to the clipboard; the replays page shows it on the row
//   shared-remove  Share on the shared replay: its code and Remove (the mouse), asked again, removed from the board and
//                  forgotten; then the plain replay shared (Share over the list, by the mouse), the name offered as
//                  remembered
//   list-top       the title's Shared runs by the mouse: a quiet line while it loads, then the run shared first among
//                  the top scores; names plain and inside their column; the wheel scrolls past the first page and the
//                  next one comes
//   list-newest    Newest by the pad: the run shared first; a run opened by the pad
//   code           Enter a code: by the pad's wheel, by the keyboard (lower case, a space), by paste (a text that is no
//                  code refused, nothing asked; Ctrl+V of the code with a dash and spaces opens it)
//   run-states     the run panel says not checked yet, failed the check, and checked
//   watch          the shared run watched by the keyboard, the replay bar's jump, played to its end (the board where the
//                  recording ended), Back to shared runs to the run's panel
//   practise       watched again, paused, Take over here: practice from where it stood
//   race           Race its ghost: its track made, chosen as the ghost, raced in play
//   save           Save to my replays by the mouse: kept apart from the player's own, on the replays page by its name
//   quiet          offline, empty and switched off (with the board's message): each its own line, Refresh asks again
//   leave          leaving the page while the board does not answer: at once, the request cancelled
//   pictures       the pages wide and upright in English and Japanese, every line inside its box and none over another
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "app.h"
#include "board.h"
#include "clip.h"
#include "json.h"
#include "machine_engine.h"
#include "practice_state.h"
#include "replay_marks.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using selftest::push_key;
using Outcome = http::Response::Outcome;

constexpr int kPhase = 108;  // the replay screen's are 96 to 98, the ghost screen's 104 to 106
constexpr uint64_t kPremadeExtra = 300;
constexpr const char *kHost = "https://board.test";
constexpr const char *kMessage = "The board is resting for the holidays.";
constexpr const char *kName = "ABC-rose";

const char *const kSteps[] = {"closed",   "share-tell", "share-name", "share-code", "shared-remove", "list-top",
                              "list-newest", "code",   "run-states", "watch",      "practise",      "race",
                              "save",     "quiet",      "leave",      "pictures"};

// The stand-in board: its runs, how it answers now, and what it was asked. Shared with the transport the program's
// Board holds (a request may still be under way on its thread when the start ends).
struct Fake {
  enum Mode { kNormal, kOffline, kEmpty, kOff, kHang };
  struct Run {
    std::string code, name, state = "checked";
    bool listed = true;
    long long score = 0;
    int stage = 2, continues = 0;
    uint64_t frames = 6000;
    std::string day = "2026-12-20", packed, key;
  };
  std::mutex m;
  std::atomic<int> mode{kNormal};
  std::atomic<bool> slow{false};  // the lists answer after 400 ms (their quiet line can be seen)
  std::atomic<int> requests{0}, cancelled{0}, shares{0};
  std::vector<Run> runs;  // the oldest first
  std::string last_name;
};

http::Response answer(int status, std::string body) {
  http::Response r;
  r.outcome = Outcome::kAnswered;
  r.status = status;
  r.body = std::move(body);
  return r;
}

http::Response no_answer(Outcome o) {
  http::Response r;
  r.outcome = o;
  return r;
}

std::string run_json(const Fake::Run &r, bool with_replay, const std::string &game) {
  const bool checked = r.state == "checked";
  auto num = [&](long long v) { return checked ? std::to_string(v) : std::string("null"); };
  std::string s = "{\"code\":\"" + r.code + "\",\"game\":\"" + game + "\",\"name\":\"" + r.name + "\",\"state\":\"" +
                  r.state + "\",\"listed\":" + (r.listed ? "true" : "false") + ",\"score\":" + num(r.score) +
                  ",\"stage\":" + num(r.stage) + ",\"continues\":" + num(r.continues) +
                  ",\"frames\":" + num(static_cast<long long>(r.frames)) + ",\"shared\":\"" + r.day + "\"";
  if (with_replay) s += ",\"replay\":\"" + r.packed + "\"";
  return s + "}";
}

// Waits `ms`, or until the request is cancelled (true then).
bool nap(const http::Request &q, int ms) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (std::chrono::steady_clock::now() < until) {
    if (q.cancel && q.cancel->load()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return false;
}

http::Transport fake_transport(std::shared_ptr<Fake> f) {
  return [f](const http::Request &q) -> http::Response {
    ++f->requests;
    if (!http::parse_url(q.url, q.allow_local_plain)) return no_answer(Outcome::kBadUrl);
    const int mode = f->mode.load();
    if (q.url == kBoardConfigUrl) {
      if (mode == Fake::kOffline) return no_answer(Outcome::kOffline);
      if (mode == Fake::kOff) return answer(200, std::string("{\"format\": 1, \"url\": \"\", \"message\": \"") + kMessage + "\"}");
      return answer(200, std::string("{\"format\": 1, \"url\": \"") + kHost + "\", \"message\": \"\"}");
    }
    if (mode == Fake::kOffline) return no_answer(Outcome::kOffline);
    if (mode == Fake::kHang) {
      // No answer, ever: the request ends when it is cancelled (or after a minute, as a guard).
      if (nap(q, 60000)) {
        ++f->cancelled;
        return no_answer(Outcome::kCancelled);
      }
      return no_answer(Outcome::kTimedOut);
    }
    const std::string host = kHost;
    if (q.url.compare(0, host.size(), host) != 0) return answer(404, "{\"error\":\"not_found\"}");
    std::string path = q.url.substr(host.size());
    std::string query;
    if (const size_t at = path.find('?'); at != std::string::npos) {
      query = path.substr(at + 1);
      path.resize(at);
    }
    const std::string game = "ibara";
    if (q.method == "POST" && path == "/v1/runs") {
      std::string err;
      const std::optional<json::Value> v = json::parse(q.body, err);
      if (!v) return answer(400, "{\"error\":\"bad_request\"}");
      const std::string name = v->str("name"), packed = v->str("replay");
      std::string text;
      Replay r;
      if (board_unpack(packed, text) != BoardProblem::kNone || !strict_replay(text, r).empty())
        return answer(400, "{\"error\":\"bad_request\"}");
      std::lock_guard<std::mutex> lock(f->m);
      const int n = f->shares++;
      Fake::Run run;
      run.code = std::string("QWERTY") + kBoardCodeAlphabet[(n / 31) % 31] + kBoardCodeAlphabet[n % 31];
      run.name = name;
      run.packed = packed;
      run.key = "0123456789abcdef0123456789abcde" + std::string(1, "0123456789abcdef"[n % 16]);
      run.day = "2026-12-24";
      // Checked at once (the checker is not the screen's to test): a plain credit listed at the top, any other not.
      run.listed = earns(r);
      run.score = 9999990;
      run.stage = 1;
      run.continues = 0;
      run.frames = r.frames;
      f->runs.push_back(run);
      f->last_name = name;
      return answer(201, "{\"code\":\"" + run.code + "\",\"delete_key\":\"" + run.key + "\"}");
    }
    if (path.rfind("/v1/runs/", 0) == 0) {
      const std::string code = path.substr(9);
      std::lock_guard<std::mutex> lock(f->m);
      for (auto it = f->runs.begin(); it != f->runs.end(); ++it) {
        if (it->code != code) continue;
        if (q.method == "DELETE") {
          std::string key;
          for (const auto &[n, val] : q.headers)
            if (n == "X-Delete-Key") key = val;
          if (key != it->key) return answer(403, "{\"error\":\"wrong_key\"}");
          f->runs.erase(it);
          return answer(204, "");
        }
        return answer(200, run_json(*it, true, game));
      }
      return answer(404, "{\"error\":\"not_found\"}");
    }
    const bool top = path == "/v1/games/ibara/top", fresh = path == "/v1/games/ibara/new";
    if (q.method == "GET" && (top || fresh)) {
      if (f->slow.load() && nap(q, 400)) return no_answer(Outcome::kCancelled);
      int page = 0;
      if (query.rfind("page=", 0) == 0) page = std::atoi(query.c_str() + 5);
      std::vector<Fake::Run> list;
      if (mode != Fake::kEmpty) {
        std::lock_guard<std::mutex> lock(f->m);
        for (const Fake::Run &r : f->runs)
          if (r.listed && r.state == "checked") list.push_back(r);
      }
      if (top)
        std::stable_sort(list.begin(), list.end(), [](const Fake::Run &a, const Fake::Run &b) { return a.score > b.score; });
      else
        std::reverse(list.begin(), list.end());
      std::string s = "{\"runs\":[";
      const size_t from = static_cast<size_t>(page) * kBoardPageSize;
      for (size_t i = from; i < list.size() && i < from + kBoardPageSize; ++i)
        s += (i > from ? "," : "") + run_json(list[i], false, game);
      return answer(200, s + "],\"more\":" + (from + kBoardPageSize < list.size() ? "true" : "false") + "}");
    }
    return answer(404, "{\"error\":\"not_found\"}");
  };
}

struct Probe {
  std::shared_ptr<Fake> fake;
  std::filesystem::path plain, casual;
  Replay plain_replay;
  std::string problem;  // what the replays could not be made for
  std::string notes;
  uint64_t wait_from = 0, t0 = 0, leave_ms = 0;
  std::string text;  // what the system hands over as typed
  std::string code;  // the plain replay's, shared
  std::string casual_code;
  std::vector<BoardRowView> top_rows;
  size_t jumps0 = 0;
  int requests0 = 0;
  bool waiting_ok = false, failed_ok = false, checked_ok = false;
  std::string state_notes;
  uint64_t take_frame = 0;
  uint64_t hold_at = 0;  // the frame the shared run was held at for its seek to pass the bar's place
};
Probe g;

uint64_t wall_ms(uint64_t from) { return (SDL_GetTicksNS() - from) / 1000000ull; }

}  // namespace

namespace {
struct BoardScreenSteps;
}  // namespace

template <>
void App::group_steps<BoardScreenSteps>() {
  auto &S_ = st_->script;
  const std::string pre = "board-screen-";
  auto step = [this, pre](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({pre + name, ok, shot.empty() ? "" : pre + shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [&](SDL_Scancode sc) {
    S_.push_back([this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    });
    S_.push_back(wait(4));
  };
  // Ctrl+V, as a player pastes.
  auto paste_key = [&] {
    S_.push_back([this] {
      for (const bool down : {true, false}) {
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.timestamp = SDL_GetTicksNS();
        e.key.windowID = SDL_GetWindowID(window_);
        e.key.scancode = SDL_SCANCODE_V;
        e.key.key = SDL_GetKeyFromScancode(SDL_SCANCODE_V, SDL_KMOD_NONE, false);
        e.key.mod = SDL_KMOD_LCTRL;
        e.key.down = down;
        SDL_PushEvent(&e);
      }
      return true;
    });
    S_.push_back(wait(4));
  };
  auto pad = [&](SDL_GamepadButton b) {
    S_.push_back([this, b] {
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, b, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, false);
      return true;
    });
    S_.push_back(wait(5));
  };
  // Text handed over as the system does while something is typed.
  auto type = [&](const std::string &text) {
    S_.push_back([this, text] {
      g.text = text;
      SDL_Event e{};
      e.type = SDL_EVENT_TEXT_INPUT;
      e.text.windowID = SDL_GetWindowID(window_);
      e.text.text = g.text.c_str();
      SDL_PushEvent(&e);
      return true;
    });
    S_.push_back(wait(4));
  };
  // The mouse over and a click on the target the menus drew last of `kind` and `index`, at its middle on the canvas
  // (as the other groups' clicks: under the self-test the window is not the canvas's size, so SDL's events would land
  // elsewhere).
  auto click = [&](int kind, int index) {
    S_.push_back([this, kind, index] {
      float x = 0, y = 0;
      if (!ui_->target(kind, index, x, y)) {
        if (st_->stage_frames < 60) return false;  // not drawn yet
        g.notes += "NO target " + std::to_string(kind) + "/" + std::to_string(index) + " to click; ";
        return true;
      }
      ui_->mouse_move(x, y);
      ui_->mouse_down(x, y, SDL_BUTTON_LEFT);
      return true;
    });
    S_.push_back(wait(5));
  };
  auto wheel_down = [&](int notches) {
    S_.push_back([this, notches] {
      if (st_->stage_frames % 3 != 0) return false;
      ui_->wheel(-1);
      return st_->stage_frames >= static_cast<uint64_t>(3 * notches);
    });
    S_.push_back(wait(4));
  };
  // Up or Down on the keyboard until the page's selection is `want`.
  auto key_to = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want || st_->stage_frames > 400) return true;
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // Up or Down until the page's last entry is selected (the pause menu's Quit to menu, wherever other entries put it).
  auto key_to_last = [&] {
    S_.push_back([this] {
      const int want = ui_->entries(ui_->page()) - 1;
      const int at = ui_->selection(ui_->page());
      if (at == want || st_->stage_frames > 400) return true;
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  auto until =[&](std::function<bool()> done, uint64_t seconds, std::string what) {
    S_.push_back([] {
      g.wait_from = SDL_GetTicksNS();
      return true;
    });
    S_.push_back([done, seconds, what] {
      if (done()) return true;
      if (wall_ms(g.wait_from) < seconds * 1000) return false;
      g.notes += "gave up waiting for " + what + " after " + std::to_string(seconds) + " s; ";
      return true;
    });
  };
  // The words drawn on the screen as it stands (InkLog), the picture written as `file` when given.
  auto ink_now = [this](const std::string &file, std::vector<InkBox> &boxes, int &w, int &h) {
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    boxes = std::move(log.boxes);
    log.boxes.clear();
    std::vector<uint8_t> rgb;
    w = h = 0;
    bool wrote = read_canvas(rgb, w, h);
    if (wrote && !file.empty()) wrote = write_png(st_->out / file, rgb, w, h);
    present();
    return wrote;
  };
  // Whether a line of `want` (as wrapped) is among the words drawn.
  auto drawn = [](const std::vector<InkBox> &boxes, const std::string &want) {
    for (const InkBox &b : boxes)
      if (b.text.size() >= 4 && (want.find(b.text) != std::string::npos || b.text.find(want) != std::string::npos))
        return true;
    return false;
  };
  auto replay_index = [this](const std::filesystem::path &file) {
    for (size_t i = 0; i < replays_.size(); ++i)
      if (replays_[i].file == file) return static_cast<int>(i);
    return -1;
  };

  g = Probe{};
  g.fake = std::make_shared<Fake>();
  st_->board_transport = fake_transport(g.fake);
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  // The player's own replays: a plain credit to stage 1 (the engine's start), and the same marked casual, a day later.
  // The stand-in board's runs are of the plain one.
  S_.push_back([this] {
    if (!machine_) return false;
    PracticeBoard b;
    b.roms = machine_->roms();
    b.clock = {2026, 12, 18, 6, 12, 0, 0};
    b.timing = ibara::Machine::CpuTiming::cache;
    b.engine = [](ibara::Machine &m) { ibara::recomp::use_recompiler(m); };
    PracticeCredit c;
    if (std::string e = practice_start(b, "ibara", PracticeSetup{}, c); !e.empty()) {
      g.problem = "the plain credit could not be made: " + e;
      return true;
    }
    ibara::Machine &m = *c.machine;
    Replay &r = c.recording;
    for (uint64_t i = 0; i < kPremadeExtra; ++i) {
      m.set_button(ibara::Button::p1_b1, (i / 8) % 2 == 0);
      r.note(m);
      m.run_frame();
    }
    r.practice.clear();
    r.casual = false;
    r.recorded = "2026-12-20T10:00:00";
    r.end_ram = m.ram_crc();
    r.end_picture = m.picture_crc();
    std::vector<uint32_t> pic;
    upright_picture(m.screen(), pic);
    if (std::string e = save_replay(replays_dir(opt_.data, "ibara"), r, pic, g.plain); !e.empty())
      g.problem = "the plain replay could not be written: " + e;
    g.plain_replay = r;
    Replay casual = r;
    casual.casual = true;
    casual.recorded = "2026-12-21T10:00:00";
    if (std::string e = save_replay(replays_dir(opt_.data, "ibara"), casual, pic, g.casual); !e.empty())
      g.problem = "the casual replay could not be written: " + e;
    jit_run_here();
    // The stand-in's runs: 25 listed (more than a page), the widest name there is among them; one not checked yet and
    // one that failed its check, opened by their codes alone.
    const std::optional<std::string> packed = board_pack(board_shared_text(r));
    if (!packed) g.problem = "the plain replay could not be packed";
    const char *names[] = {"WWWWWWWWWWWW", "Mika", "R.Hayashi", "ibara_fan", "Nao 77", "Sora", "K.T.", "Yuki-chan",
                           "Rosebud", "Ash", "Okami", "Lil", "Hana", "Ren", "TOMO", "Aki", "Shin", "Mei", "Gen", "Kaz",
                           "Rei", "Jun", "Sei", "Tetsu", "Haru"};
    std::lock_guard<std::mutex> lock(g.fake->m);
    for (int i = 0; i < 25; ++i) {
      Fake::Run run;
      run.code = std::string("HJKM") + kBoardCodeAlphabet[i % 31] + "N" + kBoardCodeAlphabet[(i * 7) % 31] + "P";
      run.name = names[i];
      run.score = 4812330 - 171230LL * i;
      run.stage = 1 + (25 - i) / 6;
      run.continues = i % 4;
      run.frames = 9000 + 1300ull * static_cast<uint64_t>(i);
      run.day = i < 9 ? "2026-12-0" + std::to_string(i + 1) : "2026-12-" + std::to_string(i + 1);
      run.packed = packed.value_or("");
      g.fake->runs.push_back(run);
    }
    Fake::Run waiting;
    waiting.code = "23232323";
    waiting.name = "Nobody yet";
    waiting.state = "waiting";
    waiting.listed = false;
    waiting.packed = packed.value_or("");
    g.fake->runs.push_back(waiting);
    Fake::Run failed = waiting;
    failed.code = "ABCDEFGH";
    failed.name = "Too Good";
    failed.state = "failed";
    g.fake->runs.push_back(failed);
    return true;
  });
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame() && ui_->page() == Page::kTitle; });
  S_.push_back(wait(20));

  // closed: the title menu and the replays page, and nothing asked.
  key_to(2);
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->page() == Page::kReplays && !replays_.empty(); }, 10, "the replays page");
  S_.push_back(wait(20));
  S_.push_back([this, step] {
    const bool ok = !board_ && g.fake->requests.load() == 0 && ui_->page() == Page::kReplays && replays_.size() == 2 &&
                    g.problem.empty();
    step("closed", ok, "",
         std::string(board_ ? "a Board was MADE" : "no Board made") + " and " + std::to_string(g.fake->requests.load()) +
             " requests made with the title menu and the replays page shown; " + std::to_string(replays_.size()) +
             " replays listed; " + g.problem);
    return true;
  });

  // share-tell: Share on the casual replay.
  S_.push_back([this, replay_index] {
    ui_->set_selection(Page::kReplays, std::max(0, replay_index(g.casual)));
    return true;
  });
  key(SDL_SCANCODE_TAB);  // the list of what can be done with it: Share, its first line
  key(SDL_SCANCODE_RETURN);
  S_.push_back(wait(40));
  S_.push_back([this, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    const bool shot = ink_now("board-screen-share-tell.png", boxes, w, h);
    const UiState st = ui_state();
    const int i = ui_->selection(Page::kReplays);
    const std::string why = i >= 0 && i < static_cast<int>(st.replays.size()) ? st.replays[static_cast<size_t>(i)].unranked : "";
    std::vector<std::string> wrong;
    if (ui_->page() != Page::kShare || ui_->share_step() != Ui::ShareStep::kTell) wrong.push_back("the tell page NOT up");
    if (why != tr(S::kShareWhyCasual)) wrong.push_back("the reason NOT casual (\"" + why + "\")");
    for (const S s : {S::kShareTellLead, S::kShareTellPresses, S::kShareTellBoard, S::kShareTellScore, S::kShareTellName})
      if (!drawn(boxes, tr(s))) wrong.push_back(std::string("\"") + tr(s) + "\" NOT drawn");
    if (!drawn(boxes, format(tr(S::kShareUnranked), {why}))) wrong.push_back("the unranked note NOT drawn");
    if (g.fake->requests.load() != 0) wrong.push_back("something was SENT");
    if (!shot) wrong.push_back("NO picture");
    g.notes = wrong.empty() ? "the page says what is sent and that anyone can see it, and that a casual run is not ranked; "
                              "nothing sent; "
                            : selftest::listed(wrong) + "; ";
    return true;
  });
  click(22, 1);  // Not now
  S_.push_back(wait(10));
  S_.push_back([this, step] {
    const bool closed = ui_->page() == Page::kReplays && !settings_.share_told && g.fake->requests.load() == 0;
    const bool ok = closed && g.notes.find("NOT") == std::string::npos && g.notes.find("NO ") == std::string::npos &&
                    g.notes.find("SENT") == std::string::npos;
    step("share-tell", ok, "share-tell.png",
         g.notes + (closed ? "Not now (the mouse) closed it, nothing sent, nothing remembered as said"
                           : "Not now did NOT close it as it should"));
    g.notes.clear();
    return true;
  });

  // share-name: by the pad, the mouse and the keyboard.
  pad(SDL_GAMEPAD_BUTTON_NORTH);
  pad(SDL_GAMEPAD_BUTTON_SOUTH);  // Share
  pad(SDL_GAMEPAD_BUTTON_SOUTH);  // Yes, choose a name
  pad(SDL_GAMEPAD_BUTTON_DPAD_UP);  // "A"
  pad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  pad(SDL_GAMEPAD_BUTTON_DPAD_UP);  // "AA"
  pad(SDL_GAMEPAD_BUTTON_DPAD_UP);  // "AB"
  S_.push_back(wait(20));
  S_.push_back([this, ink_now] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-share-name-pad.png", boxes, w, h);
    g.notes = ui_->share_step() == Ui::ShareStep::kName && ui_->share_name() == "AB"
                  ? "by the pad: Yes, then \"AB\" by the letter wheel; "
                  : "by the pad the name is \"" + ui_->share_name() + "\", NOT \"AB\" on the name step; ";
    return true;
  });
  click(23, 0);  // the field: typed into from the keyboard
  type("C-rose");
  S_.push_back([this] {
    if (ui_->share_name() != kName) g.notes += "typed: \"" + ui_->share_name() + "\", NOT \"" + kName + "\"; ";
    return true;
  });
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->share_step() == Ui::ShareStep::kDone || ui_->share_step() == Ui::ShareStep::kFailed; }, 15,
        "the share's answer");
  S_.push_back(wait(30));
  S_.push_back([this, step] {
    std::string sent;
    {
      std::lock_guard<std::mutex> lock(g.fake->m);
      sent = g.fake->last_name;
      if (!g.fake->runs.empty() && g.fake->runs.back().name == kName) g.casual_code = g.fake->runs.back().code;
    }
    const bool ok = sent == kName && settings_.share_name == kName && settings_.share_told &&
                    ui_->share_step() == Ui::ShareStep::kDone && g.notes.find("NOT") == std::string::npos;
    step("share-name", ok, "share-name-pad.png",
         g.notes + "the board was sent the name \"" + sent + "\"; remembered: \"" + settings_.share_name + "\"" +
             (settings_.share_told ? ", the tell page said once" : ", the tell page NOT remembered as said"));
    g.notes.clear();
    return true;
  });

  // share-code: the code, large, copied.
  S_.push_back([this, step, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    const bool shot = ink_now("board-screen-share-done.png", boxes, w, h);
    const std::string shown = board_code_shown(g.casual_code);
    bool large = false;
    for (const InkBox &b : boxes)
      if (b.text == shown && b.ink.h >= 0.04f * static_cast<float>(h)) large = true;
    const bool copied = !g.casual_code.empty() && st_->clipboard == shown;
    const bool ok = shot && large && copied && drawn(boxes, tr(S::kShareCopied));
    step("share-code", ok, "share-done.png",
         "the code " + shown + (large ? " drawn large" : " NOT drawn large") +
             (copied ? ", copied to the clipboard" : ", NOT copied (the clipboard holds \"" + st_->clipboard + "\")"));
    return true;
  });
  key(SDL_SCANCODE_RETURN);  // Done
  S_.push_back(wait(10));

  // shared-remove: the shared one's code and Remove, then the plain one shared.
  key(SDL_SCANCODE_TAB);  // the list of what can be done with it: Share, its first line
  key(SDL_SCANCODE_RETURN);
  S_.push_back(wait(30));
  S_.push_back([this, ink_now, drawn, replay_index] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-shared.png", boxes, w, h);
    const UiState st = ui_state();
    const int i = replay_index(g.casual);
    const bool row = i >= 0 && st.replays[static_cast<size_t>(i)].shared_code == g.casual_code;
    g.notes = std::string(row ? "the replays page knows it shared; " : "the replays page does NOT know it shared; ") +
              (ui_->share_step() == Ui::ShareStep::kShared && drawn(boxes, board_code_shown(g.casual_code))
                   ? "Share on it shows its code; "
                   : "Share on it does NOT show its code; ");
    return true;
  });
  click(22, 1);  // Remove from the board
  S_.push_back([this] {
    if (ui_->share_step() != Ui::ShareStep::kAskRemove || ui_->share_entry() != 1)
      g.notes += "Remove did NOT ask first with Keep it selected; ";
    return true;
  });
  key(SDL_SCANCODE_UP);
  key(SDL_SCANCODE_RETURN);  // Remove it
  until([this] { return ui_->page() == Page::kReplays && !board_view_.removing; }, 15, "the removal");
  S_.push_back([this, replay_index] {
    bool on_board = false;
    {
      std::lock_guard<std::mutex> lock(g.fake->m);
      for (const Fake::Run &r : g.fake->runs) on_board = on_board || r.code == g.casual_code;
    }
    bool kept = false;
    for (const SharedRun &s : shared_runs_) kept = kept || s.code == g.casual_code;
    g.notes += std::string(on_board ? "still ON the board; " : "removed from the board; ") +
               (kept ? "still REMEMBERED here; " : "forgotten here; ");
    ui_->set_selection(Page::kReplays, std::max(0, replay_index(g.plain)));
    return true;
  });
  S_.push_back(wait(10));
  click(4, static_cast<int>(Nav::kAlt));  // the list, by the mouse, and Share in it
  click(18, 0);
  S_.push_back(wait(20));
  S_.push_back([this] {
    if (ui_->share_step() != Ui::ShareStep::kName || ui_->share_name() != kName)
      g.notes += "the second share did NOT go straight to the name, \"" + ui_->share_name() + "\" offered; ";
    return true;
  });
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->share_step() == Ui::ShareStep::kDone || ui_->share_step() == Ui::ShareStep::kFailed; }, 15,
        "the plain replay's share");
  S_.push_back([this, step] {
    g.code = board_view_.share_code;
    const bool ok = !g.code.empty() && g.notes.find("NOT") == std::string::npos &&
                    g.notes.find("ON the") == std::string::npos && g.notes.find("REMEMBERED") == std::string::npos;
    step("shared-remove", ok, "shared.png", g.notes + "Share in the list (the mouse): the plain replay shared as " +
                                                    board_code_shown(g.code));
    g.notes.clear();
    return true;
  });
  key(SDL_SCANCODE_RETURN);  // Done
  key(SDL_SCANCODE_ESCAPE);  // the title menu
  until([this] { return ui_->page() == Page::kTitle; }, 10, "the title menu");

  // list-top: the title's Replays by the mouse, then their tab Top scores.
  S_.push_back([] {
    g.fake->slow = true;
    return true;
  });
  S_.push_back(wait(10));
  click(0, 2);
  click(1, 1);
  until([this] { return ui_->page() == Page::kBoard && board_view_.ask.asking; }, 10, "the list being asked for");
  S_.push_back(wait(8));
  S_.push_back([this, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-loading.png", boxes, w, h);
    g.notes = board_view_.ask.asking && drawn(boxes, tr(S::kSharedAsking)) ? "while it loads, one quiet line; "
                                                                             : "while it loads, NO quiet line; ";
    return true;
  });
  until([this] { return !board_view_.rows.empty() || board_view_.ask.failed; }, 15, "the top scores");
  S_.push_back(wait(40));
  S_.push_back([this, ink_now] {
    g.fake->slow = false;
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-top.png", boxes, w, h);
    g.top_rows = board_view_.rows;
    const bool first = !board_view_.rows.empty() && board_view_.rows[0].code == g.code && board_view_.rows[0].name == kName;
    g.notes += std::to_string(board_view_.rows.size()) + " rows" + (board_view_.more ? ", more to come; " : "; ") +
               (first ? "the run shared first among the top scores; " : "the run shared NOT first; ");
    // Each name inside its column (the panel's 9.5% to 40%), plain, cut where it is wide.
    std::vector<std::string> wrong = selftest::ink_problems(boxes, w, h);
    int names = 0;
    for (const InkBox &b : boxes) {
      if (b.region != "the shared runs' list") continue;
      const float x0 = b.region_rect.x + b.region_rect.w * 0.095f, x1 = b.region_rect.x + b.region_rect.w * 0.40f;
      bool is_name = false;
      for (const BoardRowView &r : board_view_.rows) is_name = is_name || (b.text.size() >= 3 && r.name.rfind(b.text.substr(0, 3), 0) == 0);
      if (!is_name || b.ink.x < x0 - 2) continue;
      ++names;
      if (b.ink.x + b.ink.w > x1 + 2) wrong.push_back("the name \"" + b.text + "\" runs past its column");
    }
    if (names < 5) wrong.push_back("only " + std::to_string(names) + " names seen in their column");
    g.notes += wrong.empty() ? std::to_string(names) + " names inside their column, every line clear of the others; "
                             : selftest::listed(wrong) + "; ";
    return true;
  });
  wheel_down(22);
  until([this] { return board_view_.rows.size() > 20; }, 15, "the second page");
  S_.push_back(wait(20));
  S_.push_back([this, step, ink_now] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-top-more.png", boxes, w, h);
    const bool more = board_view_.rows.size() == 26 && ui_->board_row() >= 20;  // 25 runs and the one shared
    const bool ok = more && g.notes.find("NOT") == std::string::npos && g.notes.find("NO ") == std::string::npos &&
                    g.notes.find("runs past") == std::string::npos && g.notes.find("overlaps") == std::string::npos &&
                    g.notes.find("only ") == std::string::npos && g.notes.find("runs o") == std::string::npos;
    step("list-top", ok, "top.png",
         g.notes + "the wheel went to row " + std::to_string(ui_->board_row() + 1) + ", " +
             std::to_string(board_view_.rows.size()) + " rows" + (more ? " (the next page came)" : " (NOT all came)"));
    g.notes.clear();
    return true;
  });

  // list-newest: by the pad.
  pad(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  until([this] { return board_view_.list == 1 && !board_view_.ask.asking && !board_view_.rows.empty(); }, 15, "Newest");
  pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
  pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
  S_.push_back([this] {
    g.notes = board_view_.list == 1 && !board_view_.rows.empty() && board_view_.rows[0].code == g.code
                  ? "Newest by the pad: the run shared first; "
                  : "Newest does NOT have the run shared first; ";
    g.t0 = static_cast<uint64_t>(ui_->board_row());
    return true;
  });
  pad(SDL_GAMEPAD_BUTTON_SOUTH);
  until([this] { return board_view_.run_in || board_view_.run_ask.failed; }, 15, "the run opened");
  S_.push_back(wait(30));
  S_.push_back([this, step, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-run-checked.png", boxes, w, h);
    const size_t row = static_cast<size_t>(g.t0);
    const bool opened = ui_->page() == Page::kBoardRun && board_view_.run_in && row < board_view_.rows.size() &&
                        board_view_.run.code == board_view_.rows[row].code;
    g.checked_ok = opened && board_view_.run.state == "checked" && drawn(boxes, tr(S::kSharedChecked));
    step("list-newest", opened && g.notes.find("NOT") == std::string::npos, "run-checked.png",
         g.notes + (opened ? "the third row opened by the pad, its panel up" : "the row did NOT open as it should"));
    g.notes.clear();
    return true;
  });
  pad(SDL_GAMEPAD_BUTTON_EAST);

  // code: by the pad's wheel ("23232323"), by the keyboard, by paste.
  pad(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  for (int i = 0; i < 8; ++i) {
    pad(SDL_GAMEPAD_BUTTON_DPAD_UP);
    if (i % 2 == 1) pad(SDL_GAMEPAD_BUTTON_DPAD_UP);
    if (i < 7) pad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  }
  S_.push_back(wait(20));
  S_.push_back([this, ink_now] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-code-pad.png", boxes, w, h);
    g.notes = ui_->board_typed_code() == "23232323" ? "by the pad's wheel: 23232323; "
                                                    : "by the pad: \"" + ui_->board_typed_code() + "\", NOT 23232323; ";
    return true;
  });
  pad(SDL_GAMEPAD_BUTTON_SOUTH);
  until([this] { return board_view_.run_in || board_view_.run_ask.failed; }, 15, "the waiting run");
  S_.push_back(wait(30));
  S_.push_back([this, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-run-waiting.png", boxes, w, h);
    g.waiting_ok = board_view_.run_in && board_view_.run.code == "23232323" && board_view_.run.state == "waiting" &&
                   drawn(boxes, tr(S::kSharedNotChecked));
    if (!board_view_.run_in) g.notes += "the code by the pad did NOT open its run; ";
    return true;
  });
  pad(SDL_GAMEPAD_BUTTON_EAST);
  click(23, 0);  // the field, typed into
  for (int i = 0; i < 8; ++i) key(SDL_SCANCODE_BACKSPACE);
  type("abcd efgh");
  S_.push_back([this, ink_now, drawn] {
    if (ui_->board_typed_code() != "ABCDEFGH") g.notes += "typed: \"" + ui_->board_typed_code() + "\", NOT ABCDEFGH; ";
    // Q and E are letters of a code: while it is typed, the keys beside the tabs are the ones that change them.
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("", boxes, w, h);
    // (A lone "Q" or "E" may be a letter of the code drawn, so only the keys that should be there are looked for.)
    // The game's face writes the key's name in its capitals.
    bool inside = true, up = false, down = false;
    for (const InkBox &b : boxes) {
      std::string t = b.text;
      for (char &c : t) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      if (t != "PGUP" && t != "PGDN") continue;
      (t == "PGUP" ? up : down) = true;
      inside = inside && b.ink.x >= 0.015f * static_cast<float>(w);
    }
    if (up && down && inside)
      g.notes += "typing, the tabs' keys shown are PgUp and PgDn; ";
    else {
      std::string row;
      for (const InkBox &b : boxes)
        if (b.ink.y < 0.3f * static_cast<float>(h) && b.ink.y > 0.15f * static_cast<float>(h))
          row += " \"" + b.text + "\"@" + std::to_string(static_cast<int>(b.ink.x));
      g.notes += "typing, the tabs' keys shown are NOT PgUp and PgDn (typing " + std::to_string(ui_->typing()) +
                 ", page tab " + std::to_string(ui_->board_tab()) + ";" + row + "); ";
    }
    return true;
  });
  key(SDL_SCANCODE_RETURN);
  until([this] { return board_view_.run_in || board_view_.run_ask.failed; }, 15, "the failed run");
  S_.push_back(wait(30));
  S_.push_back([this, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-run-failed.png", boxes, w, h);
    g.failed_ok = board_view_.run_in && board_view_.run.code == "ABCDEFGH" && board_view_.run.state == "failed" &&
                  drawn(boxes, tr(S::kSharedFailed));
    if (!board_view_.run_in) g.notes += "the code by the keyboard did NOT open its run; ";
    return true;
  });
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back([this] {
    st_->clipboard = "hello!";
    g.requests0 = g.fake->requests.load();
    return true;
  });
  pad(SDL_GAMEPAD_BUTTON_NORTH);  // Paste, by the pad
  S_.push_back(wait(10));
  S_.push_back([this] {
    if (ui_->board_typed_code() != "ABCDEFGH" || g.fake->requests.load() != g.requests0 || ui_->page() != Page::kBoard)
      g.notes += "a paste of \"hello!\" was NOT refused as no code; ";
    else
      g.notes += "a paste of \"hello!\" refused, nothing asked; ";
    std::string c = board_code_shown(g.code);
    for (char &ch : c) ch = static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
    st_->clipboard = "  " + c + "\n";
    return true;
  });
  click(23, 0);
  paste_key();
  until([this] { return board_view_.run_in || board_view_.run_ask.failed; }, 15, "the pasted run");
  S_.push_back(wait(20));
  S_.push_back([this, step] {
    const bool pasted = ui_->page() == Page::kBoardRun && board_view_.run_in && board_view_.run.code == g.code;
    const bool ok = pasted && g.notes.find("NOT") == std::string::npos;
    step("code", ok, "code-pad.png",
         g.notes + (pasted ? "Ctrl+V of \"" + st_->clipboard.substr(2, 9) + "\" with spaces opened the run shared"
                           : "Ctrl+V of the code did NOT open its run"));
    g.notes.clear();
    step("run-states", g.waiting_ok && g.failed_ok && g.checked_ok, "run-waiting.png",
         std::string(g.waiting_ok ? "not checked yet: said; " : "not checked yet: NOT said; ") +
             (g.failed_ok ? "failed the check: said; " : "failed the check: NOT said; ") +
             (g.checked_ok ? "checked: said" : "checked: NOT said"));
    return true;
  });

  // watch: the run shared, by the keyboard; the bar's jump; to its end; back to the run.
  key(SDL_SCANCODE_RETURN);
  until([this] { return player_.has_value() && mode_ == Mode::kGame; }, 20, "the shared run playing");
  S_.push_back(wait(30));
  // The board held until the replay's seek has played past the place Right asks for (up to two minutes by the clock):
  // on a busy computer the seek may go slower than the replay plays, and a jump asked for before it is there waits
  // while the replay plays on, to its end (docs/notes/findings.md, the clip button's "The board moved elsewhere").
  S_.push_back([this] {
    st_->waiting_for_art = true;
    g.hold_at = machine_ ? machine_->frame() : 0;
    g.wait_from = SDL_GetTicksNS();
    return true;
  });
  S_.push_back([this] {
    const uint64_t want = g.hold_at + kReplaySkip + 120;  // the place Right asks for, and the frames run before it does
    const bool there = replay_seek_ && (replay_seek_->done() || replay_seek_->reached() > want);
    if (!there && replay_seek_ && replay_seek_->problem().empty() &&
        SDL_GetTicksNS() - g.wait_from < 120'000'000'000ull)
      return false;
    if (!there)
      g.notes += replay_seek_ ? "the seek did NOT pass frame " + std::to_string(want) + " (at " +
                                    std::to_string(replay_seek_->reached()) + "); "
                              : "the shared run has NO seek; ";
    st_->waiting_for_art = false;
    return true;
  });
  S_.push_back([this] {
    g.jumps0 = st_->jumps.size();
    if (!board_watching_) g.notes += "the replay playing is NOT known as the shared run; ";
    push_key(window_, SDL_SCANCODE_RIGHT, true);
    push_key(window_, SDL_SCANCODE_RIGHT, false);
    return true;
  });
  until([this] { return st_->jumps.size() > g.jumps0; }, 30, "the bar's jump");
  S_.push_back([this] {
    if (st_->jumps.size() <= g.jumps0) g.notes += "the bar did NOT jump; ";
    st_->fast_frames = 40;
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), true);
    return true;
  });
  until([this] { return ui_->page() == Page::kReplayEnd; }, 90, "the replay's end");
  S_.push_back([this] {
    st_->fast_frames = 0;
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), false);
    return true;
  });
  S_.push_back(wait(30));
  S_.push_back([this, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-watch-end.png", boxes, w, h);
    const bool end = ui_->page() == Page::kReplayEnd && replay_exact_ && ui_state().replay_from_board &&
                     drawn(boxes, tr(S::kSharedBackToRuns));
    g.notes += end ? "played to its end, the board where the recording ended, Back to shared runs offered; "
                   : "the end NOT as it should be (exact " + std::string(replay_exact_ ? "yes" : "no") + "); ";
    return true;
  });
  key_to(2);
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->page() == Page::kBoardRun && mode_ == Mode::kMenu; }, 15, "the run's panel again");
  S_.push_back(wait(10));
  S_.push_back([this, step] {
    const bool back = ui_->page() == Page::kBoardRun && board_view_.run_in && board_view_.run.code == g.code;
    step("watch", back && g.notes.find("NOT") == std::string::npos, "watch-end.png",
         g.notes + std::to_string(st_->jumps.size() - g.jumps0) + " jumps of the bar; " +
             (back ? "back on the run's panel" : "NOT back on the run's panel"));
    g.notes.clear();
    return true;
  });

  // practise: watched again, paused, Take over here.
  key(SDL_SCANCODE_RETURN);  // Watch
  until([this] { return player_.has_value() && mode_ == Mode::kGame; }, 20, "the shared run playing again");
  S_.push_back(wait(90));
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(10));
  S_.push_back([this] {
    g.take_frame = machine_ ? machine_->frame() : 0;
    settings_.practice_told = true;
    return true;
  });
  key_to(1);  // Take over here
  key(SDL_SCANCODE_RETURN);
  until([this] { return practising() && mode_ == Mode::kGame; }, 20, "practice");
  S_.push_back(wait(20));
  S_.push_back([this, step] {
    const bool ok = practising() && rec_.practice.rfind("take over at " + std::to_string(g.take_frame), 0) == 0;
    std::string note;
    shoot("board-screen-practise.png", note);
    step("practise", ok, "practise.png",
         ok ? "Take over here on the shared run began practice at frame " + std::to_string(g.take_frame)
            : "practice did NOT begin where the shared run stood (\"" + rec_.practice + "\")");
    return true;
  });
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(10));
  key_to_last();  // Quit to menu
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->page() == Page::kTitle && mode_ == Mode::kMenu && !practising(); }, 20, "the title menu");

  // race: the top run's ghost.
  key_to(2);
  key(SDL_SCANCODE_RETURN);
  key(SDL_SCANCODE_E);  // from Yours to Top scores
  until([this] { return ui_->board_tab() == 0 && board_view_.list == 0 && !board_view_.rows.empty() && !board_view_.ask.asking; },
        15, "the top");
  key(SDL_SCANCODE_RETURN);
  until([this] { return board_view_.run_in; }, 15, "the run's panel");
  key(SDL_SCANCODE_DOWN);
  key(SDL_SCANCODE_RETURN);  // Race its ghost
  S_.push_back(wait(2));
  S_.push_back([this] {
    std::string note;
    if (board_view_.race_making) shoot("board-screen-race-making.png", note);
    return true;
  });
  until([this] { return mode_ == Mode::kGame || !board_view_.race_problem.empty(); }, 60, "the ghost made");
  S_.push_back(wait(20));
  S_.push_back([this, step] {
    const auto named = settings_.ghost_name.find("ibara");
    const std::string want = format(tr(S::kSharedRacing), {kName});
    const bool ok = mode_ == Mode::kGame && settings_.ghost == GhostChoice::kFile && named != settings_.ghost_name.end() &&
                    named->second == want && ghost_track_ != nullptr && !practising();
    step("race", ok, "race-making.png",
         ok ? "its ghost made and chosen (\"" + want + "\"), in play to race it"
            : "NOT raced: " + (board_view_.race_problem.empty() ? std::string("the ghost was not chosen")
                                                               : board_view_.race_problem));
    return true;
  });
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(10));
  key_to_last();  // Quit to menu
  key(SDL_SCANCODE_RETURN);
  until([this] { return ui_->page() == Page::kTitle && mode_ == Mode::kMenu; }, 20, "the title menu");

  // save: by the mouse.
  key_to(2);
  key(SDL_SCANCODE_RETURN);
  key(SDL_SCANCODE_E);  // from Yours to Top scores
  until([this] { return !board_view_.rows.empty() && !board_view_.ask.asking; }, 15, "the top");
  key(SDL_SCANCODE_RETURN);
  until([this] { return board_view_.run_in; }, 15, "the run's panel");
  S_.push_back(wait(10));
  click(22, 2);  // Save to my replays
  until([this] { return board_view_.run_saved; }, 10, "the run kept");
  key(SDL_SCANCODE_ESCAPE);
  key(SDL_SCANCODE_ESCAPE);
  key_to(2);
  key(SDL_SCANCODE_RETURN);
  S_.push_back(wait(30));
  S_.push_back([this, step] {
    bool fetched = false;
    for (const FetchedRun &f : list_fetched_runs(opt_.data, "ibara")) fetched = fetched || f.run.code == g.code;
    const UiState st = ui_state();
    int at = -1;
    for (size_t i = 0; i < st.replays.size(); ++i)
      if (st.replays[i].from_board == kName) at = static_cast<int>(i);
    if (at >= 0) ui_->set_selection(Page::kReplays, at);
    std::string note;
    for (int i = 0; i < 8; ++i) {
      ui_frames_ += 600;
      render();
    }
    const bool shot = shoot("board-screen-replays-kept.png", note);
    const bool ok = fetched && at >= 0 && shot && list_replays(replays_dir(opt_.data, "ibara")).size() == 2;
    step("save", ok, "replays-kept.png",
         std::string(fetched ? "kept in the board's own folder" : "NOT kept") + "; " +
             (at >= 0 ? "on the replays page as " + std::string(kName) + "'s" : "NOT on the replays page") +
             "; the player's own replays folder holds " +
             std::to_string(list_replays(replays_dir(opt_.data, "ibara")).size()) + " (the two of their own)");
    return true;
  });
  key(SDL_SCANCODE_ESCAPE);

  // quiet: offline, empty, switched off.
  S_.push_back([] {
    g.fake->mode = Fake::kOffline;
    return true;
  });
  key_to(2);
  key(SDL_SCANCODE_RETURN);
  key(SDL_SCANCODE_E);  // from Yours to Top scores
  until([this] { return board_view_.ask.failed; }, 15, "offline");
  S_.push_back(wait(30));
  S_.push_back([this, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-offline.png", boxes, w, h);
    const std::string said = board_problem_text(BoardProblem::kOffline);
    g.notes = board_view_.ask.failed && board_view_.ask.problem == said && drawn(boxes, said)
                  ? "offline: \"" + said + "\"; "
                  : "offline NOT said; ";
    g.fake->mode = Fake::kEmpty;
    g.requests0 = g.fake->requests.load();
    return true;
  });
  key(SDL_SCANCODE_TAB);  // Refresh
  until([this] { return !board_view_.ask.asking && !board_view_.ask.failed; }, 15, "an empty list");
  S_.push_back(wait(30));
  S_.push_back([this, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-empty.png", boxes, w, h);
    const bool asked = g.fake->requests.load() > g.requests0;
    g.notes += board_view_.rows.empty() && drawn(boxes, tr(S::kSharedEmpty)) && asked
                   ? "Refresh asked again: empty, said; "
                   : "the empty list NOT said after Refresh; ";
    return true;
  });
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back([this] {
    board_.reset();  // a new session: the address asked again
    g.fake->mode = Fake::kOff;
    return true;
  });
  key(SDL_SCANCODE_RETURN);
  key(SDL_SCANCODE_E);
  until([this] { return board_view_.ask.switched_off; }, 15, "switched off");
  S_.push_back(wait(30));
  S_.push_back([this, step, ink_now, drawn] {
    std::vector<InkBox> boxes;
    int w = 0, h = 0;
    ink_now("board-screen-off.png", boxes, w, h);
    const bool off = board_view_.ask.switched_off && board_view_.ask.message == kMessage && drawn(boxes, kMessage) &&
                     drawn(boxes, board_problem_text(BoardProblem::kSwitchedOff));
    g.notes += off ? "switched off, with the board's message" : "switched off NOT said with its message";
    step("quiet", g.notes.find("NOT") == std::string::npos, "offline.png", g.notes);
    g.notes.clear();
    return true;
  });

  // leave: the board asked and never answering; Back.
  key(SDL_SCANCODE_ESCAPE);
  S_.push_back([this] {
    board_.reset();
    g.fake->mode = Fake::kHang;
    return true;
  });
  key(SDL_SCANCODE_RETURN);
  key(SDL_SCANCODE_E);
  until([this] { return ui_->page() == Page::kBoard && board_view_.ask.asking; }, 10, "the list being asked for");
  S_.push_back(wait(30));
  S_.push_back([this] {
    g.t0 = SDL_GetTicksNS();
    g.requests0 = g.fake->cancelled.load();
    push_key(window_, SDL_SCANCODE_ESCAPE, true);
    push_key(window_, SDL_SCANCODE_ESCAPE, false);
    return true;
  });
  S_.push_back([this] { return ui_->page() == Page::kTitle || st_->stage_frames > 200; });
  S_.push_back([] {
    g.leave_ms = wall_ms(g.t0);
    return true;
  });
  until([] { return g.fake->cancelled.load() > g.requests0; }, 5, "the request cancelled");
  S_.push_back([this, step] {
    const bool left = ui_->page() == Page::kTitle && g.leave_ms < 500;
    const bool cancelled = g.fake->cancelled.load() > g.requests0;
    step("leave", left && cancelled, "",
         (left ? "left in " + std::to_string(g.leave_ms) + " ms while the board did not answer"
               : "did NOT leave at once (" + std::to_string(g.leave_ms) + " ms)") +
             std::string(cancelled ? ", its request cancelled" : ", its request NOT cancelled"));
    g.fake->mode = Fake::kNormal;
    return true;
  });

  // pictures: the pages, wide and upright, in English and Japanese.
  S_.push_back([this, step, ink_now, replay_index] {
    const SDL_Point canvas = test_canvas_;
    const std::string keep_lang = language();
    std::vector<std::string> wrong;
    int pictures = 0;
    const BoardView keep_view = board_view_;
    const bool keep_told = settings_.share_told;
    if (g.top_rows.size() < 20) wrong.push_back("NO list of runs to show (" + std::to_string(g.top_rows.size()) + " rows)");
    for (const bool tall : {false, true})
      for (const char *lang : {"en", "ja"}) {
        test_canvas_ = tall ? SDL_Point{1080, 1920} : SDL_Point{1920, 1080};
        set_language(lang);
        const std::string tag = std::string(tall ? "tall-" : "wide-") + lang;
        auto settle = [this] {
          for (int i = 0; i < 8; ++i) {
            ui_frames_ += 600;
            render();
          }
        };
        auto measure = [&](const std::string &page) {
          std::vector<InkBox> boxes;
          int w = 0, h = 0;
          const std::string file = "board-screen-" + page + "-" + tag + ".png";
          if (ink_now(file, boxes, w, h)) ++pictures;
          else wrong.push_back(tag + " " + page + ": NO picture");
          for (const std::string &p : selftest::ink_problems(boxes, w, h)) wrong.push_back(tag + " " + page + ": " + p);
          if (boxes.size() < 4) wrong.push_back(tag + " " + page + ": hardly any words drawn");
        };
        // The title menu, its Replays entry among six.
        ui_->open(Page::kTitle);
        ui_->set_selection(Page::kTitle, 2);
        settle();
        measure("title");
        // The list, with the widest name.
        board_view_ = BoardView{};
        board_view_.rows = g.top_rows;
        board_view_.more = true;
        ui_->open(Page::kTitle);
        ui_->set_board_tab(0);
        ui_->push(Page::kBoard);
        ui_->set_board_row(1);
        settle();
        measure("list");
        if (!tall && lang == std::string("en")) {
          // The list as README.md shows it (docs/images/shared-runs.jpg): the same made-up runs without the width
          // test's name (the toast of the steps before is long gone by settle's clock), the first row chosen. Held to
          // the same rule as the others, every line inside its box; not one of the 24.
          const BoardView keep_rows = board_view_;
          board_view_.rows.clear();
          for (const BoardRowView &r : g.top_rows)
            if (r.name.find("WWWW") == std::string::npos) board_view_.rows.push_back(r);
          ui_->set_board_row(0);
          settle();
          std::vector<InkBox> boxes;
          int w = 0, h = 0;
          if (!ink_now("board-screen-list-readme.png", boxes, w, h)) wrong.push_back("the README's list: NO picture");
          for (const std::string &p : selftest::ink_problems(boxes, w, h)) wrong.push_back("the README's list: " + p);
          board_view_ = keep_rows;
          ui_->set_board_row(1);
          settle();
        }
        // A run opened over it.
        board_view_.run_in = true;
        if (!g.top_rows.empty()) board_view_.run = g.top_rows[1 % g.top_rows.size()];
        board_view_.run_length = shown_length(150.4);
        ui_->push(Page::kBoardRun);
        settle();
        measure("run");
        // The code's tab, half typed.
        ui_->open(Page::kTitle);
        ui_->push(Page::kBoard);
        ui_->set_board_tab(2);
        ui_->set_board_typed_code("HJKM5");
        settle();
        measure("code");
        // Share: the tell page over the replays (the casual replay: its reason too), and a shared replay's code.
        refresh_replays();
        settings_.share_told = false;
        board_view_ = BoardView{};
        ui_->open(Page::kTitle);
        ui_->push(Page::kReplays);
        ui_->set_selection(Page::kReplays, std::max(0, replay_index(g.casual)));
        render();
        ui_->nav(Nav::kAlt, Device::kKeyboard);
        ui_->nav(Nav::kConfirm, Device::kKeyboard);
        settle();
        measure("share-tell");
        ui_->open(Page::kTitle);
        ui_->push(Page::kReplays);
        ui_->set_selection(Page::kReplays, std::max(0, replay_index(g.plain)));
        render();
        ui_->nav(Nav::kAlt, Device::kKeyboard);
        ui_->nav(Nav::kConfirm, Device::kKeyboard);
        settle();
        measure("share-shared");
      }
    set_language(keep_lang);
    test_canvas_ = canvas;
    settings_.share_told = keep_told;
    board_view_ = keep_view;
    ui_->open(Page::kTitle);
    render();
    present();
    step("pictures", wrong.empty() && pictures == 24, "list-wide-en.png",
         std::to_string(pictures) + " pictures (the title menu, the list, a run, the code, Share's two pages; wide and "
                                    "upright, English and Japanese)" +
             (wrong.empty() ? ": every line inside its box, none over another" : ": " + selftest::listed(wrong, 6)));
    return true;
  });
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

namespace {

void board_screen_start(SelftestRun &run) {
  const size_t before = run.log.steps.size();
  if (!run.options.game) {
    for (const char *s : kSteps) run.log.steps.push_back({std::string("board-screen-") + s, false, "", "no ROM set given"});
    return;
  }
  run.guided_start(kPhase, "selftest-board-screen");
  for (const char *s : kSteps) {
    bool seen = false;
    for (size_t i = before; i < run.log.steps.size(); ++i) seen = seen || run.log.steps[i].name == std::string("board-screen-") + s;
    if (!seen) run.log.steps.push_back({std::string("board-screen-") + s, false, "", "its start ended before this step"});
  }
}

[[maybe_unused]] const bool kGroupSteps = selftest_steps([](int p) { return p == kPhase; }, &App::group_steps<BoardScreenSteps>);
[[maybe_unused]] const bool kGroup = selftest_group("board-screen", 372, board_screen_start);

}  // namespace

}  // namespace rg
