// What the menus' files (ui*.cpp) share: the entries' ids and kinds, the settings' names, a page's row (Ui::Item)
// and the Controls page's (Ui::CtlRow), and the small drawing helpers. Only those files include it.
#pragma once
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "ui.h"
#include "utf8.h"

namespace rg {

namespace ui_parts {

// What the pad's letter wheel turns through for a name: printable ASCII, letters first (the replay board's name, a
// challenge's name and line).
inline const std::string kWheelLetters =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_.!?#$%&'()*+,/:;<=>@[\\]^`{|}~\"";

enum Id {
  kIdPlay, kIdPractice, kIdReplays, kIdSettings, kIdControls, kIdRecords, kIdMuseum, kIdGames, kIdQuit,
  kIdResume, kIdSave, kIdLoad, kIdRestart, kIdQuitToMenu, kIdRestartReplay, kIdStopReplay, kIdWatchAgain,
  kIdBackToReplays, kIdRankOfReplay, kIdPracticeAgain, kIdPracticeChange, kIdTakeOverHere,
  kIdChallengeAgain, kIdChallengeProof, kIdChallengeBack,
  kIdRotation, kIdWindow, kIdScaling, kIdSmoothing, kIdFilter, kIdStrength, kIdBrightness, kIdVsync, kIdSide,
  kIdShotKey, kIdScreen,
  kIdVolume, kIdGameVolume, kIdLatency, kIdUiSounds,
  kIdRebind, kIdFreePlay, kIdHoldStart, kIdSwapPads, kIdResetAll, kIdResetPage,
  kIdOperator, kIdResetScores,
  kIdLanguage, kIdDataFolder, kIdGuide, kIdAbout, kIdCheckUpdates, kIdCheckNow,
  kIdGdCheck, kIdGdChange, kIdGdChoose, kIdGdFolder, kIdGdImport, kIdGdExport, kIdGdForget, kIdAskYes, kIdAskNo,
  kIdUpdOpen, kIdUpdLater, kIdUpdSkip,
  kIdGadgetLayout, kIdGadgetSpeed, kIdGadgetSpeedSide, kIdGadgetInputs, kIdGadgetInputsSide, kIdGadgetRank,
  kIdGadgetPower, kIdGadgetMedal, kIdGadgetLives, kIdGadgetItems, kIdGadgetBombs, kIdGadgetShield, kIdGadgetBoss,
  kIdGadgetPace, kIdCpuTiming, kIdRunAhead, kIdGadgetScreen, kIdEnemyBullets, kIdGhost,
  // Clips (app_clips.cpp): their length and size on the Game page; the pause menu's folder of screenshots and clips; a
  // replay's marks (one entry: start, end, then save) and their clearing.
  kIdClipLength, kIdClipSize, kIdMedia, kIdClipMark, kIdClipClear,
  // The title menu's Shared runs (ui_board.cpp).
  kIdBoard,
};
const S kClipSizeNames[3] = {S::kClipSizeBest, S::kClipSizeMid, S::kClipSizeShare};

enum class K { kAction, kLink, kChoice, kSlider, kToggle, kLocked, kKey };

const S kTabs[6] = {S::kTabDisplay, S::kTabSound, S::kTabControls, S::kTabGame, S::kTabSystem, S::kTabGadgets};
const S kGadgetLayoutNames[3] = {S::kOff, S::kGadgetCompact, S::kGadgetFull};
const S kGadgetPlaceNames[3] = {S::kOff, S::kSideLeft, S::kSideRight};
const S kRotNames[4] = {S::kRot0, S::kRot90, S::kRot180, S::kRot270};
const S kScalingNames[3] = {S::kScaleFit, S::kScaleInteger, S::kScaleStretch};
const S kFilterNames[3] = {S::kFilterOff, S::kFilterScanlines, S::kFilterCrt};
const S kWindowNames[3] = {S::kWindowed, S::kBorderless, S::kExclusive};
const S kPanelNames[3] = {S::kPanelsOff, S::kPanelsPlain, S::kPanelsArt};
const S kBulletNames[3] = {S::kOff, S::kBulletsOutline, S::kBulletsColour};

// One of three, a step on and round.
template <typename E>
E step3(E e, int dir) {
  return static_cast<E>(((static_cast<int>(e) + dir) % 3 + 3) % 3);
}

// Seconds after which every page's entrance has settled: a page shown again under a closed dialog starts there.
constexpr float kSettled = 5.0f;

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float ease(float t) { return ease_out_cubic(t); }
inline float ease_io(float t) {
  t = clamp01(t);
  return t * t * (3 - 2 * t);
}

inline std::string fmt(const char *pattern, const std::string &arg) {
  std::string out = pattern;
  const size_t at = out.find("%s");
  if (at != std::string::npos) out.replace(at, 2, arg);
  return out;
}

inline bool inside(const SDL_FRect &r, float x, float y) {
  return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

// `s` shortened at its end with an ellipsis to fit `max_w`.
inline std::string elide_end(const Text &text, const std::string &s, Weight w, float px, float max_w) {
  if (text.width(s, w, px) <= max_w) return s;
  std::vector<size_t> starts;
  for (size_t i = 0; i < s.size();) {
    starts.push_back(i);
    next_code_point(s, i);
  }
  auto head = [&](size_t k) { return (k < starts.size() ? s.substr(0, starts[k]) : s) + "…"; };
  size_t lo = 0, hi = starts.size();  // code points kept
  while (lo < hi) {
    const size_t mid = (lo + hi + 1) / 2;
    if (text.width(head(mid), w, px) <= max_w)
      lo = mid;
    else
      hi = mid - 1;
  }
  return head(lo);
}

// `s` shortened in the middle (a path keeps its drive and its last folder).
inline std::string elide_mid(const Text &text, const std::string &s, Weight w, float px, float max_w) {
  if (text.width(s, w, px) <= max_w) return s;
  std::vector<size_t> starts;
  for (size_t i = 0; i < s.size();) {
    starts.push_back(i);
    next_code_point(s, i);
  }
  const size_t n = starts.size();
  auto cut = [&](size_t keep) {
    const size_t head = keep / 2, tail = keep - head;
    return s.substr(0, starts[head]) + "…" + s.substr(starts[n - tail]);
  };
  size_t lo = 0, hi = n - 1;
  while (lo < hi) {
    const size_t mid = (lo + hi + 1) / 2;
    if (text.width(cut(mid), w, px) <= max_w)
      lo = mid;
    else
      hi = mid - 1;
  }
  return cut(lo);
}

// Text with its middle (between ascent and descent) at `cy`.
inline float text_mid(Text &t, const std::string &s, float x, float cy, Weight w, float px, SDL_FColor c,
                      float tr = 0) {
  const float base = cy + (t.ascent(w, px) - t.descent(w, px)) / 2;
  return t.draw(s, x, base, w, px, c, tr);
}

inline void padlock(SDL_Renderer *r, float x, float cy, float u, SDL_FColor c) {
  const float bw = 13 * u, bh = 10 * u;
  stroke_arc(r, x + bw / 2, cy - 1 * u, 4 * u, 2 * u, 3.14159f, 6.28318f, c);
  thick_line(r, x + bw / 2 - 4 * u, cy - 1 * u, x + bw / 2 - 4 * u, cy + 1 * u, 2 * u, c);
  thick_line(r, x + bw / 2 + 4 * u, cy - 1 * u, x + bw / 2 + 4 * u, cy + 1 * u, 2 * u, c);
  fill_rect(r, {std::round(x), std::round(cy), std::round(bw), std::round(bh)}, c);
}

inline void check_mark(SDL_Renderer *r, float x, float cy, float u, SDL_FColor c) {
  thick_line(r, x, cy, x + 6 * u, cy + 6 * u, 3.2f * u, c);
  thick_line(r, x + 6 * u, cy + 6 * u, x + 17 * u, cy - 7 * u, 3.2f * u, c);
}

// A small cross, the check mark's opposite: a file that is not right.
inline void cross_mark(SDL_Renderer *r, float x, float cy, float u, SDL_FColor c) {
  const float s = 7 * u;
  thick_line(r, x, cy - s, x + 2 * s, cy + s, 3 * u, c);
  thick_line(r, x, cy + s, x + 2 * s, cy - s, 3 * u, c);
}

// A chevron pointing left (dir -1) or right (+1), its tip at (x, cy).
inline void chevron(SDL_Renderer *r, float x, float cy, float size, float width, int dir, SDL_FColor c) {
  const float d = static_cast<float>(dir);
  thick_line(r, x - d * size * 0.6f, cy - size, x, cy, width, c);
  thick_line(r, x, cy, x - d * size * 0.6f, cy + size, width, c);
}

// A thin square frame inside `rect`.
inline void stroke_rect(SDL_Renderer *r, const SDL_FRect &rect, float w, SDL_FColor c) {
  fill_rect(r, {rect.x, rect.y, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + rect.h - w, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + w, w, rect.h - 2 * w}, c);
  fill_rect(r, {rect.x + rect.w - w, rect.y + w, w, rect.h - 2 * w}, c);
}

// A replay's mark as its bar draws it (ui_replay_bar.cpp): a stage a flag, a boss a diamond, a mid-boss a hollow one,
// a life lost a triangle pointing down, an extend a disc with a cross; its middle at (x, y), `k` times its size there.
void draw_mark_shape(SDL_Renderer *r, MarkKind kind, float x, float y, float u, float k, float a);

// `s` in capitals (ASCII letters only).
inline std::string upper(std::string s) {
  for (char &c : s)
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  return s;
}

// How each of the game's faces sets words. The small face (the play screen's) in capitals, as the game sets it: its
// small letters read wrongly out of context (its g is drawn like an 8). The large face (the score table's) as the
// text is written, in mixed case as the game sets "Today's Heroes", and an abbreviation (ROM, MAME, OK) in the
// capitals it is written in: shown as "Rom" or "Mame" it reads as a word.
inline std::string cased(const std::string &s, Face f) { return f == Face::kLarge ? s : upper(s); }

}  // namespace ui_parts

struct Ui::Item {
  int id;
  S label;
  S note;
  ui_parts::K kind;
};

// A row of the Controls page: a binding, or an entry as on the settings pages.
struct Ui::CtlRow {
  int bind;  // a binding, or -1
  int id;    // else the entry
  S label, note;
  ui_parts::K kind;
};

}  // namespace rg
