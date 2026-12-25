// Challenges (ui.h, challenge_view.h): the Practice page's Challenges tab (the list and what the one selected asks),
// the page that makes one from the start shown on From a stage, and the page at the end of a try, over the frozen game.
// The words of a challenge come from a stranger: they are shown only through challenge_shown, in the shipped face as
// plain text, cut to fit.
#include <algorithm>
#include <cmath>
#include <optional>

#include "challenge.h"
#include "ink_log.h"
#include "practice.h"
#include "replay.h"
#include "ui.h"
#include "ui_parts.h"
#include "utf8.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

namespace {

// The board's frames a second (app.h, App::kFrameRate).
constexpr double kRate = 60.024;

// The rows of the page that makes one, those the game has.
enum MakeRowId { kMkGoal, kMkScore, kMkTime, kMkNoBombs, kMkNoMiss, kMkSameShip, kMkSameShot, kMkName, kMkLine,
                 kMkSave };

// The steps of the score and the time (0: none).
constexpr long long kScoreSteps[] = {0,       10000,   20000,   50000,    100000,   200000,  500000,
                                     1000000, 2000000, 5000000, 10000000, 20000000, 50000000};
constexpr int kTimeSteps[] = {0, 30, 60, 90, 120, 180, 300, 600};

// The game's "bomb" is Pink Sweets' shield burst: the words say so.
bool shield_game(const std::string &game) {
  const PracticeGame *g = practice_game(game);
  return g && !g->has(PracticeValue::kBombs) && g->has(PracticeValue::kShield);
}

bool characters(const std::string &game) {
  const PracticeGame *g = practice_game(game);
  return g && g->customs == 0;
}

bool offers_ship(const std::string &game) {
  const PracticeGame *g = practice_game(game);
  return g && g->ships > 1 && g->ship_step;
}

bool offers_shot(const std::string &game) {
  const PracticeGame *g = practice_game(game);
  return g && g->has(PracticeValue::kOptionType);
}

size_t code_points(const std::string &s) {
  size_t n = 0;
  for (size_t i = 0; i < s.size(); ++n) next_code_point(s, i);
  return n;
}

// The start's values, as label and value, those the game has.
std::vector<std::pair<std::string, std::string>> start_values(const Challenge &c) {
  std::vector<std::pair<std::string, std::string>> out;
  const PracticeGame *g = practice_game(c.game);
  if (!g) return out;
  const PracticeSetup &s = c.start;
  if (g->ships > 1)
    out.push_back({tr(g->customs > 0 ? S::kPracticeWeapon : S::kPracticeCharacter),
                   fmt(tr(g->customs > 0 ? S::kPracticeWeaponN : S::kPracticeCharacterN), std::to_string(s.ship + 1))});
  if (g->customs > 0) out.push_back({tr(S::kPracticeCustom), std::string(1, static_cast<char>('A' + std::clamp(s.custom, 0, 25)))});
  auto add = [&](S label, const std::optional<int> &v) {
    if (v) out.push_back({tr(label), std::to_string(*v)});
  };
  add(S::kPracticeLives, s.lives);
  add(S::kPracticeBombs, s.bombs);
  add(S::kPracticePower, s.power);
  add(S::kPracticeOptions, s.options);
  if (s.option_type) out.push_back({tr(S::kPracticeOptionType), std::to_string(*s.option_type + 1)});
  add(S::kPracticeMedal, s.medal);
  if (s.shield) out.push_back({tr(S::kPracticeShield), std::to_string((std::clamp(*s.shield, 0, 0x80) * 100 + 64) / 0x80) + "%"});
  return out;
}

// The start's values flowed into lines from `x`, `cy` the first line's middle: each label dim and its value bright
// after it, a pair never split across lines; at most `most` lines, the last cut with an ellipsis. Returns the lines.
int flow_values(Text &text, const std::vector<std::pair<std::string, std::string>> &vals, float x, float cy, float w,
                float px, float line_h, int most, float a) {
  if (vals.empty()) return 0;
  const float gap = std::round(px * 1.3f);
  float cx = x;
  int line = 1;
  for (size_t i = 0; i < vals.size(); ++i) {
    const auto &[label, value] = vals[i];
    const float sp = label.empty() ? 0 : std::round(px * 0.3f);
    const float pw = text.width(label, Weight::kRegular, px) + sp + text.width(value, Weight::kBold, px);
    if (cx > x && cx + pw > x + w) {
      if (line == most) {
        text_mid(text, "…", cx, cy, Weight::kRegular, px, rgb(kCream, 0.6f * a));
        return line;
      }
      ++line;
      cx = x;
      cy += line_h;
    }
    const float le = text_mid(text, label, cx, cy, Weight::kRegular, px, rgb(kCream, 0.6f * a));
    const float ve = text_mid(text, elide_end(text, value, Weight::kBold, px, std::max(px, x + w - le - sp)), le + sp, cy,
                              Weight::kBold, px, rgb(kCream, 0.92f * a));
    cx = ve + gap;
  }
  return line;
}

// The name made from the place and the first rule, while the player has not typed one.
std::string auto_name(const Challenge &c) {
  std::string n = entry_label(c.start.stage, c.start.boss);
  for (const ChallengeRule r : challenge_rules(c))
    if (r != ChallengeRule::kGoal || c.goal == ChallengeGoal::kScore) {
      n += ", " + challenge_rule_words(c, r);
      break;
    }
  return challenge_shown(n, kNameMost);
}

}  // namespace

std::string challenge_rule_words(const Challenge &c, ChallengeRule r) {
  switch (r) {
    case ChallengeRule::kGoal:
      return c.goal == ChallengeGoal::kBoss    ? tr(S::kChallengeGoalBoss)
             : c.goal == ChallengeGoal::kStage ? tr(S::kChallengeGoalStage)
                                               : fmt(tr(S::kChallengeRuleReach), shown_score(c.score));
    case ChallengeRule::kScore: return fmt(tr(S::kChallengeRuleScore), shown_score(c.score));
    case ChallengeRule::kTime: return fmt(tr(S::kChallengeRuleTime), shown_length(c.seconds));
    case ChallengeRule::kNoBombs: return tr(shield_game(c.game) ? S::kChallengeNoShield : S::kChallengeNoBombs);
    case ChallengeRule::kNoMiss: return tr(S::kChallengeNoMiss);
    case ChallengeRule::kSameShip: return tr(characters(c.game) ? S::kChallengeSameCharacter : S::kChallengeSameShip);
    case ChallengeRule::kSameShot: return tr(S::kChallengeSameShot);
  }
  return "";
}

std::string challenge_why_words(const Challenge &c, const ChallengeVerdict &v) {
  switch (v.why) {
    case ChallengeWhy::kNone: return "";
    case ChallengeWhy::kGoal:
      return tr(c.goal == ChallengeGoal::kBoss    ? S::kChallengeWhyGoalBoss
                : c.goal == ChallengeGoal::kStage ? S::kChallengeWhyGoalStage
                                                  : S::kChallengeWhyGoalScore);
    case ChallengeWhy::kBomb: return tr(shield_game(c.game) ? S::kChallengeWhyShield : S::kChallengeWhyBomb);
    case ChallengeWhy::kLifeLost: return tr(S::kChallengeWhyLifeLost);
    case ChallengeWhy::kTime: return tr(S::kChallengeWhyTime);
    case ChallengeWhy::kScoreShort: return fmt(tr(S::kChallengeWhyScoreShort), shown_score(c.score));
    case ChallengeWhy::kGameOver: return tr(S::kChallengeWhyGameOver);
    case ChallengeWhy::kBossGone: return tr(S::kChallengeWhyBossGone);
    case ChallengeWhy::kShip: return tr(S::kChallengeWhyShip);
    case ChallengeWhy::kShot: return tr(S::kChallengeWhyShot);
  }
  return "";
}

struct Ui::MakeRow {
  int id;
  S label, note;
};

std::vector<Ui::MakeRow> Ui::make_rows() const {
  std::vector<MakeRow> rows;
  rows.push_back({kMkGoal, S::kChallengeGoal, S::kChallengeGoalNote});
  rows.push_back({kMkScore, S::kChallengeScore, S::kChallengeScoreNote});
  rows.push_back({kMkTime, S::kChallengeTime, S::kChallengeTimeNote});
  rows.push_back({kMkNoBombs, shield_game(draft_.game) ? S::kChallengeNoShield : S::kChallengeNoBombs,
                  S::kChallengeRuleNote});
  rows.push_back({kMkNoMiss, S::kChallengeNoMiss, S::kChallengeRuleNote});
  if (offers_ship(draft_.game))
    rows.push_back({kMkSameShip, characters(draft_.game) ? S::kChallengeSameCharacter : S::kChallengeSameShip,
                    S::kChallengeRuleNote});
  if (offers_shot(draft_.game)) rows.push_back({kMkSameShot, S::kChallengeSameShot, S::kChallengeRuleNote});
  rows.push_back({kMkName, S::kChallengeName, S::kChallengeNameNote});
  rows.push_back({kMkLine, S::kChallengeLine, S::kChallengeLineNote});
  rows.push_back({kMkSave, S::kChallengeSave, S::kChallengeSaveNote});
  return rows;
}

int Ui::challenge_make_rows() const { return static_cast<int>(make_rows().size()); }

void Ui::open_challenge_make() {
  if (!st_ || !st_->practice.known || !st_->game) {
    play(UiSound::kLocked);
    return;
  }
  Challenge c;
  c.game = st_->game->id;
  c.start = practice_setup();
  c.goal = c.start.boss ? ChallengeGoal::kBoss : ChallengeGoal::kStage;
  c.no_bombs = true;
  c.name = auto_name(c);
  draft_ = c;
  name_auto_ = true;
  make_row_ = 0;
  typing_ = 0;
  play(UiSound::kConfirm);
  push(Page::kChallengeMake);
}

namespace {

// The words typed, a string a character (a code point; a name may hold any letters), and back.
std::vector<std::string> letters_of(const std::string &s) {
  std::vector<std::string> out;
  for (size_t i = 0; i < s.size();) {
    const size_t at = i;
    next_code_point(s, i);
    out.push_back(s.substr(at, i - at));
  }
  return out;
}
std::string joined(const std::vector<std::string> &v, size_t from = 0, size_t to = std::string::npos) {
  std::string s;
  for (size_t i = from; i < std::min(to, v.size()); ++i) s += v[i];
  return s;
}

}  // namespace

bool Ui::make_wheel(Nav n) {
  // The pad's wheel, as the replay board's name has it: up and down turn the character at the caret through the
  // wheel's letters (at the end, a new one), left and right move the caret, X takes the character out.
  std::string &into = typing_ == 1 ? draft_.name : draft_.text;
  const size_t most = typing_ == 1 ? kNameMost : kTextMost;
  std::vector<std::string> cs = letters_of(into);
  const int size = static_cast<int>(cs.size());
  make_caret_ = std::clamp(make_caret_, 0, size);
  switch (n) {
    case Nav::kUp:
    case Nav::kDown: {
      const int dir = n == Nav::kUp ? 1 : -1;
      const std::string &set = kWheelLetters;
      if (make_caret_ >= size) {
        if (cs.size() >= most) {
          play(UiSound::kLocked);
          return true;
        }
        cs.push_back(std::string(1, dir > 0 ? set.front() : set.back()));
      } else {
        const std::string &c = cs[static_cast<size_t>(make_caret_)];
        const size_t at = c.size() == 1 ? set.find(c[0]) : std::string::npos;
        const int k = static_cast<int>(set.size());
        const int i = at == std::string::npos ? 0 : ((static_cast<int>(at) + dir) % k + k) % k;
        cs[static_cast<size_t>(make_caret_)] = std::string(1, set[static_cast<size_t>(i)]);
      }
      play(UiSound::kAdjust, dir > 0 ? 1.05f : 0.95f);
      break;
    }
    case Nav::kLeft:
    case Nav::kRight: {
      const int c = std::clamp(make_caret_ + (n == Nav::kRight ? 1 : -1), 0,
                               std::min(size, static_cast<int>(most) - 1));
      if (c == make_caret_) {
        play(UiSound::kLocked);
      } else {
        make_caret_ = c;
        play(UiSound::kMove);
      }
      return true;
    }
    case Nav::kAdd:
      if (cs.empty()) {
        play(UiSound::kLocked);
        return true;
      }
      cs.erase(cs.begin() + std::min(make_caret_, size - 1));
      make_caret_ = std::min(make_caret_, static_cast<int>(cs.size()));
      play(UiSound::kBack);
      break;
    default: return false;
  }
  into = joined(cs);
  if (typing_ == 1) name_auto_ = false;
  return true;
}

void Ui::type_text(const std::string &utf8) {
  if (!typing_) return;
  if (typing_ >= 3) {  // the replay board's name or code (ui_board.cpp)
    board_type_text(utf8);
    return;
  }
  std::string &into = typing_ == 1 ? draft_.name : draft_.text;
  const size_t most = typing_ == 1 ? kNameMost : kTextMost;
  // Plain characters only: what the system hands over, its control characters and line breaks left out.
  size_t have = code_points(into);
  for (size_t i = 0; i < utf8.size() && have < most;) {
    const size_t at = i;
    const uint32_t cp = next_code_point(utf8, i);
    if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp < 0xA0) || cp == 0xFFFD) continue;
    into += utf8.substr(at, i - at);
    ++have;
  }
  make_caret_ = static_cast<int>(have);
  if (typing_ == 1) name_auto_ = false;
}

void Ui::type_key(SDL_Scancode sc) {
  if (!typing_) return;
  if (typing_ >= 3) {
    board_type_key(sc);
    return;
  }
  std::string &into = typing_ == 1 ? draft_.name : draft_.text;
  switch (sc) {
    case SDL_SCANCODE_BACKSPACE:
      if (into.empty()) {
        play(UiSound::kLocked);
        return;
      }
      {
        // The last character, whole.
        size_t last = 0;
        for (size_t i = 0; i < into.size();) {
          last = i;
          next_code_point(into, i);
        }
        into.erase(last);
      }
      make_caret_ = static_cast<int>(code_points(into));
      if (typing_ == 1) name_auto_ = false;
      return;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER: make_nav(Nav::kConfirm); return;
    case SDL_SCANCODE_ESCAPE: back(); return;
    default: return;
  }
}

void Ui::make_adjust(int id, int dir) {
  bool changed = false;
  switch (id) {
    case kMkGoal: {
      const int g = (static_cast<int>(draft_.goal) + dir + 3) % 3;
      draft_.goal = static_cast<ChallengeGoal>(g);
      // The score is the goal itself: it is never none.
      if (draft_.goal == ChallengeGoal::kScore && draft_.score <= 0) draft_.score = 1000000;
      changed = true;
      break;
    }
    case kMkScore: {
      const int n = static_cast<int>(std::size(kScoreSteps));
      int i = 0;
      while (i + 1 < n && kScoreSteps[i] < draft_.score) ++i;
      const int lo = draft_.goal == ChallengeGoal::kScore ? 1 : 0;
      const int j = std::clamp(i + dir, lo, n - 1);
      if (kScoreSteps[j] != draft_.score) {
        draft_.score = kScoreSteps[j];
        changed = true;
      }
      break;
    }
    case kMkTime: {
      const int n = static_cast<int>(std::size(kTimeSteps));
      int i = 0;
      while (i + 1 < n && kTimeSteps[i] < draft_.seconds) ++i;
      const int j = std::clamp(i + dir, 0, n - 1);
      if (kTimeSteps[j] != draft_.seconds) {
        draft_.seconds = kTimeSteps[j];
        changed = true;
      }
      break;
    }
    case kMkNoBombs: draft_.no_bombs = !draft_.no_bombs; changed = true; break;
    case kMkNoMiss: draft_.no_miss = !draft_.no_miss; changed = true; break;
    case kMkSameShip: draft_.same_ship = !draft_.same_ship; changed = true; break;
    case kMkSameShot: draft_.same_shot = !draft_.same_shot; changed = true; break;
    default: break;
  }
  if (!changed) {
    play(UiSound::kLocked);
    return;
  }
  if (name_auto_) draft_.name = auto_name(draft_);
  play(UiSound::kAdjust);
}

void Ui::make_nav(Nav n) {
  const std::vector<MakeRow> rows = make_rows();
  const int count = static_cast<int>(rows.size());
  make_row_ = std::clamp(make_row_, 0, count - 1);
  const int id = rows[static_cast<size_t>(make_row_)].id;
  if (typing_) {
    // Typing: Enter keeps what is typed (an empty name goes back to the one made for it), Back keeps what was there.
    if (n == Nav::kConfirm) {
      if (typing_ == 1 && challenge_shown(draft_.name, kNameMost).empty()) {
        name_auto_ = true;
        draft_.name = auto_name(draft_);
      }
      typing_ = 0;
      play(UiSound::kConfirm);
      return;
    }
    make_wheel(n);  // a pad's (the keys type letters meanwhile)
    return;
  }
  switch (n) {
    case Nav::kUp:
    case Nav::kDown: {
      const int i = std::clamp(make_row_ + (n == Nav::kUp ? -1 : 1), 0, count - 1);
      if (i != make_row_) play(UiSound::kMove, 1.0f + 0.03f * static_cast<float>(i));
      make_row_ = i;
      return;
    }
    case Nav::kLeft:
    case Nav::kRight:
      if (id == kMkName || id == kMkLine || id == kMkSave) {
        play(UiSound::kLocked);
        return;
      }
      make_adjust(id, n == Nav::kLeft ? -1 : 1);
      return;
    case Nav::kConfirm:
      if (id == kMkName || id == kMkLine) {
        typing_ = id == kMkName ? 1 : 2;
        typing_before_ = typing_ == 1 ? draft_.name : draft_.text;
        make_caret_ = static_cast<int>(code_points(typing_before_));  // at the end: the wheel adds a character there
        typing_t0_ = now_;
        play(UiSound::kConfirm);
        return;
      }
      if (id == kMkSave) {
        if (challenge_shown(draft_.name, kNameMost).empty()) draft_.name = auto_name(draft_);
        play(UiSound::kConfirm);
        actions.push_back(Action::kChallengeSave);
        return;
      }
      if (id == kMkScore || id == kMkTime || id == kMkGoal) {
        make_adjust(id, 1);
        return;
      }
      make_adjust(id, 1);  // a rule: on or off
      return;
    default: return;
  }
}

void Ui::challenges_nav(Nav n) {
  if (!st_) return;
  const ChallengeView &cv = st_->challenge;
  const int count = static_cast<int>(cv.list.size()) + 1;
  challenge_sel_ = std::clamp(challenge_sel_, 0, count - 1);
  const bool on_file = challenge_sel_ == count - 1;
  switch (n) {
    case Nav::kUp:
    case Nav::kDown: {
      const int i = std::clamp(challenge_sel_ + (n == Nav::kUp ? -1 : 1), 0, count - 1);
      if (i != challenge_sel_) play(UiSound::kMove, 1.0f + 0.02f * static_cast<float>(std::min(i, 12)));
      challenge_sel_ = i;
      return;
    }
    case Nav::kConfirm:
      if (on_file) {
        play(UiSound::kConfirm);
        actions.push_back(Action::kChallengeOpenFile);
        return;
      }
      practice_start();
      return;
    case Nav::kAlt:
      if (on_file || cv.checking || !cv.list[static_cast<size_t>(challenge_sel_)].has_proof) {
        play(UiSound::kLocked);
        return;
      }
      play(UiSound::kConfirm);
      action_index = challenge_sel_;
      actions.push_back(Action::kChallengeCheckProof);
      return;
    default: return;
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing

void Ui::draw_practice_challenges(const UiState &st, float top) {
  const ChallengeView &cv = st.challenge;
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_), left = edge();
  const float e = ease((t() - 0.05f) / 0.45f);
  const int n = static_cast<int>(cv.list.size());
  const int count = n + 1;
  challenge_sel_ = std::clamp(challenge_sel_, 0, count - 1);
  const bool on_file = challenge_sel_ == n;
  const float keys_room = (tall_ ? 170 : 120) * u;
  const float lx = left, ly = top;
  const float lw = std::round(tall_ ? W - 2 * left : std::min(720 * u, W * 0.38f));
  const float row_h = std::round(84 * u), pad = std::round(14 * u);
  // The challenges scroll; Open a challenge file stays under them, always in sight. Upright, the list keeps up to five
  // rows and the card has the rest.
  const float list_room = tall_ ? std::min(static_cast<float>(count), 5.0f) * row_h + 2 * pad
                                : H - keys_room - ly;
  const int visible = std::max(1, static_cast<int>((list_room - 2 * pad) / row_h) - 1);  // challenges' rows
  {
    const float want = std::clamp(static_cast<float>(std::min(challenge_sel_, std::max(0, n - 1))) -
                                      static_cast<float>(visible) / 2 + 0.5f,
                                  0.0f, static_cast<float>(std::max(0, n - visible)));
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    challenge_scroll_ += (std::round(want) - challenge_scroll_) * (1 - std::exp(-dt * 14));
  }
  const int shown = std::min(n, visible);
  const float lh = static_cast<float>(shown + 1) * row_h + 2 * pad;
  fill_rect(r_, {lx, ly + (1 - e) * 24 * u, lw, lh}, rgb(kDeepNavy, 0.86f * e));
  std::optional<InkLog::Region> in_list;
  in_list.emplace(ink_log(), "the challenge list", SDL_FRect{lx, ly, lw, lh});
  const float list_y = ly + pad;
  const float file_y = list_y + static_cast<float>(shown) * row_h;  // Open a challenge file's row
  // Where row `f` (fractional, as the band moves) is drawn: the challenges as scrolled, the file's row under them.
  auto row_y = [&](float f) {
    const float last = std::max(0.0f, static_cast<float>(n - 1));
    if (n == 0 || f >= static_cast<float>(n)) return file_y;
    const float yl = list_y + (std::min(f, last) - challenge_scroll_) * row_h;
    if (f <= last) return yl;
    const float k = f - last;
    return yl + (file_y - yl) * k;
  };
  {
    const SDL_Rect band_clip{static_cast<int>(lx), static_cast<int>(list_y), static_cast<int>(lw),
                             static_cast<int>(static_cast<float>(shown + 1) * row_h)};
    SDL_SetRenderClipRect(r_, &band_clip);
    float &anim = sel_anim_.try_emplace(Page::kPractice, static_cast<float>(challenge_sel_)).first->second;
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(challenge_sel_) - anim) * (1 - std::exp(-dt * 16));
    if (std::abs(anim - static_cast<float>(challenge_sel_)) > static_cast<float>(count)) anim = static_cast<float>(challenge_sel_);
    const float by = std::round(row_y(anim));
    fill_gradient_v(r_, {lx, by, lw, row_h}, rgb(kTealLight, 0.92f * e), rgb(kTealDark, 0.92f * e));
    fill_rect(r_, {lx, by, 5 * u, row_h}, rgb(kCrimson, e));
  }
  if (n > 0) fill_rect(r_, {lx + 30 * u, file_y, lw - 60 * u, 1}, rgb(kCream, 0.14f * e));
  // More above or below: a small mark at the right of the challenges' rows.
  {
    SDL_SetRenderClipRect(r_, nullptr);
    const float mx = lx + lw - 22 * u, s = 7 * u, wdt = std::max(2.0f, 2.5f * u);
    const SDL_FColor mc = rgb(kGold, 0.85f * e);
    if (challenge_scroll_ > 0.05f) {
      const float cy = list_y + 6 * u;
      thick_line(r_, mx - s, cy + s * 0.6f, mx, cy, wdt, mc);
      thick_line(r_, mx, cy, mx + s, cy + s * 0.6f, wdt, mc);
    }
    if (challenge_scroll_ + static_cast<float>(visible) < static_cast<float>(n) - 0.05f) {
      const float cy = file_y - 6 * u;
      thick_line(r_, mx - s, cy - s * 0.6f, mx, cy, wdt, mc);
      thick_line(r_, mx, cy, mx + s, cy - s * 0.6f, wdt, mc);
    }
  }
  const SDL_Rect clip{static_cast<int>(lx), static_cast<int>(list_y), static_cast<int>(lw),
                      static_cast<int>(static_cast<float>(shown) * row_h)};
  const int first = std::max(0, static_cast<int>(std::floor(challenge_scroll_)));
  std::vector<int> drawn;
  for (int i = first; i < n && i <= first + visible; ++i) drawn.push_back(i);
  drawn.push_back(n);
  for (const int i : drawn) {
    const bool on = i == challenge_sel_;
    SDL_SetRenderClipRect(r_, i == n ? nullptr : &clip);
    const float ry = i == n ? file_y : std::round(list_y + (static_cast<float>(i) - challenge_scroll_) * row_h);
    const float er = ease((t() - 0.03f * static_cast<float>(std::min(i, first + visible) - first)) / 0.4f);
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, er} : rgb(kCream, 0.9f * er);
    const SDL_FColor dim = on ? SDL_FColor{1, 1, 1, 0.78f * er} : rgb(kCream, 0.6f * er);
    if (i > first && i != n) fill_rect(r_, {lx + 30 * u, ry, lw - 60 * u, 1}, rgb(kCream, 0.07f));
    const float x = lx + 40 * u;
    if (i == n) {
      // Open a challenge file: a plus in a ring before it.
      const float cy = ry + row_h / 2;
      const SDL_FColor gold = rgb(kGold, (on ? 1.0f : 0.8f) * er);
      stroke_arc(r_, x + 14 * u, cy, 14 * u, std::max(2.0f, 2.5f * u), 0, 6.2832f, gold);
      fill_rect(r_, {std::round(x + 8 * u), std::round(cy - 1.25f * u), std::round(12 * u), std::max(2.0f, std::round(2.5f * u))}, gold);
      fill_rect(r_, {std::round(x + 12.75f * u), std::round(cy - 6 * u), std::max(2.0f, std::round(2.5f * u)), std::round(12 * u)}, gold);
      const float room = lx + lw - 30 * u - (x + 46 * u);
      type_mid(elide_end(text_, tr(S::kChallengeOpenFile), Weight::kBold, 26 * u, room), x + 46 * u, cy, Face::kLarge, 2,
               on ? Weight::kBold : Weight::kRegular, 26 * u, ink);
      hits_.push_back({{lx, ry, lw, row_h}, 16, i});
      continue;
    }
    const ChallengeEntryView &ce = cv.list[static_cast<size_t>(i)];
    // Done: a check at the right; tried: how many times.
    const float mark_w = 40 * u;
    const float room = lx + lw - 30 * u - mark_w - x;
    text_mid(text_, elide_end(text_, challenge_shown(ce.c.name, kNameMost), Weight::kBold, 25 * u, room), x, ry + 30 * u,
             Weight::kBold, 25 * u, ink);
    std::string sub = entry_label(ce.c.start.stage, ce.c.start.boss);
    const std::vector<ChallengeRule> rules = challenge_rules(ce.c);
    for (const ChallengeRule r : rules)
      if (r != ChallengeRule::kGoal) {
        sub += " · " + challenge_rule_words(ce.c, r);
        break;
      }
    if (rules.size() > 2) sub += " · +" + std::to_string(rules.size() - 2);
    text_mid(text_, elide_end(text_, sub, Weight::kRegular, 19 * u, room), x, ry + 60 * u, Weight::kRegular, 19 * u, dim);
    if (ce.done) {
      check_mark(r_, lx + lw - 30 * u - 20 * u, ry + row_h / 2, u, on ? SDL_FColor{1, 1, 1, er} : rgb(kGold, er));
    } else if (ce.tries > 0) {
      const std::string tn = std::to_string(ce.tries);
      const float tw = type_width(tn, Face::kSmall, 2, Weight::kBold, 20 * u);
      type_mid(tn, lx + lw - 34 * u - tw, ry + row_h / 2, Face::kSmall, 2, Weight::kBold, 20 * u, dim);
    }
    if (ry + row_h > list_y && ry < file_y) {
      const float hy = std::max(ry, list_y);
      hits_.push_back({{lx, hy, lw, std::min(ry + row_h, file_y) - hy}, 16, i});
    }
  }
  SDL_SetRenderClipRect(r_, nullptr);
  in_list.reset();

  // Beside the list (under it, upright): what the one selected asks, or how a challenge gets here.
  const float ex = ease((t() - 0.1f) / 0.5f);
  SDL_FRect area;
  if (tall_)
    area = {lx, std::round(ly + lh + 40 * u), lw, 0};
  else
    area = {std::round(lx + lw + 56 * u), ly, 0, 0};
  area.w = tall_ ? lw : W - area.x - std::round(100 * u);
  area.h = H - keys_room - area.y;
  if (!on_file) {
    draw_challenge_card(st, cv.list[static_cast<size_t>(challenge_sel_)], area, ex);
  } else {
    // The empty list's words, or the file's note; and the last file refused, in words.
    const float ph = std::min(area.h, std::round(420 * u));
    const SDL_FRect panel{area.x, area.y + (1 - ex) * 30 * u, area.w, ph};
    fill_rect(r_, panel, rgb(kDeepNavy, 0.86f * ex));
    fill_rect(r_, {panel.x, panel.y, 6 * u, panel.h}, rgb(cv.refused.empty() ? kCrimson : kPaleRose, ex));
    const InkLog::Region in_panel(ink_log(), "the challenge file panel", panel);
    const float px = panel.x + 56 * u, pw = panel.w - 112 * u;
    float y = panel.y + 96 * u;
    if (!cv.refused.empty()) {
      const std::string title = tr(S::kChallengeRefused);
      const int k = fit_scale({title}, Face::kLarge, 3, pw);
      type_base(title, px, y, Face::kLarge, k, Weight::kDisplay, 42 * u, rgb(kPaleRose, ex));
      y += 64 * u;
      for (const std::string &l : text_.wrap(cv.refused, Weight::kRegular, 25 * u, pw)) {
        if (y > panel.y + panel.h - 30 * u) break;
        text_mid(text_, l, px, y, Weight::kRegular, 25 * u, rgb(kCream, 0.88f * ex));
        y += 38 * u;
      }
    } else {
      const std::string title = tr(n == 0 ? S::kChallengeListEmptyTitle : S::kChallengeOpenFile);
      const int k = fit_scale({title}, Face::kLarge, 3, pw);
      type_base(title, px, y, Face::kLarge, k, Weight::kDisplay, 46 * u, rgb(kCream, ex));
      y += 70 * u;
      const std::string body = tr(n == 0 ? S::kChallengeListEmptyBody : S::kChallengeOpenFileNote);
      for (const std::string &l : text_.wrap(body, Weight::kRegular, 25 * u, pw)) {
        if (y > panel.y + panel.h - 30 * u) break;
        text_mid(text_, l, px, y, Weight::kRegular, 25 * u, rgb(kCream, 0.82f * ex));
        y += 38 * u;
      }
    }
  }
  if (on_file) {
    draw_keys({{cap(Nav::kConfirm), tr(S::kChallengeOpenFile)}, {cap(Nav::kBack), tr(S::kBack)}});
  } else {
    std::vector<std::pair<std::string, std::string>> keys{{cap(Nav::kConfirm), tr(S::kChallengeStart)}};
    if (cv.list[static_cast<size_t>(challenge_sel_)].has_proof && !cv.checking)
      keys.push_back({cap(Nav::kAlt), tr(S::kChallengeCheckProof)});
    keys.push_back({cap(Nav::kBack), tr(S::kBack)});
    draw_keys(keys);
  }
}

void Ui::draw_challenge_card(const UiState &st, const ChallengeEntryView &ce, const SDL_FRect &area, float a) {
  const PracticeView &v = st.practice;
  const Challenge &c = ce.c;
  const float u = s_;
  const float pm = std::round(28 * u);
  const SDL_FRect panel{area.x, area.y + (1 - a) * 30 * u, area.w, area.h};
  fill_rect(r_, panel, rgb(kDeepNavy, 0.88f * a));
  fill_rect(r_, {panel.x, panel.y, panel.w, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.6f * a));
  const InkLog::Region in_card(ink_log(), "the challenge card", panel);
  // The place's picture at the left, as tall as the card allows (twice the board's size at most).
  const int entry = std::clamp((c.start.stage - 1) * 2 + (c.start.boss ? 1 : 0), 0, std::max(0, 2 * v.stages - 1));
  const PracticeEntryView *ev = entry < static_cast<int>(v.entries.size()) ? &v.entries[static_cast<size_t>(entry)] : nullptr;
  float pic_h = std::min(panel.h - 2 * pm, 640 * u);
  float pic_w = std::round(pic_h * 240.0f / 320.0f);
  if (pic_w > panel.w * 0.42f) {
    pic_w = std::round(panel.w * 0.42f);
    pic_h = std::round(pic_w * 320.0f / 240.0f);
  }
  const bool picture = pic_h >= 160 * u;
  const float px = panel.x + pm, py = panel.y + pm;
  if (picture) {
    draw_picture(ev ? ev->picture : nullptr, px, py, pic_w, a, pic_w != 480 * u);
    const std::string name = entry_label(c.start.stage, c.start.boss);
    const float bh = std::round(50 * u);
    fill_gradient_v(r_, {px, py + pic_h - bh, pic_w, bh}, rgb(kTealLight, 0.9f * a), rgb(kTealDark, 0.9f * a));
    fill_rect(r_, {px, py + pic_h - bh, 5 * u, bh}, rgb(kCrimson, a));
    const int kk = fit_scale({name}, Face::kLarge, 2, pic_w - 40 * u);
    type_mid(name, px + 22 * u, py + pic_h - bh / 2, Face::kLarge, kk, Weight::kBold, 26 * u, SDL_FColor{1, 1, 1, a});
  }
  const float ix = picture ? std::round(px + pic_w + 48 * u) : panel.x + 48 * u;
  const float iw = panel.x + panel.w - pm - ix;
  const float bottom = panel.y + panel.h - pm;
  float y = panel.y + pm + 30 * u;
  // The name, large, plain; its line of text under it.
  {
    const std::string name = challenge_shown(c.name, kNameMost);
    float px2 = 38 * u;
    while (px2 > 24 * u && text_.width(name, Weight::kBold, px2) > iw) px2 -= 2 * u;
    text_mid(text_, elide_end(text_, name, Weight::kBold, px2, iw), ix, y, Weight::kBold, px2, rgb(kCream, a));
    y += 48 * u;
    const std::string line = challenge_shown(c.text, kTextMost);
    int lines = 0;
    for (const std::string &l : text_.wrap(line, Weight::kRegular, 22 * u, iw)) {
      if (++lines > 3) break;
      text_mid(text_, l, ix, y, Weight::kRegular, 22 * u, rgb(kCream, 0.78f * a));
      y += 32 * u;
    }
    y += 14 * u;
  }
  // What it asks: the goal, then each rule, a mark before each.
  type_mid(tr(S::kChallengeAsks), ix, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, 0.95f * a));
  y += 40 * u;
  for (const ChallengeRule r : challenge_rules(c)) {
    if (y > bottom - 120 * u) break;
    const bool goal = r == ChallengeRule::kGoal;
    if (goal)
      for (int k = 0; k < static_cast<int>(8 * u); ++k)  // the goal: a small pennant
        fill_rect(r_, {ix + 4 * u, y - 8 * u + static_cast<float>(k), 2 * static_cast<float>(8 * u - static_cast<float>(k)), 1},
                  rgb(kCrimson, a));
    else
      fill_circle(r_, ix + 9 * u, y, 5 * u, rgb(kGold, 0.9f * a));
    text_mid(text_, elide_end(text_, challenge_rule_words(c, r), goal ? Weight::kBold : Weight::kRegular, 23 * u, iw - 32 * u),
             ix + 32 * u, y, goal ? Weight::kBold : Weight::kRegular, 23 * u, rgb(kCream, a));
    y += 36 * u;
  }
  y += 10 * u;
  // The start: its values in a line or two, and the rank's gauge.
  {
    if (y < bottom - 90 * u) {
      const int lines = flow_values(text_, start_values(c), ix, y, iw, 19 * u, 30 * u, 3, a);
      y += static_cast<float>(lines) * 30 * u + (lines ? 6 * u : 0);
    }
    if (c.start.rank && y < bottom - 70 * u) {
      const float lw2 = text_mid(text_, tr(S::kPracticeRank), ix, y + 10 * u, Weight::kRegular, 19 * u, rgb(kCream, 0.66f * a));
      const SDL_FRect g{std::round(lw2 + 16 * u), std::round(y), std::min(320 * u, ix + iw - lw2 - 16 * u), std::round(20 * u)};
      if (g.w > 60 * u) draw_rank_gauge(v, g, *c.start.rank, RankOffer{}, a);
      y += 40 * u;
    }
  }
  // How it stands: done, or not yet and its tries; a proof's check, as it goes or as it ended.
  const ChallengeView &cv = st.challenge;
  const float sy = std::max(y + 16 * u, bottom - 40 * u);
  fill_rect(r_, {ix, sy - 30 * u, iw, 1}, rgb(kCream, 0.12f * a));
  if (cv.checking) {
    const float a0 = now_ * 4.0f;
    stroke_arc(r_, ix + 12 * u, sy, 11 * u, 3 * u, a0, a0 + 4.2f, rgb(kGold, 0.9f * a));
    const float xe = text_mid(text_, std::string(tr(S::kProofChecking)) + "…", ix + 36 * u, sy, Weight::kBold, 21 * u,
                              rgb(kCream, a));
    const float bw = ix + iw - (xe + 24 * u);
    if (bw > 60 * u) {
      fill_rect(r_, {xe + 24 * u, sy - 2 * u, bw, std::round(4 * u)}, rgb(kCream, 0.14f * a));
      fill_rect(r_, {xe + 24 * u, sy - 2 * u, std::round(bw * clamp01(cv.check_progress)), std::round(4 * u)},
                rgb(kGold, 0.95f * a));
    }
  } else if (cv.checked && !cv.check_words.empty()) {
    if (cv.check_held)
      check_mark(r_, ix, sy, u, rgb(kGold, a));
    else
      cross_mark(r_, ix, sy, u, rgb(kPaleRose, a));
    int lines = 0;
    float ly = sy;
    for (const std::string &l : text_.wrap(cv.check_words, Weight::kRegular, 20 * u, iw - 34 * u)) {
      if (++lines > 2) break;
      text_mid(text_, l, ix + 32 * u, ly, Weight::kRegular, 20 * u, rgb(cv.check_held ? kCream : kPaleRose, 0.9f * a));
      ly += 28 * u;
    }
  } else {
    float xe = ix;
    if (ce.done) {
      check_mark(r_, ix, sy, u, rgb(kGold, a));
      xe = text_mid(text_, ce.done_when.empty() ? tr(S::kChallengeDone) : fmt(tr(S::kChallengeDoneOn), ce.done_when),
                    ix + 32 * u, sy, Weight::kBold, 21 * u, rgb(kGold, a));
    } else {
      xe = text_mid(text_, tr(S::kChallengeNotDone), ix, sy, Weight::kBold, 21 * u, rgb(kCream, 0.8f * a));
    }
    if (ce.tries > 0)
      text_mid(text_, fmt(tr(S::kChallengeTries), std::to_string(ce.tries)), xe + 30 * u, sy, Weight::kRegular, 20 * u,
               rgb(kCream, 0.6f * a));
  }
}

void Ui::draw_challenge_make(const UiState &st) {
  const PracticeView &v = st.practice;
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_under(st, 0.8f);
  const float e = ease(t() / 0.35f);
  const std::vector<MakeRow> rows = make_rows();
  const int n = static_cast<int>(rows.size());
  make_row_ = std::clamp(make_row_, 0, n - 1);
  const float row_h = std::round((tall_ ? 62 : 54) * u);
  const float head_h = std::round(178 * u), pad = std::round(14 * u);
  const float note_h = std::round(80 * u);
  // Wide: the rows at the left of the panel, the place's picture at its right. Upright: the rows across, no picture.
  const float cw = std::round(std::min((tall_ ? 1000 : 1440) * u, W - 2 * edge()));
  const float ch = std::round(head_h + static_cast<float>(n) * row_h + 2 * pad + note_h);
  const float x = std::round((W - cw) / 2), y = std::round(std::max(40 * u, (H - 110 * u - ch) / 2) + (1 - e) * 30 * u);
  fill_rect(r_, {x, y, cw, ch}, rgb(kDeepNavy, 0.96f * e));
  fill_rect(r_, {x, y, 6 * u, ch}, rgb(kGold, e));
  std::optional<InkLog::Region> in_box;
  in_box.emplace(ink_log(), "the challenge maker", SDL_FRect{x, y, cw, ch});
  const float pic_room = tall_ ? 0 : std::round(std::min(cw * 0.34f, (ch - 2 * pad) * 240.0f / 320.0f));
  const float lw = cw - pic_room - (pic_room > 0 ? 40 * u : 0);
  // The title, the start it is made from.
  type_base(tr(S::kChallengeMakeTitle), x + 56 * u, y + 76 * u, Face::kLarge, 3, Weight::kDisplay, 46 * u, rgb(kCream, e));
  {
    std::vector<std::pair<std::string, std::string>> vals = start_values(draft_);
    vals.insert(vals.begin(), {std::string(), entry_label(draft_.start.stage, draft_.start.boss)});
    flow_values(text_, vals, x + 58 * u, y + 116 * u, lw - 100 * u, 20 * u, 30 * u, 2, e);
  }
  const float ly = y + head_h;
  {
    float &anim = sel_anim_.try_emplace(Page::kChallengeMake, static_cast<float>(make_row_)).first->second;
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(make_row_) - anim) * (1 - std::exp(-dt * 16));
    fill_gradient_v(r_, {x + 6 * u, std::round(ly + anim * row_h), lw - 6 * u, row_h}, rgb(kTealLight, 0.95f * e),
                    rgb(kTealDark, 0.95f * e));
  }
  const float rx = x + lw - 40 * u;
  for (int i = 0; i < n; ++i) {
    const MakeRow &row = rows[static_cast<size_t>(i)];
    const bool on = i == make_row_;
    const float ry = ly + static_cast<float>(i) * row_h, cy = std::round(ry + row_h / 2);
    const float er = ease((t() - 0.02f * static_cast<float>(i)) / 0.35f) * e;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, er} : rgb(kCream, 0.82f * er);
    if (i) fill_rect(r_, {x + 30 * u, ry, lw - 60 * u, 1}, rgb(kCream, 0.07f * e));
    const float lx2 = x + 56 * u;
    if (row.id == kMkSave) {
      type_mid(tr(row.label), lx2, cy, Face::kLarge, 2, Weight::kBold, 30 * u, ink);
      chevron(r_, rx + 6 * u, cy, 11 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, (on ? 1.0f : 0.5f) * er));
      hits_.push_back({{x, ry, lw, row_h}, 17, i});
      continue;
    }
    const float label_end = type_mid(tr(row.label), lx2, cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular,
                                     28 * u, ink);
    const float vroom = rx - (label_end + 40 * u);
    if (row.id == kMkName || row.id == kMkLine) {
      // The words as they stand, plain, at the right; typed, a caret after them and a frame around.
      const bool here = typing_ == (row.id == kMkName ? 1 : 2);
      const std::string &s = row.id == kMkName ? draft_.name : draft_.text;
      const std::string shown = here ? s : challenge_shown(s, row.id == kMkName ? kNameMost : kTextMost);
      const float vpx = 22 * u;
      const float fx = label_end + 30 * u, fw = rx + 10 * u - fx;
      if (here) {
        fill_rect(r_, {fx, ry + 8 * u, fw, row_h - 16 * u}, rgb(0x000000, 0.35f * er));
        stroke_rect(r_, {fx, ry + 8 * u, fw, row_h - 16 * u}, std::max(1.0f, std::round(2 * u)), rgb(kGold, er));
        // Typed from the keys, the end of the words kept in view and a caret after them; turned with the pad's wheel,
        // the character at its caret lit, marks above and below it, and the caret kept in view.
        const std::vector<std::string> cs = letters_of(shown);
        const bool wheel = pad_in_use();
        const size_t caret = static_cast<size_t>(std::clamp(make_caret_, 0, static_cast<int>(cs.size())));
        const float room = fw - 40 * u, tx = fx + 12 * u;
        auto wide = [&](size_t a, size_t b) { return text_.width(joined(cs, a, b), Weight::kRegular, vpx); };
        size_t from = 0;
        if (!wheel)
          while (from < cs.size() && wide(from, cs.size()) > room) ++from;
        else
          while (from < caret && wide(from, std::min(cs.size(), caret + 1)) + 24 * u > room) ++from;
        const std::string tail = elide_end(text_, joined(cs, from), Weight::kRegular, vpx, room);
        if (wheel) {
          const float before = wide(from, caret);
          const float cwid = caret < cs.size() ? text_.width(cs[caret], Weight::kRegular, vpx) : 14 * u;
          const float bw = std::max(cwid, 12 * u) + 6 * u;
          fill_rect(r_, {std::round(tx + before - 3 * u), ry + 14 * u, std::round(bw), row_h - 28 * u}, rgb(kTealDark, 0.95f * er));
          const float mx = tx + before - 3 * u + bw / 2, top = ry + 8 * u, foot = ry + row_h - 8 * u;
          thick_line(r_, mx - 7 * u, top + 11 * u, mx, top + 4 * u, 2.2f * u, rgb(kGold, er));
          thick_line(r_, mx, top + 4 * u, mx + 7 * u, top + 11 * u, 2.2f * u, rgb(kGold, er));
          thick_line(r_, mx - 7 * u, foot - 11 * u, mx, foot - 4 * u, 2.2f * u, rgb(kGold, er));
          thick_line(r_, mx, foot - 4 * u, mx + 7 * u, foot - 11 * u, 2.2f * u, rgb(kGold, er));
        }
        const float te = text_mid(text_, tail, tx, cy, Weight::kRegular, vpx, SDL_FColor{1, 1, 1, er});
        if (!wheel && std::fmod(now_ - typing_t0_, 1.0f) < 0.6f)
          fill_rect(r_, {te + 3 * u, cy - 14 * u, std::max(2.0f, std::round(2 * u)), 28 * u}, rgb(kGold, er));
      } else if (vroom > 40 * u) {
        const std::string said = shown.empty() ? std::string(tr(S::kChallengeNone)) : shown;
        const std::string cut = elide_end(text_, said, Weight::kRegular, vpx, vroom);
        const float w = text_.width(cut, Weight::kRegular, vpx);
        text_mid(text_, cut, rx + 6 * u - w, cy, Weight::kRegular, vpx,
                 shown.empty() ? rgb(kCream, 0.45f * er) : ink);
      }
      hits_.push_back({{x, ry, lw, row_h}, 17, i});
      continue;
    }
    // A value between chevrons, or a rule on or off.
    std::string value;
    bool toggle = false, flag = false;
    switch (row.id) {
      case kMkGoal: value = challenge_rule_words(draft_, ChallengeRule::kGoal); break;
      case kMkScore: value = draft_.score > 0 ? shown_score(draft_.score) : tr(S::kChallengeNone); break;
      case kMkTime: value = draft_.seconds > 0 ? shown_length(draft_.seconds) : tr(S::kChallengeNone); break;
      case kMkNoBombs: toggle = true; flag = draft_.no_bombs; break;
      case kMkNoMiss: toggle = true; flag = draft_.no_miss; break;
      case kMkSameShip: toggle = true; flag = draft_.same_ship; break;
      case kMkSameShot: toggle = true; flag = draft_.same_shot; break;
      default: break;
    }
    if (toggle) {
      // A switch: a pill, gold and to the right when the rule is on.
      const float sw = std::round(56 * u), sh = std::round(28 * u), sx = rx + 6 * u - sw;
      fill_rect(r_, {sx, cy - sh / 2, sw, sh}, flag ? rgb(kGold, 0.9f * er) : rgb(kCream, 0.18f * er));
      fill_rect(r_, {flag ? sx + sw - sh + 4 * u : sx + 4 * u, cy - sh / 2 + 4 * u, sh - 8 * u, sh - 8 * u},
                flag ? rgb(kDeepNavy, er) : rgb(kCream, 0.7f * er));
      const std::string word = tr(flag ? S::kOn : S::kOff);
      const float ww = text_.width(word, Weight::kBold, 20 * u);
      text_mid(text_, word, sx - 16 * u - ww, cy, Weight::kBold, 20 * u, flag ? ink : rgb(kCream, 0.5f * er));
      hits_.push_back({{x, ry, lw, row_h}, 17, i});
      continue;
    }
    const float vpx = 24 * u;
    const std::string cut = elide_end(text_, value, Weight::kBold, vpx, std::max(40 * u, vroom - 60 * u));
    const float vw = text_.width(cut, Weight::kBold, vpx);
    const float arrows = on ? 1.0f : 0.35f;
    chevron(r_, rx - vw - 34 * u, cy, 9 * u, std::max(2.0f, 3 * u), -1, rgb(kGold, arrows * er));
    text_mid(text_, cut, rx - vw - 16 * u, cy, Weight::kBold, vpx, ink);
    chevron(r_, rx + 6 * u, cy, 9 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, arrows * er));
    hits_.push_back({{rx - vw - 60 * u, ry, 40 * u, row_h}, 2, i});
    hits_.push_back({{rx - 10 * u, ry, 40 * u, row_h}, 3, i});
    hits_.push_back({{x, ry, lw, row_h}, 17, i});
  }
  // Under the rows: the selected row's note, or how typing goes.
  {
    const std::string note = typing_ ? tr(pad_in_use() ? S::kChallengeTypingPad : S::kChallengeTyping)
                                     : tr(rows[static_cast<size_t>(make_row_)].note);
    float ny = ly + static_cast<float>(n) * row_h + pad + 22 * u;
    int lines = 0;
    for (const std::string &l : text_.wrap(note, Weight::kRegular, 21 * u, lw - 110 * u)) {
      if (++lines > 2) break;
      text_mid(text_, l, x + 58 * u, ny, Weight::kRegular, 21 * u, rgb(typing_ ? kGold : kCream, 0.78f * e));
      ny += 30 * u;
    }
  }
  // The place's picture, at the panel's right.
  if (pic_room > 120 * u) {
    const int entry = std::clamp((draft_.start.stage - 1) * 2 + (draft_.start.boss ? 1 : 0), 0, std::max(0, 2 * v.stages - 1));
    const PracticeEntryView *ev = entry < static_cast<int>(v.entries.size()) ? &v.entries[static_cast<size_t>(entry)] : nullptr;
    float pw = pic_room - 30 * u, ph = std::round(pw * 320.0f / 240.0f);
    if (ph > ch - 2 * pad - 20 * u) {
      ph = ch - 2 * pad - 20 * u;
      pw = std::round(ph * 240.0f / 320.0f);
    }
    const float ppx = x + cw - 30 * u - pw, ppy = std::round(y + (ch - ph) / 2);
    draw_picture(ev ? ev->picture : nullptr, ppx, ppy, pw, e, true);
    const std::string name = entry_label(draft_.start.stage, draft_.start.boss);
    const float bh = std::round(48 * u);
    fill_gradient_v(r_, {ppx, ppy + ph - bh, pw, bh}, rgb(kTealLight, 0.9f * e), rgb(kTealDark, 0.9f * e));
    fill_rect(r_, {ppx, ppy + ph - bh, 5 * u, bh}, rgb(kCrimson, e));
    const int kk = fit_scale({name}, Face::kLarge, 2, pw - 40 * u);
    type_mid(name, ppx + 20 * u, ppy + ph - bh / 2, Face::kLarge, kk, Weight::kBold, 24 * u, SDL_FColor{1, 1, 1, e});
  }
  in_box.reset();
  if (typing_)
    draw_keys({{"Enter", tr(S::kChallengeDone)}, {"Esc", tr(S::kCancel)}});
  else
    draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kLeft), tr(S::kChange)}, {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_challenge_end(const UiState &st) {
  const ChallengeView &cv = st.challenge;
  const Challenge &c = cv.c;
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  draw_frozen_game(st, 0.72f);
  const float e = ease(t() / 0.45f);
  const bool done = cv.verdict.state == ChallengeState::kDone;
  const std::vector<Item> list = items(Page::kChallengeEnd);
  const float row_h = row_for(Face::kLarge, 2, 66 * u);
  const float cw = std::round(std::min(980 * u, W - 2 * edge()));
  const float body_h = std::round(352 * u);
  const float ch = std::round(body_h + row_h * static_cast<float>(list.size()) + 40 * u);
  const float x = std::round((W - cw) / 2), y = std::round(std::max(30 * u, (H - 100 * u - ch) / 2) + (1 - e) * 30 * u);
  fill_rect(r_, {x, y, cw, ch}, rgb(kDeepNavy, 0.95f * e));
  fill_rect(r_, {x, y, 6 * u, ch}, rgb(done ? kGold : kCrimson, e));
  std::optional<InkLog::Region> in_box;
  in_box.emplace(ink_log(), "the challenge's end box", SDL_FRect{x, y, cw, ch});
  const float ix = x + 60 * u, iw = cw - 120 * u;
  // The verdict, its mark, the challenge's name.
  {
    const std::string title = tr(done ? S::kChallengeDoneTitle : S::kChallengeFailedTitle);
    const int k = fit_scale({title}, Face::kLarge, 3, iw - 50 * u);
    if (done)
      check_mark(r_, ix, y + 78 * u, 1.6f * u, rgb(kGold, e));
    else
      cross_mark(r_, ix + 2 * u, y + 78 * u, 1.4f * u, rgb(kCrimson, e));
    type_base(title, ix + 50 * u, y + 96 * u, Face::kLarge, k, Weight::kDisplay, 50 * u, rgb(done ? kGold : kCream, e));
    text_mid(text_, elide_end(text_, challenge_shown(c.name, kNameMost), Weight::kBold, 24 * u, iw), ix, y + 140 * u,
             Weight::kBold, 24 * u, rgb(kCream, 0.85f * e));
  }
  // What ended it, the time it took and the score.
  float by = y + 186 * u;
  text_mid(text_, elide_end(text_, challenge_why_words(c, cv.verdict), Weight::kRegular, 25 * u, iw), ix, by,
           Weight::kRegular, 25 * u, rgb(done ? kCream : kPaleRose, e));
  by += 50 * u;
  {
    // Two figures, each a small gold label over its value in the game's face.
    const std::pair<std::string, std::string> figs[] = {
        {tr(S::kReplayLength), shown_length(static_cast<double>(cv.verdict.played) / kRate)},
        {tr(S::kChallengeScore), shown_score(cv.verdict.score)}};
    float fx = ix;
    for (const auto &[label, value] : figs) {
      const float le = text_mid(text_, label, fx, by - 16 * u, Weight::kBold, 17 * u, rgb(kGold, 0.9f * e));
      const float ve = type_mid(value, fx, by + 16 * u, Face::kSmall, 3, Weight::kBold, 30 * u, rgb(kCream, e));
      fx = std::round(std::max(le, ve) + 70 * u);
    }
  }
  by += 62 * u;
  // The proof: kept, being checked, or as the check found it.
  if (cv.checking) {
    const float a0 = now_ * 4.0f;
    stroke_arc(r_, ix + 11 * u, by, 10 * u, 3 * u, a0, a0 + 4.2f, rgb(kGold, 0.9f * e));
    const float xe = text_mid(text_, std::string(tr(S::kProofChecking)) + "…", ix + 34 * u, by, Weight::kRegular,
                              21 * u, rgb(kCream, 0.9f * e));
    const float bw = ix + iw - (xe + 24 * u);
    if (bw > 60 * u) {
      fill_rect(r_, {xe + 24 * u, by - 2 * u, bw, std::round(4 * u)}, rgb(kCream, 0.14f * e));
      fill_rect(r_, {xe + 24 * u, by - 2 * u, std::round(bw * clamp01(cv.check_progress)), std::round(4 * u)},
                rgb(kGold, 0.95f * e));
    }
  } else if (cv.checked && !cv.check_words.empty()) {
    if (cv.check_held)
      check_mark(r_, ix, by, u, rgb(kGold, e));
    else
      cross_mark(r_, ix, by, u, rgb(kPaleRose, e));
    text_mid(text_, elide_end(text_, cv.check_words, Weight::kRegular, 21 * u, iw - 34 * u), ix + 32 * u, by,
             Weight::kRegular, 21 * u, rgb(cv.check_held ? kCream : kPaleRose, 0.9f * e));
  } else if (cv.proof_kept) {
    text_mid(text_, elide_end(text_, tr(S::kChallengeProofKept), Weight::kRegular, 21 * u, iw), ix, by,
             Weight::kRegular, 21 * u, rgb(kCream, 0.6f * e));
  }
  // The choices, the selected one on the band (a locked one dimmed).
  const int sel = selection(Page::kChallengeEnd);
  float &anim = sel_anim_.try_emplace(Page::kChallengeEnd, static_cast<float>(sel)).first->second;
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const float ly = y + body_h;
  fill_gradient_v(r_, {x + 6 * u, std::round(ly + anim * row_h), cw - 6 * u, row_h}, rgb(kTealLight, 0.95f * e),
                  rgb(kTealDark, 0.95f * e));
  for (size_t i = 0; i < list.size(); ++i) {
    const bool on = static_cast<int>(i) == sel;
    const bool locked = list[i].kind == K::kLocked;
    const float cy = std::round(ly + static_cast<float>(i) * row_h + row_h / 2);
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, (locked ? 0.6f : 1.0f) * e} : rgb(kCream, (locked ? 0.35f : 0.75f) * e);
    type_mid(tr(list[i].label), ix + (on ? 10 * u : 0), cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular,
             32 * u, ink);
    hits_.push_back({{x, ly + static_cast<float>(i) * row_h, cw, row_h}, 0, static_cast<int>(i)});
  }
  in_box.reset();
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kChallengeBackTo)}});
}

}  // namespace rg
