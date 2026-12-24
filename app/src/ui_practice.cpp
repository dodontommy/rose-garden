// The Practice page (ui.h, practice_view.h): from a stage or boss, with what the start sets and the rank's gauge, or
// from a moment of one of the player's own replays; the dialog said once before the first practice start, and the
// panel shown while a start is being made.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "gadgets.h"
#include "ink_log.h"
#include "practice_state.h"
#include "replay.h"
#include "replay_seek.h"
#include "ui.h"
#include "ui_parts.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

namespace {

// The rows of the first tab, those the game has.
enum PracticeRowId { kPrWhere, kPrShip, kPrCustom, kPrLives, kPrBombs, kPrPower, kPrOptions, kPrOptionType, kPrMedal,
                     kPrShield, kPrRank, kPrStart };

constexpr int kShieldStep = 0x10;  // the shield's charge goes by eighths
constexpr int kRankSteps = 40;     // left and right go across the gauge in this many steps

int entries_of(const PracticeView &v) { return std::max(1, 2 * v.stages); }

std::string shield_text(int v) { return std::to_string((std::clamp(v, 0, 0x80) * 100 + 64) / 0x80) + "%"; }

// The gauge's share at `raw`: Black Label's as the game draws it (empty at 0xFFFFFF), the others' as the gadgets do.
float gauge_fill(const PracticeView &v, uint32_t raw) {
  if (v.own_gauge) return raw >= 0xFFFFFFu ? 0.0f : static_cast<float>(0xFFFFFFu - raw) / static_cast<float>(0xFFFFFF);
  return rank_fill(raw, v.rank_top);
}

SDL_FColor mix(uint32_t a, uint32_t b, float t, float alpha) {
  const SDL_FColor x = rgb(a), y = rgb(b);
  return SDL_FColor{x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t, alpha};
}

// The gauge's colour at `raw`: Black Label's own (blue, green at the middle, red at the hardest: findings.md, "Black
// Label's own rank gauge"), else the gadgets' (the poster's teal, gold and crimson).
SDL_FColor gauge_colour(const PracticeView &v, uint32_t raw, float alpha) {
  if (v.own_gauge) {
    const uint32_t d = 0xFFFFFFu - std::min(raw, 0xFFFFFFu);
    const int vv = static_cast<int>(2 * (d >> 16));
    const int r = std::max(0, vv - 255), g = vv <= 255 ? vv : 510 - vv, b = std::max(0, 255 - vv);
    return SDL_FColor{static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f,
                      alpha};
  }
  const float t = gauge_fill(v, raw);
  return t < 0.5f ? mix(kTealLight, kGold, t * 2, alpha) : mix(kGold, kCrimson, t * 2 - 1, alpha);
}

// What the rank chosen means, against the player's own replays (or the reference credit's) there.
S rank_meaning(const PracticeView &v, uint32_t raw, const RankOffer &o) {
  const uint32_t top = v.own_gauge ? 0xFFFFFFu : v.rank_top;
  if (o.known && o.from_replays) {
    if (raw == o.usual) return S::kPracticeRankUsual;
    if (raw == o.lowest) return S::kPracticeRankLowest;
    if (raw == o.highest) return S::kPracticeRankHighest;
  } else if (o.known && raw == o.usual) {
    return S::kPracticeRankReference;
  }
  if (raw == 0) return S::kPracticeRankMost;
  if (raw >= top) return S::kPracticeRankLeast;
  if (!o.known) return S::kPracticeRankLeast;
  if (o.from_replays) {
    if (raw < o.highest) return S::kPracticeRankBeyond;
    if (raw > o.lowest) return S::kPracticeRankBelow;
    return raw < o.usual ? S::kPracticeRankHarder : S::kPracticeRankEasier;
  }
  return raw < o.usual ? S::kPracticeRankRefHarder : S::kPracticeRankRefEasier;
}

}  // namespace

std::string entry_label(int stage, bool boss) {
  return fmt(tr(boss ? S::kPracticeBossN : S::kPracticeStageN), std::to_string(stage));
}

std::vector<PracticeMomentView> practice_moments(const std::vector<Moment> &moments) {
  // The board's frame rate (app.h, App::kFrameRate), for where a moment falls in the replay.
  constexpr double kRate = 60.024;
  std::vector<PracticeMomentView> out;
  int stage = 0;
  for (const Moment &m : moments) {
    PracticeMomentView v;
    v.frame = m.frame;
    v.kind = m.kind;
    v.value = m.value;
    switch (m.kind) {
      case MomentKind::kCredit:
        stage = 1;
        v.label = tr(S::kPracticeMomentCredit);
        break;
      case MomentKind::kStage:
        stage = m.value;
        v.label = entry_label(m.value, false);
        break;
      case MomentKind::kBoss:
        // 100,000 and up: the stage's boss; below, a mid-boss (findings.md, "Seeking in a replay").
        v.label = m.value >= 100000 ? entry_label(std::max(1, stage), true) : tr(S::kPracticeMomentMidBoss);
        break;
      case MomentKind::kLifeLost: v.label = tr(S::kPracticeMomentLifeLost); break;
      case MomentKind::kBomb: v.label = tr(S::kPracticeMomentBomb); break;
      case MomentKind::kExtend: v.label = tr(S::kPracticeMomentExtend); break;
      case MomentKind::kContinue: v.label = tr(S::kPracticeMomentContinue); break;
      default: continue;  // a boss beaten or gone, the game over, the end: nothing to take over at
    }
    v.stage = stage;
    v.time = shown_length(static_cast<double>(m.frame) / kRate);
    out.push_back(std::move(v));
  }
  return out;
}

struct Ui::PracticeRow {
  int id;
  S label, note;
};

std::vector<Ui::PracticeRow> Ui::practice_rows() const {
  std::vector<PracticeRow> rows;
  if (!st_ || !st_->practice.known) return rows;
  const PracticeView &v = st_->practice;
  rows.push_back({kPrWhere, S::kPracticeWhere, S::kPracticeWhereNote});
  if (v.ships > 1)
    rows.push_back({kPrShip, v.customs > 0 ? S::kPracticeWeapon : S::kPracticeCharacter, S::kPracticeValueNote});
  if (v.customs > 0) rows.push_back({kPrCustom, S::kPracticeCustom, S::kPracticeValueNote});
  rows.push_back({kPrLives, S::kPracticeLives, S::kPracticeValueNote});
  if (v.has_bombs) rows.push_back({kPrBombs, S::kPracticeBombs, S::kPracticeValueNote});
  if (v.has_power) rows.push_back({kPrPower, S::kPracticePower, S::kPracticeValueNote});
  if (v.has_options) rows.push_back({kPrOptions, S::kPracticeOptions, S::kPracticeValueNote});
  if (v.option_types > 0) rows.push_back({kPrOptionType, S::kPracticeOptionType, S::kPracticeValueNote});
  if (v.has_medal) rows.push_back({kPrMedal, S::kPracticeMedal, S::kPracticeValueNote});
  if (v.has_shield) rows.push_back({kPrShield, S::kPracticeShield, S::kPracticeValueNote});
  rows.push_back({kPrRank, S::kPracticeRank, S::kPracticeRankUsual});
  rows.push_back({kPrStart, S::kPracticeStart, S::kPracticeStartNote});
  return rows;
}

int Ui::practice_row_count() const {
  if (practice_.tab == 0) return static_cast<int>(practice_rows().size());
  if (!st_) return 0;
  if (practice_.tab == 2) return static_cast<int>(st_->challenge.list.size()) + 1;  // and Open a challenge file
  return practice_level_ == 0 ? static_cast<int>(st_->practice.replays.size())
                              : static_cast<int>(st_->practice.moments.size());
}

void Ui::set_practice_choice(const PracticeChoice &c) {
  practice_ = c;
  practice_.tab = std::clamp(practice_.tab, 0, 2);
  practice_row_ = 0;
  practice_level_ = 0;
  practice_replay_ = 0;
  practice_moment_ = 0;
  practice_ask_ = false;
}

void Ui::practice_follow_usual() {
  if (!st_ || !st_->practice.known) return;
  const PracticeView &v = st_->practice;
  practice_.entry = std::clamp(practice_.entry, 0, entries_of(v) - 1);
  practice_.ship = std::clamp(practice_.ship, 0, std::max(0, v.ships - 1));
  practice_.custom = std::clamp(practice_.custom, 0, std::max(0, v.customs - 1));
  practice_.option_type = std::clamp(practice_.option_type, 0, std::max(0, v.option_types - 1));
  if (practice_.set || practice_.entry >= static_cast<int>(v.entries.size())) return;
  const PracticeEntryView &e = v.entries[static_cast<size_t>(practice_.entry)];
  practice_.lives = e.lives;
  practice_.bombs = e.bombs;
  practice_.power = e.power;
  practice_.options = e.options;
  practice_.medal = e.medal;
  practice_.shield = e.shield;
  const uint32_t top = v.own_gauge ? 0xFFFFFFu : v.rank_top;
  practice_.rank = e.offer.known ? std::min(e.offer.usual, top) : top;
}

PracticeSetup Ui::practice_setup() const {
  PracticeSetup s;
  if (!st_ || !st_->practice.known) return s;
  const PracticeView &v = st_->practice;
  const int entry = std::clamp(practice_.entry, 0, entries_of(v) - 1);
  s.stage = entry / 2 + 1;
  s.boss = entry % 2 == 1;
  s.ship = std::clamp(practice_.ship, 0, std::max(0, v.ships - 1));
  s.custom = std::clamp(practice_.custom, 0, std::max(0, v.customs - 1));
  s.lives = std::clamp(practice_.lives, 0, v.most_lives);
  if (v.has_bombs) s.bombs = std::clamp(practice_.bombs, 0, v.most_bombs);
  if (v.has_power) s.power = std::clamp(practice_.power, 0, v.most_power);
  if (v.has_options) s.options = std::clamp(practice_.options, 0, v.most_options);
  if (v.has_options && v.option_types > 0) s.option_type = std::clamp(practice_.option_type, 0, v.option_types - 1);
  if (v.has_medal) s.medal = std::clamp(practice_.medal, 0, v.most_medal);
  if (v.has_shield) s.shield = std::clamp(practice_.shield, 0, v.most_shield);
  s.rank = std::min(practice_.rank, v.own_gauge ? 0xFFFFFFu : v.rank_top);
  return s;
}

void Ui::practice_adjust(int row_id, int dir) {
  if (!st_) return;
  const PracticeView &v = st_->practice;
  auto step = [&](int &value, int lo, int hi, int by, bool round) {
    int n = value + dir * by;
    if (round) n = n > hi ? lo : n < lo ? hi : n;
    n = std::clamp(n, lo, hi);
    if (n == value) {
      play(UiSound::kLocked);
      return false;
    }
    value = n;
    return true;
  };
  bool changed = false;
  switch (row_id) {
    case kPrWhere:
      changed = step(practice_.entry, 0, entries_of(v) - 1, 1, false);
      if (changed) practice_.set = false;  // the usual values of the new place
      break;
    case kPrShip: changed = step(practice_.ship, 0, v.ships - 1, 1, true); break;
    case kPrCustom: changed = step(practice_.custom, 0, v.customs - 1, 1, true); break;
    case kPrLives: changed = step(practice_.lives, 0, v.most_lives, 1, false); break;
    case kPrBombs: changed = step(practice_.bombs, 0, v.most_bombs, 1, false); break;
    case kPrPower: changed = step(practice_.power, 0, v.most_power, 1, false); break;
    case kPrOptions: changed = step(practice_.options, 0, v.most_options, 1, false); break;
    case kPrOptionType: changed = step(practice_.option_type, 0, v.option_types - 1, 1, true); break;
    case kPrMedal: changed = step(practice_.medal, 0, v.most_medal, 1, false); break;
    case kPrShield: changed = step(practice_.shield, 0, v.most_shield, kShieldStep, false); break;
    case kPrRank: {
      // Right is harder (the gauge fills, the raw value falls). A step stops at a mark it passes, so the player's usual,
      // lowest and highest (or the reference) are reached exactly.
      const uint32_t top = v.own_gauge ? 0xFFFFFFu : v.rank_top;
      const int64_t by = std::max<int64_t>(1, top / kRankSteps);
      const int64_t now = std::min(practice_.rank, top);
      int64_t next = std::clamp<int64_t>(now - dir * by, 0, top);
      const int entry = practice_.entry;
      if (entry >= 0 && entry < static_cast<int>(v.entries.size())) {
        const RankOffer &o = v.entries[static_cast<size_t>(entry)].offer;
        if (o.known)
          for (const uint32_t m : {o.lowest, o.usual, o.highest}) {
            const int64_t mm = std::min<uint32_t>(m, top);
            if (dir > 0 && mm < now && mm > next) next = mm;
            if (dir < 0 && mm > now && mm < next) next = mm;
          }
      }
      if (next == now) {
        play(UiSound::kLocked);
        break;
      }
      practice_.rank = static_cast<uint32_t>(next);
      changed = true;
      break;
    }
    default: break;
  }
  if (!changed) return;
  if (row_id != kPrWhere && row_id != kPrShip && row_id != kPrCustom && row_id != kPrOptionType) practice_.set = true;
  practice_changed = true;
  play(UiSound::kAdjust);
}

void Ui::practice_start() {
  if (!set_.practice_told) {
    // Said once, plainly, before the first practice start ever.
    ask_practice_told();
    return;
  }
  play(UiSound::kConfirm);
  if (practice_.tab == 2) action_index = challenge_sel_;
  actions.push_back(practice_.tab == 0   ? Action::kPracticeStart
                    : practice_.tab == 2 ? Action::kChallengeStart
                                         : Action::kPracticeTakeOver);
}

void Ui::ask_practice_told() {
  practice_ask_ = true;
  practice_ask_sel_ = 0;
  practice_ask_t0_ = now_;
  play(UiSound::kPage);
}

void Ui::practice_ask_nav(Nav n) {
  if (n == Nav::kUp || n == Nav::kLeft || n == Nav::kDown || n == Nav::kRight) {
    practice_ask_sel_ = 1 - practice_ask_sel_;
    play(UiSound::kMove);
  } else if (n == Nav::kBack) {
    practice_ask_ = false;
    play(UiSound::kBack);
  } else if (n == Nav::kConfirm) {
    practice_ask_ = false;
    if (practice_ask_sel_ != 0) {
      play(UiSound::kBack);
      return;
    }
    set_.practice_told = true;
    settings_changed = true;
    if (page() == Page::kPause) {  // over a replay's pause: its Take over here
      play(UiSound::kConfirm);
      actions.push_back(Action::kPracticeTakeOverHere);
    } else {
      practice_start();
    }
  }
}

void Ui::practice_nav(Nav n) {
  if (!st_ || !st_->practice.known) return;
  const PracticeView &v = st_->practice;
  if (v.preparing) return;  // Back lets it go (back()); nothing else while it is made
  if (practice_ask_) {
    practice_ask_nav(n);
    return;
  }
  if (n == Nav::kPrevTab || n == Nav::kNextTab) {
    const int t = std::clamp(practice_.tab + (n == Nav::kNextTab ? 1 : -1), 0, 2);
    if (t == practice_.tab) return;
    practice_.tab = t;
    practice_level_ = 0;
    practice_changed = true;
    page_t0_ = now_ - 0.3f;
    play(UiSound::kPage);
    return;
  }
  if (practice_.tab == 2) {
    challenges_nav(n);
    return;
  }
  if (practice_.tab == 0) {
    if (n == Nav::kAdd) {  // a challenge made from the start shown
      open_challenge_make();
      return;
    }
    const std::vector<PracticeRow> rows = practice_rows();
    const int count = static_cast<int>(rows.size());
    if (count == 0) return;
    practice_row_ = std::clamp(practice_row_, 0, count - 1);
    switch (n) {
      case Nav::kUp:
      case Nav::kDown: {
        const int i = std::clamp(practice_row_ + (n == Nav::kUp ? -1 : 1), 0, count - 1);
        if (i != practice_row_) play(UiSound::kMove, 1.0f + 0.03f * static_cast<float>(i));
        practice_row_ = i;
        return;
      }
      case Nav::kLeft:
      case Nav::kRight: practice_adjust(rows[static_cast<size_t>(practice_row_)].id, n == Nav::kLeft ? -1 : 1); return;
      case Nav::kAlt:
        // The usual values of this place again.
        if (practice_.set) {
          practice_.set = false;
          practice_changed = true;
          play(UiSound::kAdjust);
        } else {
          play(UiSound::kLocked);
        }
        return;
      case Nav::kConfirm: practice_start(); return;  // from any row: what is shown is a fair try
      default: return;
    }
  }
  // From your own run: a replay, then its moments.
  const int count = practice_row_count();
  switch (n) {
    case Nav::kUp:
    case Nav::kDown: {
      if (count == 0) return;
      int &at = practice_level_ == 0 ? practice_replay_ : practice_moment_;
      const int i = std::clamp(at + (n == Nav::kUp ? -1 : 1), 0, count - 1);
      if (i != at) play(UiSound::kMove, 1.0f + 0.02f * static_cast<float>(std::min(i, 12)));
      at = i;
      return;
    }
    case Nav::kConfirm:
      if (count == 0) {
        play(UiSound::kLocked);
        return;
      }
      if (practice_level_ == 0) {
        practice_replay_ = std::clamp(practice_replay_, 0, count - 1);
        action_index = practice_replay_;
        actions.push_back(Action::kPracticeMoments);
        // The first moment; the program moves it to the one taken over last, if it is this replay's, once it is found.
        practice_moment_ = 0;
        practice_level_ = 1;
        practice_moment_scroll_ = 0;
        play(UiSound::kConfirm);
        return;
      }
      {
        practice_moment_ = std::clamp(practice_moment_, 0, count - 1);
        const PracticeMomentView &m = v.moments[static_cast<size_t>(practice_moment_)];
        if (v.replay_open < 0 || v.replay_open >= static_cast<int>(v.replays.size())) return;
        practice_.replay = v.replays[static_cast<size_t>(v.replay_open)].name;
        practice_.moment = m.frame;
        practice_changed = true;
        practice_start();
      }
      return;
    default: return;
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing

void Ui::draw_rank_gauge(const PracticeView &v, const SDL_FRect &g, uint32_t raw, const RankOffer &o, float a) {
  const float u = s_, line = std::max(1.0f, std::round(u)), rim = std::max(1.0f, std::round(2 * u));
  fill_rect(r_, g, rgb(0x000000, 0.45f * a));
  const SDL_FRect in{g.x + rim, g.y + rim, g.w - 2 * rim, g.h - 2 * rim};
  const float f = gauge_fill(v, raw);
  if (f > 0) {
    const SDL_FColor c = gauge_colour(v, raw, a);
    const float w = std::round(in.w * f);
    fill_gradient_v(r_, {in.x, in.y, w, in.h}, c, {c.r * 0.72f, c.g * 0.72f, c.b * 0.72f, a});
    fill_rect(r_, {in.x, in.y, w, std::max(1.0f, std::round(in.h * 0.28f))}, rgb(0xffffff, 0.26f * a));
  }
  for (int i = 1; i < 4; ++i)
    fill_rect(r_, {std::round(in.x + in.w * static_cast<float>(i) / 4), in.y + in.h - std::round(in.h * 0.25f), line,
                   std::round(in.h * 0.25f)},
              rgb(kCream, 0.4f * a));
  fill_rect(r_, {g.x, g.y, g.w, rim}, rgb(kCream, 0.34f * a));
  fill_rect(r_, {g.x, g.y + g.h - rim, g.w, rim}, rgb(kCream, 0.34f * a));
  fill_rect(r_, {g.x, in.y, rim, in.h}, rgb(kCream, 0.34f * a));
  fill_rect(r_, {g.x + g.w - rim, in.y, rim, in.h}, rgb(kCream, 0.34f * a));
  if (!o.known) return;
  // The marks under it: the player's lowest and highest and their usual (or, with no replay there, the reference
  // credit's), each a notch reaching into the gauge with its name below. Names that would run into one another are
  // left to the usual one.
  struct Mark {
    uint32_t raw;
    S name;
    bool main;
  };
  std::vector<Mark> marks;
  if (o.from_replays) {
    marks.push_back({o.usual, S::kPracticeMarkUsual, true});
    if (o.lowest != o.usual) marks.push_back({o.lowest, S::kPracticeMarkLow, false});
    if (o.highest != o.usual) marks.push_back({o.highest, S::kPracticeMarkHigh, false});
  } else {
    marks.push_back({o.usual, S::kPracticeMarkRef, true});
  }
  std::vector<std::pair<float, float>> taken;  // the names' spans drawn so far
  for (const Mark &m : marks) {
    const float x = std::round(in.x + in.w * gauge_fill(v, m.raw));
    const float nh = std::round((m.main ? 14 : 10) * u);
    const SDL_FColor c = m.main ? rgb(kGold, a) : rgb(kCream, 0.8f * a);
    fill_rect(r_, {x - line, g.y + g.h - nh / 2, 2 * line, nh}, c);
    // A small triangle under the gauge pointing up at it.
    for (int k = 0; k < static_cast<int>(6 * u); ++k)
      fill_rect(r_, {x - static_cast<float>(k), g.y + g.h + nh / 2 + static_cast<float>(k), 2 * static_cast<float>(k) + 1, 1}, c);
    const std::string name = tr(m.name);
    const float px = 17 * u, tw = text_.width(name, Weight::kBold, px);
    float tx = std::clamp(x - tw / 2, g.x, g.x + g.w - tw);
    bool clear = true;
    for (const auto &[l, r] : taken) clear = clear && (tx + tw + 10 * u < l || tx > r + 10 * u);
    if (!clear) continue;
    taken.push_back({tx, tx + tw});
    text_mid(text_, name, tx, g.y + g.h + nh / 2 + 6 * u + 16 * u, m.main ? Weight::kBold : Weight::kRegular, px, c);
  }
}

void Ui::draw_practice(const UiState &st) {
  const float u = s_;
  const PracticeView &v = st.practice;
  const bool over = v.known && (v.preparing || practice_ask_);  // a panel over the page: the page under it unmeasured
  draw_backdrop(0.22f);
  {
    std::optional<InkLog::Mute> muted;
    if (over) muted.emplace(ink_log());
    draw_header(tr(S::kPractice), (tall_ ? 190 : 170) * u);
    if (!v.known) {
      draw_keys({{cap(Nav::kBack), tr(S::kBack)}});
      return;
    }
    practice_follow_usual();
    const float ty = std::round((tall_ ? 280 : 250) * u);
    draw_tabs({tr(S::kPracticeTabStage), tr(S::kPracticeTabRun), tr(S::kPracticeTabChallenges)}, practice_.tab, ty, 1);
    const float top = tall_ ? std::round(tabs_bottom_ + 40 * u) : std::round(312 * u);
    // Under a panel of its own, or under the page that makes a challenge (draw_under): no keys, no targets of its own.
    const bool was_under = under_;
    under_ = over || was_under;
    if (practice_.tab == 0)
      draw_practice_stage(st, top);
    else if (practice_.tab == 2)
      draw_practice_challenges(st, top);
    else
      draw_practice_run(st, top);
    under_ = was_under;
  }
  if (v.preparing)
    draw_practice_preparing(st);
  else if (practice_ask_)
    draw_practice_told(st);
}

void Ui::draw_practice_stage(const UiState &st, float top) {
  const PracticeView &v = st.practice;
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_), left = edge();
  const std::vector<PracticeRow> rows = practice_rows();
  const int n = static_cast<int>(rows.size());
  practice_row_ = std::clamp(practice_row_, 0, std::max(0, n - 1));
  const int entry = std::clamp(practice_.entry, 0, entries_of(v) - 1);
  const PracticeEntryView *ev = entry < static_cast<int>(v.entries.size()) ? &v.entries[static_cast<size_t>(entry)] : nullptr;
  const float e = ease((t() - 0.05f) / 0.45f);

  // Wide: the rows at the left, the picture of the place chosen beside them, and every place's picture in a strip
  // (each stage's start and its boss side by side, a stage a row). Upright: the rows across the page, the picture and
  // the strip under them.
  const float keys_room = (tall_ ? 150 : 110) * u;
  const float row_h = std::round((tall_ ? 64 : 54) * u), rank_h = std::round((tall_ ? 140 : 128) * u);
  const float pad = std::round(14 * u);
  const float lw = std::round(tall_ ? W - 2 * left : std::min(800 * u, W * 0.42f));
  float panel_h = 2 * pad;
  for (const PracticeRow &r : rows) panel_h += r.id == kPrRank ? rank_h : row_h;
  const float lx = left, ly = top;
  fill_rect(r_, {lx, ly + (1 - e) * 24 * u, lw, panel_h}, rgb(kDeepNavy, 0.86f * e));
  std::optional<InkLog::Region> in_panel;
  in_panel.emplace(ink_log(), "the practice rows", SDL_FRect{lx, ly, lw, panel_h});
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  float y = ly + pad;
  // The band glides to the selected row.
  float band_y = y, band_h = row_h;
  for (int i = 0; i < n; ++i) {
    const float h = rows[static_cast<size_t>(i)].id == kPrRank ? rank_h : row_h;
    if (i == practice_row_) {
      band_y = y;
      band_h = h;
    }
    y += h;
  }
  {
    float &anim = sel_anim_.try_emplace(Page::kPractice, band_y).first->second;
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (band_y - anim) * (1 - std::exp(-dt * 16));
    if (std::abs(anim - band_y) > H) anim = band_y;
    fill_gradient_v(r_, {lx, std::round(anim), lw, band_h}, rgb(kTealLight, 0.92f * e), rgb(kTealDark, 0.92f * e));
    fill_rect(r_, {lx, std::round(anim), 5 * u, band_h}, rgb(kCrimson, e));
  }
  y = ly + pad;
  const float vpx = 28 * u;
  for (int i = 0; i < n; ++i) {
    const PracticeRow &row = rows[static_cast<size_t>(i)];
    const bool on = i == practice_row_;
    const float h = row.id == kPrRank ? rank_h : row_h;
    const float er = ease((t() - 0.03f * static_cast<float>(i)) / 0.4f);
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, er} : rgb(kCream, 0.85f * er);
    const float cy = std::round(y + (row.id == kPrRank ? 32 * u : h / 2));
    if (i) fill_rect(r_, {lx + 30 * u, y, lw - 60 * u, 1}, rgb(kCream, 0.07f));
    const float rx = lx + lw - 40 * u;
    // The value, between chevrons (pushed before the row, so a click on one is not taken as the row's).
    std::string value;
    switch (row.id) {
      case kPrWhere: value = entry_label(entry / 2 + 1, entry % 2 == 1); break;
      case kPrShip:
        value = fmt(tr(v.customs > 0 ? S::kPracticeWeaponN : S::kPracticeCharacterN), std::to_string(practice_.ship + 1));
        break;
      case kPrCustom: value = std::string(1, static_cast<char>('A' + std::clamp(practice_.custom, 0, 25))); break;
      case kPrLives: value = std::to_string(practice_.lives); break;
      case kPrBombs: value = std::to_string(practice_.bombs); break;
      case kPrPower: value = std::to_string(practice_.power); break;
      case kPrOptions: value = std::to_string(practice_.options); break;
      case kPrOptionType: value = fmt(tr(S::kPracticeTypeN), std::to_string(practice_.option_type + 1)); break;
      case kPrMedal: value = std::to_string(practice_.medal); break;
      case kPrShield: value = shield_text(practice_.shield); break;
      case kPrRank: value = ev ? tr(rank_meaning(v, practice_.rank, ev->offer)) : ""; break;
      default: break;
    }
    const float lx2 = lx + 40 * u + (on ? shake : 0);
    if (row.id == kPrStart) {
      // Start: the label large, the place it starts at beside it.
      const float end = type_mid(tr(row.label), lx2, cy, Face::kLarge, 2, Weight::kBold, 31 * u, ink);
      const std::string where = entry_label(entry / 2 + 1, entry % 2 == 1);
      const float room = rx - 30 * u - (end + 30 * u);
      if (room > 60 * u)
        text_mid(text_, elide_end(text_, where, Weight::kRegular, 22 * u, room), end + 30 * u, cy, Weight::kRegular,
                 22 * u, on ? SDL_FColor{1, 1, 1, 0.8f * er} : rgb(kCream, 0.6f * er));
      chevron(r_, rx + 6 * u, cy, 11 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, (on ? 1.0f : 0.5f) * er));
      hits_.push_back({{lx, y, lw, h}, 11, i});
      y += h;
      continue;
    }
    const float label_end =
        type_mid(tr(row.label), lx2, cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, 31 * u, ink);
    if (row.id == kPrRank) {
      // The meaning at the right of the label line, the gauge under it across the row.
      const float room = rx + 6 * u - (label_end + 30 * u);
      const std::string said = elide_end(text_, value, Weight::kBold, 22 * u, room);
      const float sw = text_.width(said, Weight::kBold, 22 * u);
      text_mid(text_, said, rx + 6 * u - sw, cy, Weight::kBold, 22 * u, on ? SDL_FColor{1, 1, 1, er} : rgb(kGold, er));
      const SDL_FRect g{lx + 40 * u, std::round(y + 56 * u), lw - 80 * u, std::round(26 * u)};
      chevron(r_, g.x - 14 * u, g.y + g.h / 2, 8 * u, std::max(2.0f, 2.5f * u), -1, rgb(kGold, (on ? 1.0f : 0.3f) * er));
      chevron(r_, g.x + g.w + 14 * u, g.y + g.h / 2, 8 * u, std::max(2.0f, 2.5f * u), +1, rgb(kGold, (on ? 1.0f : 0.3f) * er));
      hits_.push_back({{g.x - 40 * u, g.y - 10 * u, 34 * u, g.h + 20 * u}, 2, i});
      hits_.push_back({{g.x + g.w + 6 * u, g.y - 10 * u, 34 * u, g.h + 20 * u}, 3, i});
      if (ev) draw_rank_gauge(v, g, practice_.rank, ev->offer, er);
      hits_.push_back({{lx, y, lw, h}, 11, i});
      y += h;
      continue;
    }
    const float vw = type_width(value, Face::kLarge, 2, Weight::kBold, vpx);
    const float arrows = on ? 1.0f : 0.35f;
    chevron(r_, rx - vw - 34 * u, cy, 9 * u, std::max(2.0f, 3 * u), -1, rgb(kGold, arrows * er));
    type_mid(value, rx - vw - 16 * u, cy, Face::kLarge, 2, Weight::kBold, vpx, ink);
    chevron(r_, rx + 6 * u, cy, 9 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, arrows * er));
    hits_.push_back({{rx - vw - 60 * u, y, 40 * u, h}, 2, i});
    hits_.push_back({{rx - 10 * u, y, 40 * u, h}, 3, i});
    // Changed from the usual one there: a small gold dot before the value.
    if (practice_.set && ev && row.id != kPrWhere && row.id != kPrShip && row.id != kPrCustom && row.id != kPrOptionType) {
      const int usual = row.id == kPrLives ? ev->lives : row.id == kPrBombs ? ev->bombs : row.id == kPrPower ? ev->power
                        : row.id == kPrOptions ? ev->options : row.id == kPrMedal ? ev->medal : ev->shield;
      const int now = row.id == kPrLives ? practice_.lives : row.id == kPrBombs ? practice_.bombs
                      : row.id == kPrPower ? practice_.power : row.id == kPrOptions ? practice_.options
                      : row.id == kPrMedal ? practice_.medal : practice_.shield;
      if (usual != now) fill_circle(r_, rx - vw - 58 * u, cy, 4 * u, rgb(kGold, er));
    }
    hits_.push_back({{lx, y, lw, h}, 11, i});
    y += h;
  }
  in_panel.reset();

  // Under the rows: the selected row's note, and where the rank's marks come from.
  {
    float ny = ly + panel_h + 34 * u;
    const float nw = lw - 20 * u;
    std::vector<std::string> lines;
    const PracticeRow *row = practice_row_ < n ? &rows[static_cast<size_t>(practice_row_)] : nullptr;
    std::string note;
    if (row && row->id == kPrRank && ev) {
      note = ev->offer.from_replays ? fmt(tr(S::kPracticeRankFrom), std::to_string(ev->offer.replays))
                                    : tr(S::kPracticeRankNoReplays);
      if (v.ranks_reading) note += "  " + std::string(tr(S::kPracticeRankReading)) + "…";
    } else if (row && row->id == kPrWhere && ev && ev->boss) {
      note = tr(row->note) + std::string(" ") + tr(S::kPracticeBossWait);
    } else if (row) {
      note = tr(row->note);
    }
    if (!v.problem.empty()) note = fmt(tr(S::kPracticeFailed), v.problem);
    // Upright the picture follows a line below; wide, the notes have the room down to the keys.
    const float last = tall_ ? ly + panel_h + 70 * u : H - keys_room - 10 * u;
    for (const std::string &l : text_.wrap(note, Weight::kRegular, 22 * u, nw)) {
      if (ny > last) break;
      text_mid(text_, l, lx + 10 * u, ny, Weight::kRegular, 22 * u,
               v.problem.empty() ? rgb(kCream, 0.74f * e) : rgb(kPaleRose, e));
      ny += 32 * u;
    }
  }

  // The picture of the place chosen, at a whole-number scale, a band across its foot naming it; and the strip.
  const float ex = ease((t() - 0.1f) / 0.5f);
  float px, py, avail_w, avail_h;
  if (tall_) {
    px = left;
    py = std::round(ly + panel_h + 90 * u);
    avail_h = H - keys_room - py;
    avail_w = W - 2 * left;
  } else {
    px = std::round(lx + lw + 64 * u);
    py = top;
    avail_h = H - keys_room - py;
    avail_w = W - px - 80 * u;
  }
  const int pairs = std::max(1, v.stages);
  // The strip: two columns (the start, the boss), a stage a row, as tall as the picture.
  int k = std::max(1, static_cast<int>(std::floor(std::min(avail_h, (avail_w - 200 * u) * 320.0f / 240.0f) / 320.0f)));
  float pic_w = static_cast<float>(240 * k), pic_h = static_cast<float>(320 * k);
  if (pic_h > avail_h) {  // a small window: as large as it allows, smoothed
    pic_h = std::max(80 * u, avail_h);
    pic_w = std::round(pic_h * 240.0f / 320.0f);
  }
  const bool smooth = pic_w != static_cast<float>(240 * k);
  if (avail_h > 120 * u && avail_w > 200 * u) {
    const float yy = py + (1 - ex) * 30 * u;
    draw_picture(ev ? ev->picture : nullptr, px, yy, pic_w, ex, smooth);
    if (!ev || !ev->picture) {
      // Not made yet: the game's emblem, and a turning mark with what is under way.
      int ew = 0, eh = 0;
      if (art_.get("emblem", &ew, &eh))
        draw_piece("emblem", px + pic_w / 2, yy + pic_h * 0.32f, 2, 0.45f * ex, false);
      const std::string s = tr(ev && ev->picture_failed ? S::kPracticePictureFailed : S::kPracticePictureMaking);
      const float sw = text_.width(s, Weight::kRegular, 20 * u);
      text_mid(text_, s, px + (pic_w - sw) / 2, yy + pic_h * 0.62f, Weight::kRegular, 20 * u, rgb(kCream, 0.7f * ex));
      if (!(ev && ev->picture_failed)) {
        const float a0 = now_ * 4.0f;
        stroke_arc(r_, px + pic_w / 2, yy + pic_h * 0.62f + 50 * u, 16 * u, 3 * u, a0, a0 + 4.2f, rgb(kGold, 0.9f * ex));
      }
    }
    // The band naming it, over the picture's foot.
    const std::string name = entry_label(entry / 2 + 1, entry % 2 == 1);
    const float bh = std::round(56 * u);
    fill_gradient_v(r_, {px, yy + pic_h - bh, pic_w, bh}, rgb(kTealLight, 0.9f * ex), rgb(kTealDark, 0.9f * ex));
    fill_rect(r_, {px, yy + pic_h - bh, 5 * u, bh}, rgb(kCrimson, ex));
    {
      const InkLog::Region in_band(ink_log(), "the picture's band", SDL_FRect{px, yy + pic_h - bh, pic_w, bh});
      const int kk = fit_scale({name}, Face::kLarge, 2, pic_w - 50 * u);
      type_mid(name, px + 26 * u, yy + pic_h - bh / 2, Face::kLarge, kk, Weight::kBold, 28 * u, SDL_FColor{1, 1, 1, ex});
    }
    // The strip.
    const float sx = std::round(px + pic_w + 36 * u), sw_room = (tall_ ? W - left : W - 60 * u) - sx;
    const float cell_h = std::floor((pic_h + 8 * u) / static_cast<float>(pairs)) - 8 * u;
    float cell_w = std::round(cell_h * 240.0f / 320.0f);
    if (2 * cell_w + 10 * u > sw_room) cell_w = std::floor((sw_room - 10 * u) / 2);
    const float ch = std::round(cell_w * 320.0f / 240.0f);
    if (cell_w >= 24 * u) {
      for (int i = 0; i < static_cast<int>(v.entries.size()); ++i) {
        const PracticeEntryView &pe = v.entries[static_cast<size_t>(i)];
        const float cx = sx + static_cast<float>(i % 2) * (cell_w + 10 * u);
        const float cyy = yy + static_cast<float>(i / 2) * (ch + 8 * u);
        const bool chosen = i == entry;
        const float ea = ease((t() - 0.15f - 0.02f * static_cast<float>(i)) / 0.4f);
        fill_rect(r_, {cx, cyy, cell_w, ch}, rgb(kPlate, 0.9f * ea));
        if (pe.picture) {
          SDL_SetTextureScaleMode(pe.picture, SDL_SCALEMODE_LINEAR);
          SDL_SetTextureAlphaModFloat(pe.picture, (chosen ? 1.0f : 0.62f) * ea);
          const SDL_FRect dst{cx, cyy, cell_w, ch};
          SDL_RenderTexture(r_, pe.picture, nullptr, &dst);
          SDL_SetTextureAlphaModFloat(pe.picture, 1);
          SDL_SetTextureScaleMode(pe.picture, SDL_SCALEMODE_NEAREST);
        }
        if (chosen) stroke_rect(r_, {cx - 3 * u, cyy - 3 * u, cell_w + 6 * u, ch + 6 * u}, std::max(2.0f, 3 * u), rgb(kGold, ea));
        // The stage's number on its start, a small crown-like mark (B) on its boss.
        const std::string tag = pe.boss ? "B" : std::to_string(pe.stage);
        fill_rect(r_, {cx, cyy, std::round(26 * u), std::round(24 * u)}, rgb(kDeepNavy, 0.85f * ea));
        type_mid(tag, cx + 6 * u, cyy + 12 * u, Face::kSmall, 2, Weight::kBold, 16 * u,
                 chosen ? rgb(kGold, ea) : rgb(kCream, 0.8f * ea));
        hits_.push_back({{cx, cyy, cell_w, ch}, 15, i});
      }
    }
  }
  draw_keys({{cap(Nav::kConfirm), tr(S::kPracticeStart)},
             {cap(Nav::kLeft), tr(S::kChange)},
             {cap(Nav::kAlt), tr(S::kPracticeUsualKey)},
             {cap(Nav::kAdd), tr(S::kChallengeMake)},
             {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_practice_run(const UiState &st, float top) {
  const PracticeView &v = st.practice;
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_), left = edge();
  const float e = ease((t() - 0.05f) / 0.45f);
  const int nr = static_cast<int>(v.replays.size());
  if (nr == 0) {
    // Nothing to take over yet: what will be here, and how it gets here.
    const float pw = std::min(1400 * u, W - 2 * left), py = top + 20 * u, ph = std::round(340 * u);
    fill_rect(r_, {left, py + (1 - e) * 30 * u, pw, ph}, rgb(kDeepNavy, 0.86f * e));
    fill_rect(r_, {left, py + (1 - e) * 30 * u, 6 * u, ph}, rgb(kCrimson, e));
    {
      const InkLog::Region in_panel(ink_log(), "the empty run panel", SDL_FRect{left, py, pw, ph});
      type_base(tr(S::kPracticeRunEmptyTitle), left + 60 * u, py + 110 * u, Face::kLarge, 3, Weight::kDisplay, 50 * u,
                rgb(kCream, e));
      float y = py + 180 * u;
      for (const std::string &l : text_.wrap(tr(S::kPracticeRunEmptyBody), Weight::kRegular, 26 * u, pw - 120 * u)) {
        text_.draw(l, left + 60 * u, y, Weight::kRegular, 26 * u, rgb(kCream, 0.8f * e));
        y += 40 * u;
      }
    }
    draw_keys({{cap(Nav::kBack), tr(S::kBack)}});
    return;
  }
  practice_replay_ = std::clamp(practice_replay_, 0, nr - 1);
  const bool moments = practice_level_ == 1;
  const int nm = static_cast<int>(v.moments.size());
  if (moments) practice_moment_ = std::clamp(practice_moment_, 0, std::max(0, nm - 1));
  const float keys_room = (tall_ ? 170 : 120) * u;
  const float lx = left, ly = top;
  const float lw = std::round(tall_ ? W - 2 * left : std::min(760 * u, W * 0.40f));
  const float row_h = std::round((moments ? 60 : 80) * u), pad = std::round(14 * u);
  const float head_h = std::round(56 * u);
  const float pm = std::round(28 * u);
  const int count = moments ? nm : nr;
  // Upright, the picture under the list takes the room the list leaves (the list's first six rows kept), as large as
  // the panel's width allows beside the words.
  float tall_pic_w = 0, tall_panel = 0;
  if (tall_) {
    const float list_h = head_h + static_cast<float>(std::clamp(count, 1, 6)) * row_h + 2 * pad;
    const float room = H - keys_room - (ly + list_h + 40 * u) - 10 * u - 2 * pm;
    tall_pic_w = std::round(std::min(std::max(320 * u, room) * 240.0f / 320.0f, lw * 0.56f));
    tall_panel = std::round(tall_pic_w * 320.0f / 240.0f) + 2 * pm + 40 * u;
  }
  const int visible = std::max(1, static_cast<int>((H - keys_room - tall_panel - ly - head_h - 2 * pad) / row_h));
  const int sel = moments ? practice_moment_ : practice_replay_;
  float &scroll = moments ? practice_moment_scroll_ : practice_replay_scroll_;
  {
    const float want = std::clamp(static_cast<float>(sel) - static_cast<float>(visible) / 2 + 0.5f, 0.0f,
                                  static_cast<float>(std::max(0, count - visible)));
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    scroll += (std::round(want) - scroll) * (1 - std::exp(-dt * 14));
  }
  const float lh = head_h + static_cast<float>(std::max(1, std::min(count, visible))) * row_h + 2 * pad;
  fill_rect(r_, {lx, ly, lw, lh}, rgb(kDeepNavy, 0.86f * e));
  std::optional<InkLog::Region> in_list;
  in_list.emplace(ink_log(), "the practice list", SDL_FRect{lx, ly, lw, lh});
  // The list's head: which replay's moments, and how far they are known.
  {
    const float hy = ly + pad + head_h / 2;
    if (moments && v.replay_open >= 0 && v.replay_open < nr) {
      const PracticeReplayView &r = v.replays[static_cast<size_t>(v.replay_open)];
      chevron(r_, lx + 36 * u, hy, 9 * u, std::max(2.0f, 3 * u), -1, rgb(kGold, e));
      const float xe = text_mid(text_, r.date + "  " + r.clock, lx + 56 * u, hy, Weight::kBold, 22 * u, rgb(kCream, e));
      std::string s = tr(S::kPracticeMoments);
      if (!v.moments_complete) {
        char pc[16];
        std::snprintf(pc, sizeof pc, " %d%%", static_cast<int>(v.reached * 100));
        s = std::string(tr(S::kPracticeMomentsReading)) + pc;
      }
      const float room = lx + lw - 30 * u - (xe + 30 * u);
      const std::string shown = elide_end(text_, s, Weight::kRegular, 19 * u, room);
      text_mid(text_, shown, lx + lw - 30 * u - text_.width(shown, Weight::kRegular, 19 * u), hy, Weight::kRegular,
               19 * u, rgb(kGold, 0.9f * e));
      if (!v.moments_complete) {
        fill_rect(r_, {lx + 30 * u, ly + pad + head_h - 6 * u, lw - 60 * u, std::round(3 * u)}, rgb(kCream, 0.12f * e));
        fill_rect(r_, {lx + 30 * u, ly + pad + head_h - 6 * u, std::round((lw - 60 * u) * std::clamp(v.reached, 0.0f, 1.0f)),
                       std::round(3 * u)},
                  rgb(kGold, 0.9f * e));
      }
    } else {
      type_mid(tr(S::kReplays), lx + 36 * u, hy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f * e));
    }
  }
  const float list_y = ly + pad + head_h;
  const SDL_Rect clip{static_cast<int>(lx), static_cast<int>(list_y), static_cast<int>(lw),
                      static_cast<int>(lh - head_h - 2 * pad)};
  SDL_SetRenderClipRect(r_, &clip);
  if (count > 0) {
    float &anim = sel_anim_.try_emplace(Page::kPractice, static_cast<float>(sel)).first->second;
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
    if (std::abs(anim - static_cast<float>(sel)) > static_cast<float>(count)) anim = static_cast<float>(sel);
    const float by = std::round(list_y + (anim - scroll) * row_h);
    fill_gradient_v(r_, {lx, by, lw, row_h}, rgb(kTealLight, 0.92f * e), rgb(kTealDark, 0.92f * e));
    fill_rect(r_, {lx, by, 5 * u, row_h}, rgb(kCrimson, e));
  }
  const int first = std::max(0, static_cast<int>(std::floor(scroll)));
  for (int i = first; i < count && i <= first + visible; ++i) {
    const bool on = i == sel;
    const float ry = std::round(list_y + (static_cast<float>(i) - scroll) * row_h);
    const float er = ease((t() - 0.03f * static_cast<float>(i - first)) / 0.4f);
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, er} : rgb(kCream, 0.9f * er);
    const SDL_FColor dim = on ? SDL_FColor{1, 1, 1, 0.78f * er} : rgb(kCream, 0.6f * er);
    if (i > first) fill_rect(r_, {lx + 30 * u, ry, lw - 60 * u, 1}, rgb(kCream, 0.07f));
    if (moments) {
      const PracticeMomentView &m = v.moments[static_cast<size_t>(i)];
      // The time in the game's letters, then what happened; a mark of its kind before it.
      const SDL_FColor mark = m.kind == MomentKind::kBoss ? rgb(kCrimson, er)
                              : m.kind == MomentKind::kLifeLost ? rgb(kPaleRose, er)
                              : m.kind == MomentKind::kStage || m.kind == MomentKind::kCredit ? rgb(kGold, er)
                                                                                                : rgb(kViolet, er);
      const float cy = ry + row_h / 2;
      if (m.kind == MomentKind::kStage || m.kind == MomentKind::kCredit)
        fill_rect(r_, {lx + 36 * u, cy - 7 * u, 14 * u, 14 * u}, mark);
      else if (m.kind == MomentKind::kBoss)
        for (int k = 0; k < static_cast<int>(9 * u); ++k)
          fill_rect(r_, {lx + 43 * u - static_cast<float>(k), cy - 8 * u + 2 * static_cast<float>(k) * 0.9f,
                         2 * static_cast<float>(k) + 1, 2}, mark);
      else
        fill_circle(r_, lx + 43 * u, cy, 6 * u, mark);
      const float tw = type_width("00:00", Face::kSmall, 2, Weight::kBold, 22 * u);
      type_mid(m.time, lx + 70 * u, cy, Face::kSmall, 2, Weight::kBold, 22 * u, on ? SDL_FColor{1, 1, 1, er} : rgb(kGold, 0.9f * er));
      const float room = lx + lw - 30 * u - (lx + 70 * u + tw + 30 * u);
      text_mid(text_, elide_end(text_, m.label, on ? Weight::kBold : Weight::kRegular, 24 * u, room),
               lx + 70 * u + tw + 30 * u, cy, on ? Weight::kBold : Weight::kRegular, 24 * u, ink);
      if (ry + row_h > list_y && ry < ly + lh - pad) hits_.push_back({{lx, std::max(ry, list_y), lw, row_h}, 13, i});
      continue;
    }
    const PracticeReplayView &r = v.replays[static_cast<size_t>(i)];
    const float x = lx + 40 * u;
    float xe = text_mid(text_, r.date, x, ry + 29 * u, Weight::kBold, 25 * u, ink);
    text_mid(text_, r.clock, xe + 14 * u, ry + 29 * u, Weight::kBold, 25 * u, on ? SDL_FColor{1, 1, 1, er} : rgb(kGold, 0.9f * er));
    std::string sub = r.stage;
    if (r.score >= 0) sub += (sub.empty() ? "" : "   ") + shown_score(r.score);
    xe = text_mid(text_, sub, x, ry + 58 * u, Weight::kRegular, 19 * u, dim);
    if (r.casual) {
      fill_circle(r_, xe + 22 * u, ry + 57 * u, 5 * u, rgb(kCrimson, er));
      text_mid(text_, tr(S::kBadgeCasual), xe + 34 * u, ry + 58 * u, Weight::kRegular, 19 * u, dim);
    }
    const float w = type_width(r.length, Face::kSmall, 3, Weight::kBold, 28 * u);
    type_mid(r.length, lx + lw - 40 * u - w, ry + row_h / 2, Face::kSmall, 3, Weight::kBold, 28 * u, ink);
    if (ry + row_h > list_y && ry < ly + lh - pad) hits_.push_back({{lx, std::max(ry, list_y), lw, row_h}, 12, i});
  }
  if (moments && nm == 0) {
    const std::string s = v.run_problem.empty() ? std::string(tr(S::kPracticeMomentsReading)) + "…"
                                                : fmt(tr(S::kReplayReadFailed), v.run_problem);
    text_mid(text_, elide_end(text_, s, Weight::kRegular, 22 * u, lw - 80 * u), lx + 40 * u, list_y + row_h / 2,
             Weight::kRegular, 22 * u, rgb(kCream, 0.7f * e));
  }
  SDL_SetRenderClipRect(r_, nullptr);
  in_list.reset();

  // Beside it (under it, upright): the picture, the replay's last or the moment as the board shows it there.
  const float ex = ease((t() - 0.1f) / 0.5f);
  const float px = tall_ ? lx + pm : std::round(lx + lw + 80 * u);
  const float py = tall_ ? std::round(ly + lh + 40 * u + pm) : top + pm;
  const float avail_h = H - keys_room - py - 10 * u;
  const int k = std::max(1, static_cast<int>(std::floor((tall_ ? tall_pic_w * 320.0f / 240.0f : avail_h) / 320.0f)));
  float pic_w = tall_ ? tall_pic_w : static_cast<float>(240 * k);
  // Wide, short of room for twice the board's size: as large as the room allows, smoothed.
  if (!tall_ && k == 1 && avail_h >= 480 * u) pic_w = std::round(avail_h * 240.0f / 320.0f);
  if (!tall_ && W - px - pic_w - 120 * u < 300 * u) pic_w = std::round(std::max(120 * u, W - px - 420 * u));
  const float pic_h = std::round(pic_w * 320.0f / 240.0f);
  const SDL_FRect panel{px - pm, py - pm + (1 - ex) * 30 * u, tall_ ? lw : W - (px - pm) - std::round(100 * u), pic_h + 2 * pm};
  fill_rect(r_, panel, rgb(kDeepNavy, 0.88f * ex));
  fill_rect(r_, {panel.x, panel.y, panel.w, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.6f * ex));
  std::optional<InkLog::Region> in_detail;
  in_detail.emplace(ink_log(), "the practice picture's panel", panel);
  const PracticeMomentView *m = moments && nm > 0 ? &v.moments[static_cast<size_t>(practice_moment_)] : nullptr;
  const bool shows_moment = m && v.moment_picture && v.moment_picture_for == m->frame;
  SDL_Texture *pic = moments ? (shows_moment ? v.moment_picture : nullptr) : v.replay_picture;
  draw_picture(pic, px, py + (1 - ex) * 30 * u, pic_w, ex, pic_w != static_cast<float>(240 * k));
  if (!pic && moments && m) {
    const float a0 = now_ * 4.0f;
    stroke_arc(r_, px + pic_w / 2, py + pic_h / 2, 18 * u, 3 * u, a0, a0 + 4.2f, rgb(kGold, 0.9f * ex));
  }
  const float ix = std::round(px + pic_w + 56 * u), iw = tall_ ? panel.x + panel.w - pm - ix : W - ix - 110 * u;
  if (iw > 160 * u) {
    float y = py + 18 * u;
    if (m) {
      type_mid(tr(S::kPracticeTakeOver), ix, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, 0.95f * ex));
      int ks = 3;
      while (ks > 1 && type_width(m->label, Face::kLarge, ks, Weight::kBold, 30 * u) > iw) --ks;
      type_mid(m->label, ix, y + 46 * u, Face::kLarge, ks, Weight::kBold, 30 * u, rgb(kCream, ex));
      type_mid(m->time, ix, y + 96 * u, Face::kSmall, 3, Weight::kBold, 28 * u, rgb(kCream, 0.8f * ex));
      y += 150 * u;
      const bool reached = v.reached >= 1.0f || v.moments_complete ||
                           (v.moment_picture && v.moment_picture_for == m->frame);
      const std::string note = tr(reached ? S::kPracticeTakeOverNote : S::kPracticeNotReached);
      for (const std::string &l : text_.wrap(note, Weight::kRegular, 21 * u, iw)) {
        text_mid(text_, l, ix, y, Weight::kRegular, 21 * u, rgb(kCream, 0.74f * ex));
        y += 31 * u;
      }
    } else if (!moments) {
      const PracticeReplayView &r = v.replays[static_cast<size_t>(practice_replay_)];
      type_mid(tr(S::kReplayRecorded), ix, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, 0.95f * ex));
      text_mid(text_, r.date, ix, y + 38 * u, Weight::kBold, 26 * u, rgb(kCream, ex));
      text_mid(text_, r.clock, ix, y + 72 * u, Weight::kBold, 26 * u, rgb(kCream, 0.8f * ex));
      y += 130 * u;
      type_mid(tr(S::kReplayLength), ix, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, 0.95f * ex));
      type_mid(r.length, ix, y + 40 * u, Face::kSmall, 3, Weight::kBold, 28 * u, rgb(kCream, ex));
      y += 110 * u;
      if (!r.stage.empty()) {
        type_mid(tr(S::kReplayStage), ix, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, 0.95f * ex));
        int ks = 3;
        while (ks > 1 && type_width(r.stage, Face::kSmall, ks, Weight::kBold, 28 * u) > iw) --ks;
        type_mid(r.stage, ix, y + 40 * u, Face::kSmall, ks, Weight::kBold, 28 * u, rgb(kCream, ex));
      }
    }
  }
  in_detail.reset();
  if (moments)
    draw_keys({{cap(Nav::kConfirm), tr(S::kPracticeTakeOver)}, {cap(Nav::kBack), tr(S::kBack)}});
  else
    draw_keys({{cap(Nav::kConfirm), tr(S::kPracticeMoments)}, {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_practice_told(const UiState &) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  hits_.clear();  // the page under the question takes no clicks
  fill_rect(r_, {0, 0, W, H}, rgb(kShade, 0.62f));
  const float e = ease((now_ - practice_ask_t0_) / 0.35f);
  const float cw = std::round(std::min(980 * u, W - 2 * edge())), x = std::round((W - cw) / 2);
  const std::vector<std::string> body = text_.wrap(tr(S::kPracticeToldBody), Weight::kRegular, 25 * u, cw - 120 * u);
  const float row_h = row_for(Face::kLarge, 2, 66 * u);
  const float ch = std::round(150 * u + static_cast<float>(body.size()) * 38 * u + 40 * u + 2 * row_h + 30 * u);
  const float y = std::round((H - ch) / 2 + (1 - e) * 30 * u);
  fill_rect(r_, {x, y, cw, ch}, rgb(kDeepNavy, 0.96f * e));
  fill_rect(r_, {x, y, 6 * u, ch}, rgb(kCrimson, e));
  std::optional<InkLog::Region> in_box;  // the box's words, not the keys under it
  in_box.emplace(ink_log(), "the practice dialog", SDL_FRect{x, y, cw, ch});
  // The Casual mark as play shows it, then the title.
  fill_circle(r_, x + 66 * u, y + 76 * u, 8 * u, rgb(kCrimson, e));
  type_base(tr(S::kPracticeToldTitle), x + 92 * u, y + 94 * u, Face::kLarge, 3, Weight::kDisplay, 46 * u, rgb(kCream, e));
  float by = y + 160 * u;
  for (const std::string &l : body) {
    text_mid(text_, l, x + 60 * u, by, Weight::kRegular, 25 * u, rgb(kCream, 0.85f * e));
    by += 38 * u;
  }
  const float ly = by + 20 * u;
  const S labels[2] = {S::kPracticeToldStart, S::kBack};
  fill_gradient_v(r_, {x + 6 * u, std::round(ly + static_cast<float>(practice_ask_sel_) * row_h), cw - 6 * u, row_h},
                  rgb(kTealLight, 0.95f * e), rgb(kTealDark, 0.95f * e));
  for (int i = 0; i < 2; ++i) {
    const bool on = i == practice_ask_sel_;
    const float cy = std::round(ly + static_cast<float>(i) * row_h + row_h / 2);
    type_mid(tr(labels[i]), x + 60 * u + (on ? 10 * u : 0), cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular,
             32 * u, on ? SDL_FColor{1, 1, 1, e} : rgb(kCream, 0.75f * e));
    hits_.push_back({{x, ly + static_cast<float>(i) * row_h, cw, row_h}, 14, i});
  }
  in_box.reset();
  draw_keys({{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kBack)}});
}

void Ui::draw_practice_preparing(const UiState &st) {
  const PracticeView &v = st.practice;
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  hits_.clear();
  fill_rect(r_, {0, 0, W, H}, rgb(kShade, 0.55f));
  const float cw = std::round(std::min(900 * u, W - 2 * edge())), ch = std::round(300 * u);
  const float x = std::round((W - cw) / 2), y = std::round((H - ch) / 2);
  fill_rect(r_, {x, y, cw, ch}, rgb(kDeepNavy, 0.96f));
  fill_rect(r_, {x, y, 6 * u, ch}, rgb(kGold, 1));
  std::optional<InkLog::Region> in_box;  // the panel's words, not the keys under it
  in_box.emplace(ink_log(), "the practice start's panel", SDL_FRect{x, y, cw, ch});
  type_base(tr(S::kPracticePreparing), x + 60 * u, y + 90 * u, Face::kLarge, 3, Weight::kDisplay, 46 * u, rgb(kCream));
  const std::string what = v.preparing_what;
  float ly = y + 150 * u;
  for (const std::string &l : text_.wrap(what, Weight::kRegular, 25 * u, cw - 220 * u)) {
    text_mid(text_, l, x + 60 * u, ly, Weight::kRegular, 25 * u, rgb(kCream, 0.85f));
    ly += 36 * u;
  }
  char secs[32];
  std::snprintf(secs, sizeof secs, "%d s", static_cast<int>(v.preparing_seconds));
  text_mid(text_, secs, x + 60 * u, y + ch - 50 * u, Weight::kBold, 22 * u, rgb(kGold, 0.9f));
  // A turning mark at the right: it is working.
  const float a0 = now_ * 4.0f;
  stroke_arc(r_, x + cw - 100 * u, y + ch / 2, 34 * u, 5 * u, a0, a0 + 4.4f, rgb(kGold, 0.95f));
  stroke_arc(r_, x + cw - 100 * u, y + ch / 2, 22 * u, 3 * u, -a0 * 0.7f, -a0 * 0.7f + 2.6f, rgb(kCream, 0.5f));
  in_box.reset();
  draw_keys({{cap(Nav::kBack), tr(S::kCancel)}});
}

}  // namespace rg
