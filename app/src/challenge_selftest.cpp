// Challenges' self-test (docs/plans/m5, `challenge-files`): the groups challenges (Ibara), challenges-blk and
// challenges-pink, one start each (phases 99 to 101; the other games' where ROSEGARDEN_SELFTEST_ROMS holds their sets,
// else their steps reported skipped).
//
// Each start: the file read and written, and refused in words for each thing a stranger's file can get wrong; a
// thousand damaged files, each refused or read as the same challenge, and one dropped on the window refused on the
// page; one made on the Practice page (the pad's Add on From a stage, rules changed, a name and a line typed as the
// system hands text over, saved); one dropped on the window, shown and started; played to its goal with every rule kept
// (the shot held), its end, its proof checked again by the page and holding; each rule broken in turn (the time, a
// bomb, a life, the ship or the option type); a boss beaten (its health set low, as a write the proof records) and the
// same boss with a score not reached; proofs tampered with (an input changed, the verdict edited, a write in play) each
// refused; the pages in both languages, wide and upright.
#include <algorithm>
#include <fstream>
#include <memory>

#include "app.h"
#include "challenge.h"
#include "challenge_judge.h"
#include "gadgets.h"
#include "ink_log.h"
#include "machine_engine.h"
#include "practice_state.h"
#include "replay_check.h"
#include "screen.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "sha256.h"
#include "utf8.h"

namespace rg {
namespace {

using selftest::push_key;

// The practice screen's are 93 to 95, the replay screen's 96 to 98.
constexpr int kPhase = 99, kBlkPhase = 100, kPinkPhase = 101;
constexpr long long kFirstScore = 10;  // the goal of the challenge played to its end: any enemy shot down
constexpr uint32_t kBossScore = 100000;  // a stage's boss's core is worth this or more (findings.md, "Bosses")

const char *game_of(int phase) { return phase == kBlkPhase ? "ibarablk" : phase == kPinkPhase ? "pinkswts" : "ibara"; }
std::string prefix(int phase) {
  return phase == kBlkPhase ? "challenges-blk-" : phase == kPinkPhase ? "challenges-pink-" : "challenges-";
}
const char *const kSteps[] = {"file",  "refused", "make", "drop",    "kept",
                              "plate", "proof",   "broken", "boss", "pictures"};

uint64_t wall_s(uint64_t from) { return (SDL_GetTicksNS() - from) / 1000000000ull; }

// A start at stage `stage` (its boss with `boss`) with every value the game has, as the Practice page would make it.
PracticeSetup full_start(const PracticeGame &g, int stage, bool boss) {
  PracticeSetup s;
  s.stage = stage;
  s.boss = boss;
  s.lives = std::min(2, g.most_lives);
  if (g.has(PracticeValue::kBombs)) s.bombs = std::min(1, g.most_bombs);
  if (g.has(PracticeValue::kPower)) s.power = g.most_power;
  if (g.has(PracticeValue::kOptions)) s.options = g.most_options;
  if (g.has(PracticeValue::kOptions) && g.has(PracticeValue::kOptionType) && g.option_types > 0) s.option_type = 0;
  if (g.has(PracticeValue::kMedal)) s.medal = 0;
  if (g.has(PracticeValue::kShield)) s.shield = g.most_shield;
  s.rank = 0xFFFFFF;
  return s;
}

bool offers_ship(const PracticeGame &g) { return g.ships > 1 && g.ship_step; }
bool offers_shot(const PracticeGame &g) {
  return g.has(PracticeValue::kOptions) && g.has(PracticeValue::kOptionType) && g.option_types > 0;
}

// The text with its first `from` replaced by `to` (once).
std::string replaced(std::string s, const std::string &from, const std::string &to) {
  const size_t at = s.find(from);
  if (at != std::string::npos) s.replace(at, from.size(), to);
  return s;
}

// The text's check line made right for what it holds now (a challenge edited and then signed, as a tool would).
std::string resigned(const std::string &text) {
  std::string body;
  size_t at = 0;
  while (at < text.size()) {
    size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    const std::string line = text.substr(at, end - at);
    if (line.rfind("check", 0) != 0 && line.rfind("#", 0) != 0) body += line + "\n";
    at = end + 1;
  }
  return body + "check = \"" + sha256_hex(body).substr(0, 16) + "\"\n";
}

struct Probe {
  std::string notes;
  uint64_t wait_from = 0;
  std::string drop_path;  // kept alive while its event is read
  std::string typed1, typed2;
  Challenge first;        // the one dropped and played to its goal
  std::filesystem::path first_proof;
  std::filesystem::path boss_proof;
  int broken_i = 0;
  std::vector<std::pair<std::string, ChallengeWhy>> broken;  // each challenge to break, by name, and why it should end
  std::string broken_notes;
  bool broken_ok = true;
  bool broken_shot = false;
  uint64_t act_at = 0;   // the frame the try acts at (a press, a write)
  int max_shield = -1;   // the boss's try: the highest shield read (Pink Sweets), -1 for none
  uint64_t lost_at = 0, wrote_at = 0;  // the boss's try: the frame a life was first seen lost, its health first set
  bool acted = false;
  int boss_round = 0;
  std::string boss_notes;
  bool boss_ok = true;
  std::string proof_notes;
  bool proof_ok = true;
};
Probe g;

}  // namespace

namespace {
struct ChallengeSteps;
}  // namespace

template <>
void App::group_steps<ChallengeSteps>() {
  auto &S_ = st_->script;
  const int phase = opt_.selftest_phase;
  const std::string pre = prefix(phase);
  const std::string id = game_of(phase);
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
  auto pad = [&](SDL_GamepadButton b) {
    S_.push_back([this, b] {
      if (st_->pad && st_->stage_frames == 0) SDL_SetJoystickVirtualButton(st_->pad, b, true);
      if (st_->stage_frames < 3) return false;
      if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, false);
      return true;
    });
    S_.push_back(wait(5));
  };
  auto key_to = [&](std::function<int()> want) {
    S_.push_back([this, want] {
      const int w = want(), at = ui_->selection(ui_->page());
      if (w < 0 || at == w || st_->stage_frames > 400) return true;
      if (st_->stage_frames % 4 == 0) {
        push_key(window_, at > w ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > w ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  auto until = [&](std::function<bool()> done, uint64_t seconds, std::string what) {
    S_.push_back([this] {
      g.wait_from = SDL_GetTicksNS();
      return true;
    });
    S_.push_back([this, done, seconds, what] {
      if (done()) return true;
      if (wall_s(g.wait_from) < seconds) return false;
      g.notes += "gave up waiting for " + what + " after " + std::to_string(seconds) + " s; ";
      return true;
    });
  };
  // Text handed over as the system does while a name or line is typed.
  auto type = [&](std::string *text) {
    S_.push_back([this, text] {
      SDL_Event e{};
      e.type = SDL_EVENT_TEXT_INPUT;
      e.text.windowID = SDL_GetWindowID(window_);
      e.text.text = text->c_str();
      SDL_PushEvent(&e);
      return true;
    });
    S_.push_back(wait(4));
  };
  // A dropped file, as the system says one was dropped on the window.
  auto drop = [&](std::function<std::filesystem::path()> file) {
    S_.push_back([this, file] {
      g.drop_path = path_to_utf8(file());
      SDL_Event e{};
      e.type = SDL_EVENT_DROP_FILE;
      e.drop.windowID = SDL_GetWindowID(window_);
      e.drop.data = g.drop_path.c_str();
      SDL_PushEvent(&e);
      return true;
    });
    S_.push_back(wait(8));
  };
  // The fast-forward key held (as the player's), the board's frames many a loop; and let go.
  auto fast = [this](bool on) {
    st_->fast_frames = on ? 6 : 0;
    const Binding &b = settings_.controls.bind[bind_index(Sys::kFastForward)];
    push_key(window_, b.keys.empty() ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(b.keys[0].c_str()), on);
  };
  // A write to the board in play kept in the credit's recording, as practice's own are (so its replay plays it).
  auto write = [this](uint32_t address, std::vector<uint8_t> bytes) {
    const ReplayPoke p{machine_->frame() + 1, address, std::move(bytes)};
    apply_poke(*machine_, p);
    rec_.pokes.push_back(p);
  };
  // A challenge written into the folder; its place in the list read again.
  auto put = [this](const Challenge &c) {
    std::error_code ec;
    std::filesystem::create_directories(challenges_dir(), ec);
    std::ofstream(challenges_dir() / path_from_utf8(challenge_file_name(c)), std::ios::binary) << challenge_text(c);
    challenge_list();
    const std::string check = challenge_check(c);
    for (size_t i = 0; i < practice_->challenges.size(); ++i)
      if (challenge_check(practice_->challenges[i].c) == check) return static_cast<int>(i);
    return -1;
  };
  auto playing = [this] {
    return practising() && practice_->challenge && !practice_->challenge_ended && mode_ == Mode::kGame;
  };

  g = Probe{};
  const PracticeGame *pgp = practice_game(id);
  if (!pgp) return;
  // The game's practice table (a static of practice.cpp's): the steps hold a copy.
  const PracticeGame pg = *pgp;
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) || SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame() && ui_->page() == Page::kTitle; });
  S_.push_back(wait(10));

  // challenges-file: written and read back; each thing a stranger's file can get wrong refused in words, in both
  // languages; its words shown plain and cut.
  S_.push_back([this, step, id, pg] {
    std::string notes;
    bool ok = true;
    auto bad = [&](const std::string &s) {
      ok = false;
      notes += s + "; ";
    };
    Challenge c;
    c.game = id;
    c.name = "Ten points, clean";
    c.text = "Shoot the first thing that comes. No bombs, no misses.";
    c.start = full_start(pg, 1, false);
    // Pink Sweets: the shield fills while the shot is let go, and the shot pressed on a full one sets it off (a bomb,
    // as the rules count one); started empty and the shot held, it never fills.
    if (c.start.shield) c.start.shield = 0;
    c.goal = ChallengeGoal::kScore;
    c.score = kFirstScore;
    c.seconds = 120;
    c.no_bombs = c.no_miss = true;
    c.same_ship = offers_ship(pg);
    c.same_shot = offers_shot(pg);
    g.first = c;
    const std::string text = challenge_text(c);
    Challenge back;
    if (auto r = parse_challenge(text, back)) bad("its own file is refused: " + r->words_en());
    else if (challenge_canonical(back) != challenge_canonical(c)) bad("read back it is not the same challenge");
    const std::string check = challenge_check(c);
    if (check.size() != 16 || text.find("check = \"" + check + "\"") == std::string::npos) bad("the check line is wrong");
    if (text.find("\nrules = [\"score 10\", \"time 120\", \"no-bombs\", \"no-miss\"") == std::string::npos)
      bad("the rules are not written as the format says");
    notes += "written and read back the same (" + std::to_string(text.size()) + " bytes, check " + check + "); ";
    // Refused, each for its own reason, the reason's words in English and Japanese.
    const char *other_key = id == "ibara" ? "custom = 1" : id == "ibarablk" ? "option_type = 0" : "bombs = 1";
    const char *other_rule = offers_ship(pg) ? "same-shot" : "same-ship";
    struct Case {
      const char *what;
      std::string text;
      S why;
    };
    const std::string big(kChallengeFileMost + 10, '#');
    const std::vector<Case> cases = {
        {"newer", replaced(text, "challenge = 1", "challenge = 2") + "colour = \"red\"\n", S::kChallengeBadNewer},
        {"unknown rule", resigned(replaced(text, "\"no-miss\"", "\"no-continue\"")), S::kChallengeBadRule},
        {"rule of another game", resigned(replaced(text, "\"no-miss\"", std::string("\"") + other_rule + "\"")),
         S::kChallengeBadRuleGame},
        {"unknown key", resigned(text + "colour = 3\n"), S::kChallengeBadUnknown},
        {"twice", resigned(replaced(text, "stage = 1\n", "stage = 1\nstage = 1\n")), S::kChallengeBadTwice},
        {"out of range", resigned(replaced(text, "lives = 2", "lives = 99")), S::kChallengeBadValue},
        {"not in the game", resigned(replaced(text, "stage = 1\n", std::string("stage = 1\n") + other_key + "\n")),
         S::kChallengeBadNotInGame},
        {"game unknown", resigned(replaced(text, "game = \"" + id + "\"", "game = \"galaga\"")), S::kChallengeBadGame},
        {"too big", big, S::kChallengeBadTooBig},
        {"not UTF-8", replaced(text, "Ten points", "Ten \xC3\x28points"), S::kChallengeBadText},
        {"a NUL", replaced(text, "Ten points", std::string("Ten\0points", 10)), S::kChallengeBadText},
        {"check sum", replaced(text, "Ten points", "Ten Points"), S::kChallengeBadCheck},
        {"goal unknown", resigned(replaced(text, "goal = \"score\"", "goal = \"survive\"")), S::kChallengeBadGoal},
        {"missing", resigned(replaced(text, "lives = 2\n", "")), S::kChallengeBadMissing},
        {"not a challenge", "[general]\nvolume = 3\n", S::kChallengeBadNotOne},
        {"a line", replaced(text, "stage = 1\n", "stage 1\n"), S::kChallengeBadLine},
    };
    const std::string keep = language();
    int refused = 0;
    std::string words_en, words_ja;
    for (const Case &k : cases) {
      Challenge out;
      const std::optional<ChallengeRefusal> r = parse_challenge(k.text, out);
      if (!r) {
        bad(std::string(k.what) + ": NOT refused");
        continue;
      }
      if (r->why != k.why) {
        bad(std::string(k.what) + ": refused for another reason: " + r->words_en());
        continue;
      }
      set_language("en");
      const std::string en = r->words();
      set_language("ja");
      const std::string ja = r->words();
      if (en.empty() || ja.empty() || en == ja || (!r->what.empty() && (en.find(r->what) == std::string::npos ||
                                                                         ja.find(r->what) == std::string::npos)))
        bad(std::string(k.what) + ": its words are not in both languages with what they name");
      ++refused;
      if (std::string(k.what) == "newer") {
        words_en = en;
        words_ja = ja;
      }
    }
    set_language(keep);
    notes += std::to_string(refused) + " of " + std::to_string(cases.size()) +
             " made-up files refused, each for its reason (a newer one: \"" + words_en + "\" / \"" + words_ja + "\"); ";
    // The words shown plain: control characters, line breaks and direction marks out, cut with an ellipsis.
    Challenge odd = c;
    odd.name = "Left\xE2\x80\xAEthgir\t\x1B[31mred\nline " + std::string(60, 'x');
    odd.text = std::string(300, 'y');
    Challenge oddback;
    if (auto r = parse_challenge(challenge_text(odd), oddback)) {
      bad("a challenge with odd words is refused: " + r->words_en());
    } else {
      const std::string shown = challenge_shown(oddback.name, kNameMost), line = challenge_shown(oddback.text, kTextMost);
      size_t n = 0, nl = 0;
      bool plain = true;
      for (size_t i = 0; i < shown.size(); ++n) {
        const char32_t cp = next_code_point(shown, i);
        plain = plain && cp >= 0x20 && cp != 0x7F && cp != 0x202E;
      }
      for (size_t i = 0; i < line.size(); ++nl) next_code_point(line, i);
      if (!plain || n > kNameMost || nl > kTextMost || line.find("…") == std::string::npos)
        bad("odd words are NOT shown plain and cut (\"" + shown + "\")");
      else
        notes += "odd words shown as \"" + shown + "\"; ";
    }
    step("file", ok, "", notes);
    return true;
  });

  // challenges-refused: a thousand damaged files, each refused in words or read as the very same challenge.
  S_.push_back([this, step] {
    const std::string text = challenge_text(g.first);
    const std::string canon = challenge_canonical(g.first);
    uint64_t x = 0x9E3779B97F4A7C15ull ^ static_cast<uint64_t>(opt_.selftest_phase);
    auto rnd = [&x](size_t n) {
      x ^= x << 13;
      x ^= x >> 7;
      x ^= x << 17;
      return n ? static_cast<size_t>(x % n) : 0;
    };
    auto lines_of = [](const std::string &s) {
      std::vector<std::string> v;
      size_t at = 0;
      while (at <= s.size()) {
        size_t end = s.find('\n', at);
        if (end == std::string::npos) end = s.size();
        v.push_back(s.substr(at, end - at));
        at = end + 1;
      }
      return v;
    };
    auto joined = [](const std::vector<std::string> &v) {
      std::string s;
      for (size_t i = 0; i < v.size(); ++i) s += (i ? "\n" : "") + v[i];
      return s;
    };
    int refused = 0, same = 0, wrong = 0, wordless = 0;
    std::string first_wrong;
    for (int i = 0; i < 1000; ++i) {
      std::string t = text;
      const int kinds = 1 + static_cast<int>(rnd(3));  // one to three damages
      for (int k = 0; k < kinds && !t.empty(); ++k) {
        switch (rnd(8)) {
          case 0: t[rnd(t.size())] ^= static_cast<char>(1 << rnd(8)); break;
          case 1: t.erase(rnd(t.size()), 1); break;
          case 2: t.insert(rnd(t.size() + 1), 1, static_cast<char>(rnd(256))); break;
          case 3: t.resize(rnd(t.size())); break;
          case 4: {
            std::vector<size_t> digits;
            for (size_t j = 0; j < t.size(); ++j)
              if (t[j] >= '0' && t[j] <= '9') digits.push_back(j);
            if (!digits.empty()) t[digits[rnd(digits.size())]] = static_cast<char>('0' + rnd(10));
            break;
          }
          case 5: {
            std::vector<std::string> v = lines_of(t);
            const size_t j = rnd(v.size());
            v.insert(v.begin() + static_cast<long>(j), v[j]);
            t = joined(v);
            break;
          }
          case 6: {
            std::vector<std::string> v = lines_of(t);
            v.erase(v.begin() + static_cast<long>(rnd(v.size())));
            t = joined(v);
            break;
          }
          default: {
            std::vector<std::string> v = lines_of(t);
            std::swap(v[rnd(v.size())], v[rnd(v.size())]);
            t = joined(v);
            break;
          }
        }
      }
      Challenge out;
      (void)looks_like_challenge(t);
      if (const std::optional<ChallengeRefusal> r = parse_challenge(t, out)) {
        ++refused;
        if (r->words().empty()) ++wordless;
      } else if (challenge_canonical(out) == canon) {
        ++same;  // a comment, a space or the order of its lines changed: the challenge is the same
      } else {
        ++wrong;
        if (first_wrong.empty()) first_wrong = t;
      }
    }
    g.notes = std::to_string(refused) + " of 1000 damaged files refused in words, " + std::to_string(same) +
              " read as the same challenge (a comment, a space or the order of lines changed), " + std::to_string(wrong) +
              " read as ANOTHER" + (wordless ? ", " + std::to_string(wordless) + " refused WITHOUT words" : "") + "; ";
    if (wrong) g.notes += "the first: " + challenge_shown(first_wrong, 200) + "; ";
    g.broken_ok = wrong == 0 && wordless == 0 && refused >= 900 && refused + same == 1000;
    // One damaged file dropped on the window: on the title menu a toast says why and the menu stays; another kind of
    // file (a ROM set's zip) is left alone; on the Practice page, the page says why, where a file is opened.
    std::ofstream(opt_.data / "damaged.rgchallenge", std::ios::binary) << replaced(text, "Ten points", "Tea points");
    std::ofstream(opt_.data / "a-set.zip", std::ios::binary) << std::string("PK\x03\x04", 4) << std::string(9000, 'x');
    ui_->open(Page::kTitle);
    return true;
  });
  S_.push_back(wait(4));
  drop([this] { return opt_.data / "damaged.rgchallenge"; });
  S_.push_back(wait(10));
  S_.push_back([this] {
    const bool stayed = ui_->page() == Page::kTitle;
    const bool told = practice_ && !practice_->challenge_refused.empty() &&
                      ui_->toast_text() == practice_->challenge_refused;
    g.notes += std::string("a damaged file dropped on the title menu: ") + (stayed ? "the menu stays" : "the menu LEFT") +
               (told ? ", a toast says \"" + ui_->toast_text() + "\"" : ", NO toast saying why") + "; ";
    g.broken_ok = g.broken_ok && stayed && told;
    if (practice_) practice_->challenge_refused.clear();
    ui_->toast(" ");
    return true;
  });
  drop([this] { return opt_.data / "a-set.zip"; });
  S_.push_back(wait(10));
  S_.push_back([this] {
    const bool alone = ui_->page() == Page::kTitle && (!practice_ || practice_->challenge_refused.empty()) &&
                       ui_->toast_text() == " ";
    g.notes += std::string("a zip dropped: ") + (alone ? "left alone" : "NOT left alone") + "; ";
    g.broken_ok = g.broken_ok && alone;
    challenge_select(Challenge{});  // the Practice page's Challenges tab
    return true;
  });
  until([this] { return ui_->page() == Page::kPractice && practice_ && practice_->page; }, 30, "the Practice page");
  S_.push_back(wait(10));
  drop([this] { return opt_.data / "damaged.rgchallenge"; });
  S_.push_back(wait(30));
  S_.push_back([this, step] {
    const bool on_page = ui_->page() == Page::kPractice && ui_->practice_tab() == 2 && practice_ &&
                         ui_->challenge_selected() == static_cast<int>(practice_->challenges.size());
    const bool said = practice_ && !practice_->challenge_refused.empty();
    std::string note;
    const bool shot = shoot(prefix(opt_.selftest_phase) + "refused.png", note);
    g.notes += std::string("dropped on the Practice page: ") +
               (on_page && said ? "the Challenges tab says \"" + practice_->challenge_refused + "\""
                                : "NOT refused on the page");
    step("refused", g.broken_ok && on_page && said && shot, "refused.png", g.notes);
    g.notes.clear();
    g.broken_ok = true;
    return true;
  });

  // challenges-make: From a stage, the pad's Add; the time a step on twice, no life lost on, a name and a line typed,
  // saved: in the folder, read back as made, selected on the Challenges tab.
  until([this] { return practice_ && !practice_->entries.empty() && practice_->entries[0].picture; }, 150,
        "stage 1's picture");
  S_.push_back([this] {
    PracticeChoice c = ui_->practice_choice();
    c.tab = 0;
    c.entry = 0;
    c.set = false;
    ui_->set_practice_choice(c);
    return true;
  });
  S_.push_back(wait(6));
  pad(SDL_GAMEPAD_BUTTON_WEST);
  until([this] { return ui_->page() == Page::kChallengeMake; }, 10, "the page that makes a challenge");
  key_to([] { return 2; });  // Time
  key(SDL_SCANCODE_RIGHT);
  key(SDL_SCANCODE_RIGHT);
  key_to([] { return 4; });  // No life lost
  key(SDL_SCANCODE_RETURN);
  key_to([this] { return ui_->challenge_make_rows() - 3; });  // Name
  key(SDL_SCANCODE_RETURN);
  S_.push_back([this] {
    g.typed1 = "Stage 1 \xE7\x81\xAB clean";  // with a kanji, as an input method hands it over
    g.typed2 = "Sixty seconds,\x07 no misses.";  // a control character among it, left out
    // What was there taken away first, a character at a time, as Backspace does.
    for (int i = 0; i < 80; ++i) ui_->type_key(SDL_SCANCODE_BACKSPACE);
    return true;
  });
  type(&g.typed1);
  key(SDL_SCANCODE_RETURN);
  key_to([this] { return ui_->challenge_make_rows() - 2; });  // Line of text
  key(SDL_SCANCODE_RETURN);
  type(&g.typed2);
  S_.push_back(wait(8));
  S_.push_back([this] {
    std::string note;
    shoot(prefix(opt_.selftest_phase) + "make.png", note);
    return true;
  });
  key(SDL_SCANCODE_RETURN);
  key_to([this] { return ui_->challenge_make_rows() - 1; });  // Save
  key(SDL_SCANCODE_RETURN);
  S_.push_back(wait(10));
  S_.push_back([this, step, pg] {
    const Challenge &d = ui_->challenge_draft();
    std::string notes;
    bool ok = true;
    const std::filesystem::path file = challenges_dir() / path_from_utf8(challenge_file_name(d));
    Challenge back;
    const std::optional<ChallengeRefusal> r = load_challenge(file, back);
    if (r) {
      ok = false;
      notes += "the file saved is NOT read back: " + r->words_en() + "; ";
    } else {
      const bool as_made = back.name == "Stage 1 \xE7\x81\xAB clean" && back.text == "Sixty seconds, no misses." &&
                           back.goal == ChallengeGoal::kStage && back.seconds == 60 && back.no_bombs && back.no_miss &&
                           back.start.stage == 1 && !back.start.boss && back.game == game_id();
      ok = ok && as_made;
      notes += std::string("saved as ") + path_to_utf8(file.filename()) + (as_made ? ", read back as made" :
               ", read back NOT as made (\"" + back.name + "\", \"" + back.text + "\", " + goal_name(back.goal) +
               ", " + std::to_string(back.seconds) + " s)") + "; ";
      // The start is the one the page showed.
      const PracticeSetup s = ui_->practice_setup();
      if (back.start.lives != s.lives || back.start.rank != s.rank || (pg.has(PracticeValue::kBombs) && back.start.bombs != s.bombs)) {
        ok = false;
        notes += "its start is NOT the page's; ";
      }
    }
    const bool listed = ui_->page() == Page::kPractice && ui_->practice_tab() == 2 && practice_ &&
                        ui_->challenge_selected() < static_cast<int>(practice_->challenges.size()) &&
                        practice_->challenges[static_cast<size_t>(ui_->challenge_selected())].c.name == back.name;
    ok = ok && listed;
    notes += listed ? "selected on the Challenges tab" : "NOT selected on the Challenges tab";
    step("make", ok, "make.png", notes);
    return true;
  });

  // challenges-drop: a challenge dropped on the window: kept in the folder as read, shown on the Challenges tab.
  S_.push_back([this] {
    ui_->open(Page::kTitle);  // from the title menu, as a player would have it
    std::ofstream(opt_.data / "shared.rgchallenge", std::ios::binary) << challenge_text(g.first);
    return true;
  });
  S_.push_back(wait(4));
  drop([this] { return opt_.data / "shared.rgchallenge"; });
  until([this] { return ui_->page() == Page::kPractice && ui_->practice_tab() == 2; }, 20, "the Challenges tab");
  S_.push_back(wait(30));
  S_.push_back([this, step] {
    const std::filesystem::path kept = challenges_dir() / path_from_utf8(challenge_file_name(g.first));
    Challenge back;
    const bool in_folder = !load_challenge(kept, back) && challenge_check(back) == challenge_check(g.first);
    const int sel = ui_->challenge_selected();
    const bool shown = practice_ && sel < static_cast<int>(practice_->challenges.size()) &&
                       challenge_check(practice_->challenges[static_cast<size_t>(sel)].c) == challenge_check(g.first);
    std::string note;
    const bool shot = shoot(prefix(opt_.selftest_phase) + "card.png", note);
    step("drop", in_folder && shown && shot, "card.png",
         std::string(in_folder ? "kept in the folder as " + path_to_utf8(kept.filename()) : "NOT kept in the folder") +
             (shown ? "; selected on the Challenges tab, its card showing what it asks" : "; NOT selected") + "; " +
             g.notes);
    g.notes.clear();
    return true;
  });

  // challenges-kept: started from the tab (Enter), played with the shot held until its goal: done, every rule kept,
  // the replay kept as proof.
  key(SDL_SCANCODE_RETURN);
  until([playing] { return playing(); }, 150, "the challenge's start");
  S_.push_back(wait(90));
  S_.push_back([this] {
    input_.press(ibara::Button::p1_b1, true);
    return true;
  });
  S_.push_back(wait(30));
  S_.push_back([this, fast, step] {
    std::string note;
    shoot(prefix(opt_.selftest_phase) + "play.png", note);
    // challenges-plate: the plate in play with a name of the most letters, wide and upright, in both languages: its
    // words beside the game (wide) or in the marks' strip (upright), never over the game, the name cut to fit.
    if (practice_ && practice_->challenge) {
      const std::string pre = prefix(opt_.selftest_phase);
      const std::string kept_name = practice_->challenge->name;
      const std::string kLong = "Forty letters of a name that goes on, on";
      practice_->challenge->name = kLong;
      const SDL_Point canvas = test_canvas_;
      const std::string keep_lang = language();
      std::vector<std::string> wrong;
      int words = 0;
      bool wrote = true;
      for (const bool tall : {false, true})
        for (const char *lang : {"en", "ja"}) {
          test_canvas_ = tall ? SDL_Point{1080, 1920} : SDL_Point{1920, 1080};
          set_language(lang);
          render();
          if (screen_.art_pending()) {
            screen_.finish_art(renderer_);
            render();
          }
          InkLog &log = ink_log();
          log.boxes.clear();
          log.regions.clear();
          log.on = true;
          render();
          log.on = false;
          const std::vector<InkBox> boxes = std::move(log.boxes);
          log.boxes.clear();
          std::vector<uint8_t> rgb;
          int w = 0, h = 0;
          if (!read_canvas(rgb, w, h)) rgb.clear();
          present();
          const ScreenLayout l = layout_screen(settings_, w, h);
          const MarksPlace m = marks_place(settings_, w, h, game_ ? gadget_set(game_->id) : 0);
          const std::string where = tall ? "the marks' strip" : "the marks beside the game";
          const SDL_FRect room = tall ? m.strip : SDL_FRect{0, 0, l.footprint.x, static_cast<float>(h)};
          const std::string tag = std::string(tall ? "upright " : "wide ") + lang;
          int here = 0;
          bool named = false;
          for (const InkBox &b : boxes) {
            if (b.region != where) continue;
            ++here;
            // The game's face sets its words in capitals.
            named = named || b.text.find("Forty") != std::string::npos || b.text.find("FORTY") != std::string::npos;
            const SDL_FRect &k = b.ink;
            if (k.x < l.footprint.x + l.footprint.w && l.footprint.x < k.x + k.w && k.y < l.footprint.y + l.footprint.h &&
                l.footprint.y < k.y + k.h)
              wrong.push_back(tag + ": \"" + b.text + "\" OVER the game");
            if (k.x < room.x - 0.5f || k.y < room.y - 0.5f || k.x + k.w > room.x + room.w + 0.5f ||
                k.y + k.h > room.y + room.h + 0.5f)
              wrong.push_back(tag + ": \"" + b.text + "\" OUT of " + where);
          }
          if (here < 2) wrong.push_back(tag + ": the plate's words NOT seen in " + where);
          if (!named) wrong.push_back(tag + ": the name NOT shown");
          words += here;
          if (std::string(lang) == "en")
            wrote = wrote && !rgb.empty() && write_png(st_->out / (pre + (tall ? "plate-tall.png" : "plate.png")), rgb, w, h);
        }
      set_language(keep_lang);
      test_canvas_ = canvas;
      practice_->challenge->name = kept_name;
      render();
      present();
      step("plate", wrong.empty() && wrote, "plate.png",
           std::to_string(words) + " lines of the plate measured with a name of 40 letters" +
               (wrong.empty() ? ": all beside the game (wide) or in the marks' strip (upright), cut to fit"
                              : ": " + selftest::listed(wrong, 4)));
    } else {
      step("plate", false, "plate.png", "NO challenge in play to show the plate of");
    }
    fast(true);
    return true;
  });
  until([this] { return practice_ && practice_->challenge_ended; }, 120, "the challenge's end");
  S_.push_back([this, fast] {
    fast(false);
    input_.release_forced();
    return true;
  });
  S_.push_back(wait(20));
  S_.push_back([this, step] {
    const PracticeState &p = *practice_;
    const ChallengeVerdict v = p.judge.verdict();
    const bool done = v.state == ChallengeState::kDone && v.why == ChallengeWhy::kGoal && v.score >= kFirstScore;
    const bool page = ui_->page() == Page::kChallengeEnd && mode_ == Mode::kMenu;
    g.first_proof = p.proof_replay;
    std::error_code ec;
    const bool kept = !p.proof_replay.empty() && std::filesystem::is_regular_file(proof_file(p.proof_replay), ec);
    const bool rules = !p.judge.bombed() && !p.judge.missed() && v.played < challenge_frames(120);
    std::string note;
    const bool shot = shoot(prefix(opt_.selftest_phase) + "done.png", note);
    step("kept", done && page && kept && rules && shot, "done.png",
         std::string("the challenge ") + (done ? "DONE" : "not done") + " (" + why_name(v.why) + ") at frame " +
             std::to_string(v.frame) + " after " + std::to_string(v.played) + " frames, score " + std::to_string(v.score) +
             (rules ? "; no bomb, no life lost, within the time" : "; a rule was NOT kept") +
             (page ? "; its end shown over the game" : "; NO end page") +
             (kept ? "; the replay kept as proof (" + path_to_utf8(p.proof_replay.filename()) + ")" : "; NO proof kept") +
             "; " + g.notes);
    g.notes.clear();
    return true;
  });

  // challenges-proof (its first part): Check the proof, on the end page: played again on a worker, it holds.
  key_to([] { return 1; });
  key(SDL_SCANCODE_RETURN);
  until([this] { return practice_ && practice_->proof_checked; }, 120, "the proof's check");
  S_.push_back(wait(10));
  S_.push_back([this, pg] {
    const PracticeState &p = *practice_;
    std::string note;
    shoot(prefix(opt_.selftest_phase) + "proof.png", note);
    const bool held = p.proof_checked && p.proof_result.held && p.proof_result.why == S::kProofHolds &&
                      p.proof_checked_of == g.first_proof;
    g.proof_ok = held;
    g.proof_notes = std::string("the proof checked from the end page ") + (held ? "holds" : "does NOT hold") + " (" +
                    p.proof_result.detail + "); ";
    // Tampered: an input of the replay changed (the proof copied beside it).
    std::error_code ec;
    Replay r;
    std::filesystem::path changed;
    if (load_replay(g.first_proof, r).empty() && !r.inputs.empty()) {
      r.inputs[r.inputs.size() / 2].hold += 7;
      std::vector<uint32_t> pic;
      if (save_replay(replays_dir(opt_.data, game_id()), r, pic, changed).empty())
        std::filesystem::copy_file(proof_file(g.first_proof), proof_file(changed), ec);
    }
    if (changed.empty()) {
      g.proof_ok = false;
      g.proof_notes += "the changed replay could NOT be made; ";
    } else {
      const ProofCheck c = check_proof(changed, machine_->roms());
      const bool refused = !c.held && (c.why == S::kProofChanged || c.why == S::kProofBadReplay);
      g.proof_ok = g.proof_ok && refused;
      g.proof_notes += std::string("an input changed: ") + (refused ? "refused" : "NOT refused") + " (" + c.detail + "); ";
    }
    // Tampered: the verdict edited in the proof beside a true copy of the replay.
    const std::filesystem::path copy = replays_dir(opt_.data, game_id()) / "tampered-verdict.toml";
    std::filesystem::copy_file(g.first_proof, copy, std::filesystem::copy_options::overwrite_existing, ec);
    std::string text;
    {
      std::ifstream in(proof_file(g.first_proof), std::ios::binary);
      text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    const std::string edited = replaced(text, "result = \"done\"", "result = \"failed\"");
    std::ofstream(proof_file(copy), std::ios::binary) << edited;
    {
      const ProofCheck c = check_proof(copy, machine_->roms());
      const bool refused = edited != text && !c.held && c.why == S::kProofVerdictDiffers;
      g.proof_ok = g.proof_ok && refused;
      g.proof_notes += std::string("the verdict edited: ") + (refused ? "refused" : "NOT refused") + " (" + c.detail + "); ";
    }
    // Tampered before the start, the proof's fingerprint put right as a forger would: a write at the start's own
    // frame that the start does not make (the ship's time without harm), and the EEPROM's settings changed.
    ChallengeProof first;
    Replay base;
    if (!load_proof(g.first_proof, first).empty() || !load_replay(g.first_proof, base).empty()) {
      g.proof_ok = false;
      g.proof_notes += "the proof could NOT be read again to tamper with; ";
    } else {
      for (int k = 0; k < 2; ++k) {
        Replay t = base;
        if (k == 0) {
          const ReplayPoke w{first.start_frame + 1, pg.player + pg.guard, {0xFE}};
          auto at = std::find_if(t.pokes.begin(), t.pokes.end(), [&](const ReplayPoke &q) { return q.frame > w.frame; });
          t.pokes.insert(at, w);
        } else {
          size_t from = 0, count = 0;
          const uint16_t *factory = nullptr;
          if (settings_words(game_id(), from, count, factory) && count > 0)
            t.eeprom[from] = static_cast<uint16_t>(t.eeprom[from] ^ 0x0001);
          else
            t.eeprom[0] = static_cast<uint16_t>(t.eeprom[0] ^ 0x0001);
        }
        const std::filesystem::path f =
            replays_dir(opt_.data, game_id()) / (k == 0 ? "tampered-early.toml" : "tampered-eeprom.toml");
        std::ofstream(f, std::ios::binary) << replay_text(t, false);
        Replay back;
        const bool made = read_checked_replay(f, back).empty();
        ChallengeProof forged = first;
        forged.fingerprint = made ? replay_fingerprint(back) : std::string();
        std::ofstream(proof_file(f), std::ios::binary) << proof_text(forged);
        const ProofCheck c = check_proof(f, machine_->roms());
        const bool refused = made && !c.held && c.why == S::kProofStartDiffers;
        g.proof_ok = g.proof_ok && refused;
        g.proof_notes += std::string(k == 0 ? "a write before the start, signed again: " : "the EEPROM's settings changed, "
                                                                                          "signed again: ") +
                         (made ? "" : "NOT made; ") + (refused ? "refused" : "NOT refused") + " (" + c.detail + "); ";
      }
    }
    return true;
  });

  // challenges-broken: each rule broken in turn, each a challenge of its own started from the list: the time, a bomb
  // (Pink Sweets: the shield let go), a life, the option type or the ship.
  S_.push_back([this, pg, put] {
    const std::string id = game_id();
    auto make = [&](const char *name, ChallengeWhy why) {
      Challenge c;
      c.game = id;
      c.name = name;
      c.start = full_start(pg, 1, false);
      c.goal = ChallengeGoal::kStage;
      switch (why) {
        case ChallengeWhy::kTime: c.seconds = 1; break;
        case ChallengeWhy::kBomb: c.no_bombs = true; break;
        case ChallengeWhy::kLifeLost: c.no_miss = true; break;
        case ChallengeWhy::kShot: c.same_shot = true; break;
        case ChallengeWhy::kShip: c.same_ship = true; break;
        default: break;
      }
      put(c);
      g.broken.push_back({name, why});
    };
    make("Break: one second", ChallengeWhy::kTime);
    make("Break: no bombs", ChallengeWhy::kBomb);
    make("Break: no misses", ChallengeWhy::kLifeLost);
    if (offers_shot(pg)) make("Break: one option type", ChallengeWhy::kShot);
    if (offers_ship(pg)) make("Break: one ship", ChallengeWhy::kShip);
    g.broken_i = 0;
    return true;
  });
  for (int i = 0; i < 5; ++i) {
    // Started (from the end page of the try before), acted on, ended.
    S_.push_back([this, i] {
      if (i >= static_cast<int>(g.broken.size())) return true;
      int at = -1;
      for (size_t k = 0; k < practice_->challenges.size(); ++k)
        if (practice_->challenges[k].c.name == g.broken[static_cast<size_t>(i)].first) at = static_cast<int>(k);
      g.acted = false;
      g.act_at = 0;
      if (at < 0) {
        g.broken_ok = false;
        g.broken_notes += g.broken[static_cast<size_t>(i)].first + ": NOT listed; ";
        return true;
      }
      challenge_start(at);
      return true;
    });
    until([this, i, playing] { return i >= static_cast<int>(g.broken.size()) || playing(); }, 150, "a try's start");
    S_.push_back([this, i, pg, write] {
      if (i >= static_cast<int>(g.broken.size())) return true;
      const ChallengeWhy why = g.broken[static_cast<size_t>(i)].second;
      if (practice_->challenge_ended || !practising()) return true;
      if (!g.act_at) g.act_at = machine_->frame() + 60;
      if (machine_->frame() < g.act_at) return false;
      // Pink Sweets bombs with its shield: full at this start, set off by the shot, tapped until it goes (the ship has to
      // be in play for it).
      const bool shield = why == ChallengeWhy::kBomb && pg.has(PracticeValue::kShield);
      if (shield) {
        input_.press(ibara::Button::p1_b1, (machine_->frame() - g.act_at) % 20 < 10);
        return machine_->frame() >= g.act_at + 600;
      }
      if (!g.acted) {
        g.acted = true;
        if (why == ChallengeWhy::kBomb) input_.press(ibara::Button::p1_b2, true);
        if (why == ChallengeWhy::kLifeLost) machine_->poke_work_ram(pg.player, 0xE0);  // the game's own hit
        if (why == ChallengeWhy::kShot)
          for (uint32_t k = 0; k < static_cast<uint32_t>(pg.most_options); ++k)
            write(pg.player + pg.option_type_at + k, {2});  // type 2's (type * 2)
        if (why == ChallengeWhy::kShip) {
          const PracticeValues v = practice_read(*machine_, pg);
          write(pg.player + pg.ship,
                {static_cast<uint8_t>(((v.ship + 1) % pg.ships) * static_cast<int>(pg.ship_step) + std::max(0, v.custom))});
        }
      }
      if (machine_->frame() >= g.act_at + 12) input_.press(ibara::Button::p1_b2, false);
      return machine_->frame() >= g.act_at + 12;
    });
    until([this, i] { return i >= static_cast<int>(g.broken.size()) || (practice_ && practice_->challenge_ended); }, 60,
          "a try's end");
    S_.push_back(wait(6));
    S_.push_back([this, i] {
      input_.release_forced();
      if (i >= static_cast<int>(g.broken.size())) return true;
      const auto &[name, want] = g.broken[static_cast<size_t>(i)];
      const ChallengeVerdict v = practice_->judge.verdict();
      const bool right = practice_->challenge_ended && v.state == ChallengeState::kFailed && v.why == want &&
                         ui_->page() == Page::kChallengeEnd;
      g.broken_ok = g.broken_ok && right;
      g.broken_notes += name + ": " + (right ? "failed" : "WRONG") + " (" + why_name(v.why) + ", wanted " +
                        why_name(want) + ", after " + std::to_string(v.played) + " frames); ";
      if (i == 0) {
        std::string note;
        g.broken_shot = shoot(prefix(opt_.selftest_phase) + "failed.png", note);
      }
      return true;
    });
  }
  S_.push_back([this, step] {
    step("broken", g.broken_ok && g.broken_shot, "failed.png", g.broken_notes + g.notes);
    g.notes.clear();
    return true;
  });

  // challenges-boss: stage 1's boss, its health set low once it has been fought a while (a write the replay keeps), the
  // shot held: beaten, done; the same boss with a score it cannot reach: failed, short; the first one's proof refused
  // for its write.
  for (int round = 0; round < 2; ++round) {
    S_.push_back([this, round, pg, put] {
      Challenge c;
      c.game = game_id();
      c.name = round == 0 ? "Stage 1 boss, no bombs" : "Stage 1 boss for a fortune";
      c.text = round == 0 ? "Beat it without a bomb." : "Beat it with a score no one has.";
      c.start = full_start(pg, 1, true);
      if (c.start.shield) c.start.shield = 0;  // the shot held from the start: Pink Sweets' shield never fills
      c.goal = ChallengeGoal::kBoss;
      c.no_bombs = round == 0;
      c.score = round == 0 ? 0 : kChallengeScoreMost;
      const int at = put(c);
      g.acted = false;
      g.act_at = 0;
      g.max_shield = -1;
      g.lost_at = g.wrote_at = 0;
      if (at < 0) {
        g.boss_ok = false;
        g.boss_notes += "the boss's challenge is NOT listed; ";
        return true;
      }
      challenge_start(at);
      return true;
    });
    until([playing] { return playing(); }, 240, "the boss's start");
    S_.push_back([this, fast] {
      input_.press(ibara::Button::p1_b1, true);
      fast(true);
      return true;
    });
    S_.push_back([this, write, pg] {
      if (!practice_ || practice_->challenge_ended || !practising()) return true;
      g.max_shield = std::max(g.max_shield, practice_read(*machine_, pg).shield);
      if (!g.lost_at && practice_->judge.missed()) g.lost_at = machine_->frame();
      // The boss's core: a slot of its own worth a stage boss's score, open to shots; its health set to 2 once it has
      // been open a while (120 frames: past its entrance), and again whenever the game gives it more (a new phase), so
      // it goes before the ship is hit (Pink Sweets' ship comes back with a full shield, and the held shot sets it off).
      const GadgetMemory *mem = gadget_memory(game_id());
      if (mem && mem->enemies) {
        const EnemySlots slots = read_enemies(*machine_, mem);
        for (uint32_t i = 0; i < EnemySlot::kSlots; ++i) {
          const EnemySlot &e = slots[i];
          if (!e.own() || e.score < kBossScore || !e.open()) continue;
          if (!g.act_at) g.act_at = machine_->frame() + 120;
          if (machine_->frame() >= g.act_at && e.health > 2) {
            write(mem->enemies + i * mem->enemy.size + mem->enemy.health, {0, 2});
            if (!g.acted) g.wrote_at = machine_->frame();
            g.acted = true;
          }
          break;
        }
      }
      return st_->stage_frames > 9000 || (g.acted && practice_->challenge_ended);
    });
    until([this] { return practice_ && practice_->challenge_ended; }, 90, "the boss's end");
    S_.push_back([this, round, fast] {
      fast(false);
      input_.release_forced();
      const ChallengeVerdict v = practice_->judge.verdict();
      const bool right = round == 0 ? v.state == ChallengeState::kDone && v.why == ChallengeWhy::kGoal
                                    : v.state == ChallengeState::kFailed && v.why == ChallengeWhy::kScoreShort;
      g.boss_ok = g.boss_ok && right && g.acted;
      g.boss_notes += std::string(round == 0 ? "the boss beaten: " : "the boss beaten short of the score: ") +
                      (right ? (round == 0 ? "done" : "failed") : "WRONG") + " (" + why_name(v.why) + " at frame " +
                      std::to_string(v.frame) + ", score " + std::to_string(v.score) +
                      (g.acted ? ", its health set at " + std::to_string(g.wrote_at) : ", its health NOT set") +
                      (g.lost_at ? ", a life lost by " + std::to_string(g.lost_at) : "") +
                      (g.max_shield >= 0 ? ", the shield at most " + std::to_string(g.max_shield) : "") + "); ";
      if (round == 0) g.boss_proof = practice_->proof_replay;
      return true;
    });
    S_.push_back(wait(10));
  }
  S_.push_back([this, step] {
    std::string note;
    const bool shot = shoot(prefix(opt_.selftest_phase) + "short.png", note);
    // A proof whose replay writes to the game's memory in play proves nothing.
    if (g.boss_proof.empty()) {
      g.proof_ok = false;
      g.proof_notes += "NO proof of the boss's try; ";
    } else {
      const ProofCheck c = check_proof(g.boss_proof, machine_->roms());
      const bool refused = !c.held && c.why == S::kProofWrites;
      g.proof_ok = g.proof_ok && refused;
      g.proof_notes += std::string("a write in play: ") + (refused ? "refused" : "NOT refused") + " (" + c.detail + ")";
    }
    step("boss", g.boss_ok && shot, "short.png", g.boss_notes + g.notes);
    step("proof", g.proof_ok, "proof.png", g.proof_notes);
    g.notes.clear();
    return true;
  });

  // challenges-pictures: the tab, the page that makes one and the end, in both languages, wide and upright.
  S_.push_back([this, step] {
    const std::string pre = prefix(opt_.selftest_phase);
    const std::string base = pre.substr(0, pre.size() - 1);
    std::string wide, tall;
    // The list with more challenges than it shows: Open a challenge file in sight, the list at its top and at its foot.
    bool open_ok = true;
    std::string open_note;
    {
      challenge_select(Challenge{});
      const int listed_n = practice_ ? static_cast<int>(practice_->challenges.size()) : 0;
      const std::string want = tr(S::kChallengeOpenFile);
      for (const bool upright : {false, true})
        for (const int sel : {0, std::max(0, listed_n - 1)}) {
          test_canvas_ = upright ? SDL_Point{1080, 1920} : SDL_Point{1920, 1080};
          ui_->set_challenge_selected(sel);
          render();
          present();
          ui_->settle();
          InkLog &log = ink_log();
          log.boxes.clear();
          log.regions.clear();
          log.on = true;
          render();
          log.on = false;
          const std::vector<InkBox> boxes = std::move(log.boxes);
          log.boxes.clear();
          present();
          bool seen = false;
          for (const InkBox &b : boxes) {
            if (b.region != "the challenge list") continue;
            seen = seen || (b.text == want && b.ink.y >= 0 && b.ink.y + b.ink.h <= static_cast<float>(test_canvas_.y));
          }
          if (!seen) {
            open_ok = false;
            open_note += std::string(upright ? "upright" : "wide") + ", challenge " + std::to_string(sel + 1) +
                         " selected: Open a challenge file NOT in sight; ";
          }
        }
      test_canvas_ = {1920, 1080};
      open_note = std::to_string(listed_n) + " challenges listed: " +
                  (open_ok ? "Open a challenge file in sight with the first and the last selected, wide and upright"
                           : open_note);
    }
    const std::vector<std::string> pages = {"practice-challenges", "challenge-make", "challenge-end"};
    const bool wide_ok = copy_fits(pre + "copy-fits.png", wide, "copy-fits-" + base, pages);
    test_canvas_ = {1080, 1920};
    const bool tall_ok = copy_fits(pre + "copy-fits-tall.png", tall, "copy-fits-" + base + "-tall", pages);
    test_canvas_ = {1920, 1080};
    const bool three = wide.rfind("3 pages", 0) == 0 && tall.rfind("3 pages", 0) == 0;
    step("pictures", wide_ok && tall_ok && three && open_ok, "copy-fits.png",
         open_note + " | wide: " + wide + " | upright: " + tall);
    return true;
  });
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

namespace {

void challenge_start_group(SelftestRun &run, int phase) {
  SelftestLog &log = run.log;
  const Options &options = run.options;
  std::error_code ec;
  const char *id = game_of(phase);
  const std::string pre = prefix(phase);
  Options o = options;
  if (phase != kPhase) {
    const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
    const std::filesystem::path zip =
        roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(id)->mame_set) + ".zip") : std::filesystem::path();
    if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
      for (const char *s : kSteps)
        log.steps.push_back({pre + s, true, "",
                             zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                                         : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms});
      return;
    }
    o.game.reset();
    o.play = id;
    o.roms = {{id, zip}};
  } else if (!options.game) {
    for (const char *s : kSteps) log.steps.push_back({pre + s, false, "", "no ROM set given"});
    return;
  }
  // A folder of its own with the game's art (cut by the group before it), the guide done and practice told.
  const std::filesystem::path d = options.data / ("selftest-" + pre.substr(0, pre.size() - 1));
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(game_dir(d, id) / "cache", ec);
  const std::filesystem::path from =
      phase == kPhase ? run.art : options.data / (phase == kBlkPhase ? "selftest-blk" : "selftest-pink");
  for (const auto &f : std::filesystem::directory_iterator(game_dir(from, id) / "cache", ec))
    std::filesystem::copy_file(f.path(), game_dir(d, id) / "cache" / f.path().filename(), ec);
  Settings set;
  set.first_run_done = true;
  set.practice_told = true;
  save_settings(d, set);
  o.selftest_phase = phase;
  o.log = &log;
  o.data = d;
  const size_t before = log.steps.size();
  {
    App app(std::move(o));
    app.run();
  }
  for (const char *s : kSteps) {
    bool seen = false;
    for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == pre + s;
    if (!seen) log.steps.push_back({pre + s, false, "", "its start ended before this step"});
  }
}

[[maybe_unused]] const bool kGroupSteps = selftest_steps([](int p) { return p >= kPhase && p <= kPinkPhase; },
                                                        &App::group_steps<ChallengeSteps>);
[[maybe_unused]] const bool kGroup =
    selftest_group("challenges", 370, [](SelftestRun &r) { challenge_start_group(r, kPhase); });
[[maybe_unused]] const bool kBlkGroup =
    selftest_group("challenges-blk", 372, [](SelftestRun &r) { challenge_start_group(r, kBlkPhase); });
[[maybe_unused]] const bool kPinkGroup =
    selftest_group("challenges-pink", 374, [](SelftestRun &r) { challenge_start_group(r, kPinkPhase); });

}  // namespace

}  // namespace rg
