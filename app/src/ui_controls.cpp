// The Controls page (ui.h), and the controls' table and pad the first-start guide shows too.
#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>

#include "controls.h"
#include "gadgets.h"
#include "ink_log.h"
#include "replay.h"
#include "states.h"
#include "ui_parts.h"
#include "update.h"
#include "utf8.h"

namespace rg {

using namespace palette;
using namespace ui_parts;

// The default buttons: keycaps for the keyboard and the pad, side by side, and a drawing of a pad above.
void Ui::draw_pad(float cx, float cy, float e) {
  // A pad, drawn as one shape: grips and body in one colour, a soft shadow under it, the d-pad, the four face
  // buttons in a diamond in their usual colours, Back, Guide and Start, and the two sticks.
  const float u = s_, bw = 400 * u, bh = 170 * u;
  const SDL_FColor body = rgb(0x2a3358, e), shade = rgb(0x000000, 0.28f * e);
  fill_circle(r_, cx - bw * 0.32f, cy + 58 * u, 76 * u, shade);
  fill_circle(r_, cx + bw * 0.32f, cy + 58 * u, 76 * u, shade);
  fill_rounded(r_, {cx - bw / 2, cy - bh / 2 + 12 * u, bw, bh}, 80 * u, shade);
  fill_circle(r_, cx - bw * 0.32f, cy + 44 * u, 76 * u, body);
  fill_circle(r_, cx + bw * 0.32f, cy + 44 * u, 76 * u, body);
  fill_rounded(r_, {cx - bw / 2, cy - bh / 2, bw, bh}, 80 * u, body);
  fill_rounded(r_, {cx - bw / 2 + 40 * u, cy - bh / 2 + 6 * u, bw - 80 * u, 26 * u}, 13 * u, rgb(kCream, 0.05f * e));
  const float dx = cx - bw * 0.30f, dy = cy - 12 * u;
  fill_rounded(r_, {dx - 34 * u, dy - 11 * u, 68 * u, 22 * u}, 5 * u, rgb(kCream, 0.85f * e));
  fill_rounded(r_, {dx - 11 * u, dy - 34 * u, 22 * u, 68 * u}, 5 * u, rgb(kCream, 0.85f * e));
  const float fx = cx + bw * 0.30f, fy = cy - 12 * u, d = 30 * u;
  struct Face {
    float ox, oy;
    const char *l;
    uint32_t c;
  } faces[4] = {{0, d, "A", kCrimson}, {d, 0, "B", 0xc08a2e}, {-d, 0, "X", kTealDark}, {0, -d, "Y", kViolet}};
  for (const Face &f : faces) {
    fill_circle(r_, fx + f.ox, fy + f.oy, 17 * u, rgb(f.c, e));
    const std::string l = f.l;
    type_mid(l, fx + f.ox - type_width(l, rg::Face::kSmall, 2, Weight::kBold, 18 * u) / 2, fy + f.oy, rg::Face::kSmall, 2,
             Weight::kBold, 18 * u, rgb(kCream, e));
  }
  fill_rounded(r_, {cx - 56 * u, cy - 36 * u, 34 * u, 14 * u}, 7 * u, rgb(kCream, 0.55f * e));
  fill_rounded(r_, {cx + 22 * u, cy - 36 * u, 34 * u, 14 * u}, 7 * u, rgb(kCream, 0.55f * e));
  fill_circle(r_, cx, cy - 29 * u, 12 * u, rgb(kCream, 0.22f * e));
  for (const float sx : {cx - 72 * u, cx + 72 * u}) {
    fill_circle(r_, sx, cy + 46 * u, 30 * u, rgb(0x1b2244, e));
    fill_circle(r_, sx, cy + 46 * u, 21 * u, rgb(0x343e68, e));
  }
}

void Ui::draw_controls_table(float x, float y, float w, bool with_pad) {
  const float u = s_;
  const float e = ease((t() - 0.1f) / 0.5f);
  float yy = y;
  if (with_pad) {
    draw_pad(x + w / 2, y + 120 * u, e);
    yy = y + 300 * u;
  }
  struct Row {
    S action;
    std::vector<std::string> keys;
    std::vector<std::string> pad;
  };
  // The bindings as they are now: player 1's, the menu and the screenshot; player 2's in a note below.
  const Controls &c = set_.controls;
  auto keys_of = [&](int i) {  // the first key: a summary (the Controls page has them all)
    std::vector<std::string> v;
    for (const std::string &k : c.bind[static_cast<size_t>(i)].keys) v.push_back(key_label(k));
    if (v.size() > 1) v.resize(1);
    return v;
  };
  auto pad_of = [&](int i) {
    std::vector<std::string> v;
    for (const std::string &k : c.bind[static_cast<size_t>(i)].pad) v.push_back(pad_label(k));
    return v;
  };
  std::vector<std::string> move_keys, move_pad;
  {
    // The arrow keys drawn, the d-pad and the left stick named, as they come; else each direction's first input.
    const Act dirs[4] = {Act::kUp, Act::kDown, Act::kLeft, Act::kRight};
    const char *arrows[4] = {"Up", "Down", "Left", "Right"};
    const char *dpad[4] = {"dpup", "dpdown", "dpleft", "dpright"};
    const char *stick[4] = {"lefty-", "lefty+", "leftx-", "leftx+"};
    bool are_arrows = true, has_dpad = true, has_stick = true;
    for (int d = 0; d < 4; ++d) {
      const Binding &b = c.bind[static_cast<size_t>(bind_index(0, dirs[d]))];
      are_arrows = are_arrows && !b.keys.empty() && b.keys[0] == arrows[d];
      has_dpad = has_dpad && std::find(b.pad.begin(), b.pad.end(), dpad[d]) != b.pad.end();
      has_stick = has_stick && std::find(b.pad.begin(), b.pad.end(), stick[d]) != b.pad.end();
    }
    for (int d = 0; d < 4 && !are_arrows; ++d) {
      const auto k = keys_of(bind_index(0, dirs[d]));
      if (!k.empty()) move_keys.push_back(k[0]);
    }
    if (are_arrows) move_keys = {"↑↓←→"};
    if (has_dpad) move_pad.push_back(tr(S::kPadDpad));
    if (has_stick) move_pad.push_back(tr(S::kPadLStick));
    for (int d = 0; d < 4 && !has_dpad && !has_stick; ++d) {
      const auto k = pad_of(bind_index(0, dirs[d]));
      if (!k.empty()) move_pad.push_back(k[0]);
    }
  }
  const Row rows[] = {
      {S::kActMove, move_keys, move_pad},
      {S::kActShot, keys_of(bind_index(0, Act::kA)), pad_of(bind_index(0, Act::kA))},
      {S::kActBomb, keys_of(bind_index(0, Act::kB)), pad_of(bind_index(0, Act::kB))},
      {S::kActC, keys_of(bind_index(0, Act::kC)), pad_of(bind_index(0, Act::kC))},
      {S::kActD, keys_of(bind_index(0, Act::kD)), pad_of(bind_index(0, Act::kD))},
      {S::kActStart, keys_of(bind_index(0, Act::kStart)), pad_of(bind_index(0, Act::kStart))},
      {S::kActCoin, keys_of(bind_index(0, Act::kCoin)), pad_of(bind_index(0, Act::kCoin))},
      {S::kActRapidShot, keys_of(bind_index(0, Act::kRapidA)), pad_of(bind_index(0, Act::kRapidA))},
      {S::kActMenu, keys_of(bind_index(Sys::kPause)), pad_of(bind_index(Sys::kPause))},
      {S::kActScreenshot, keys_of(bind_index(Sys::kScreenshot)), pad_of(bind_index(Sys::kScreenshot))},
  };
  // The columns: the actions' names, then the keys from where the longest name ends, then the pad's buttons, each
  // column as wide as what it holds. At three times the letters' size where the panel holds it all, else at two
  // (the shipped face, where the game's letters cannot set a word, smaller with them).
  const float row_h = 50 * u, c1 = x + 30 * u, right = x + w - 20 * u;
  const float arrows_w = 72 * u;  // the arrow keys drawn: up and down, a gap, left and right (draw_arrows)
  int ks = 3;
  auto key_px = [&](int k) { return (k >= 3 ? 20.0f : 17.0f) * u; };
  auto name_px = [&](int k) { return (k >= 3 ? 25.0f : 21.0f) * u; };
  auto cell_w = [&](const std::vector<std::string> &list, int k) {
    float need = 0;
    for (const std::string &s : list)
      need += (s == "↑↓←→" ? arrows_w : type_width(s, Face::kSmall, k, Weight::kBold, key_px(k))) + 26 * u;
    return list.empty() ? 0.0f : need - 26 * u;
  };
  // A pad in use (a handheld, perhaps with no keyboard at all): its buttons alone, where the keys' column was.
  const bool pad_only = pad_in_use();
  float c2 = 0, c3 = 0;
  for (ks = 3; ks >= 2; --ks) {
    float longest = 0, keys_w = 0, pad_w = 0;
    for (const Row &row : rows) {
      longest = std::max(longest, type_width(tr(row.action), Face::kSmall, ks, Weight::kRegular, name_px(ks)));
      keys_w = std::max(keys_w, cell_w(row.keys, ks));
      pad_w = std::max(pad_w, cell_w(row.pad, ks));
    }
    c2 = std::round(std::max(x + w * 0.38f, c1 + 10 * u + longest + 34 * u));
    if (pad_only) {
      c3 = c2;
      if (c3 + pad_w <= right) break;
      continue;
    }
    const float after_keys = c2 + std::max(keys_w, type_width(tr(S::kKeyboard), Face::kSmall, 2, Weight::kBold, 20 * u)) + 30 * u;
    c3 = std::max(x + w * 0.60f, after_keys);
    if (c3 + pad_w > right) c3 = std::max(after_keys, right - pad_w);
    c3 = std::round(c3);
    if (c3 + pad_w <= right) break;
  }
  ks = std::max(ks, 2);
  // Player 2's keys as a note at the foot of the same panel, so it reads over the art behind.
  auto first_keys = [&](std::initializer_list<Act> acts) {
    std::string out;
    for (const Act a : acts) {
      const auto k = keys_of(bind_index(1, a));
      out += (out.empty() ? "" : " ") + (k.empty() ? std::string("-") : k[0]);
    }
    return out;
  };
  const std::string p2 =
      pad_only ? std::string(tr(S::kPlayer2LinePad))
               : format(tr(S::kPlayer2Line), {first_keys({Act::kUp, Act::kDown, Act::kLeft, Act::kRight}),
                                              first_keys({Act::kA, Act::kB, Act::kC, Act::kD}),
                                              first_keys({Act::kStart}), first_keys({Act::kCoin})});
  const std::vector<std::string> note = text_.wrap(p2, Weight::kRegular, 21 * u, w - 60 * u);
  const float note_h = 20 * u + 32 * u * static_cast<float>(note.size());
  const SDL_FRect panel{x, yy, w, row_h * (std::size(rows) + 1) + 30 * u + note_h};
  fill_rect(r_, panel, rgb(kDeepNavy, 0.84f * e));
  const InkLog::Region in_panel(ink_log(), "the bindings panel", panel);  // the self-test's measure
  if (!pad_only) type_mid(tr(S::kKeyboard), c2, yy + 38 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f * e));
  type_mid(tr(S::kGamepad), c3, yy + 38 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f * e));
  yy += row_h + 14 * u;
  // The keys by name in gold, in the play screen's letters; the arrow keys drawn.
  auto keys = [&](const std::vector<std::string> &list, float cx, float cy, float room) {
    // The table's size, or two times the letters' where the cell's keys would not fit it.
    const int kk = cell_w(list, ks) <= room ? ks : 2;
    for (const std::string &s : list) {
      if (s == "↑↓←→") {
        cx = draw_arrows(cx, cy, true, rgb(kGold, e));
        cx = draw_arrows(cx + 18 * u, cy, false, rgb(kGold, e)) + 26 * u;
        continue;
      }
      cx = type_mid(s, cx, cy, Face::kSmall, kk, Weight::kBold, key_px(kk), rgb(kGold, e)) + 26 * u;
    }
  };
  for (const Row &row : rows) {
    const float cy = std::round(yy + row_h / 2);
    // The action's name at three times the letters' size, or two where it would run into the keys.
    const std::string action = tr(row.action);
    const int ka = type_width(action, Face::kSmall, ks, Weight::kRegular, name_px(ks)) <= c2 - c1 - 30 * u ? ks : 2;
    type_mid(action, c1 + 10 * u, cy, Face::kSmall, ka, Weight::kRegular, name_px(ka), rgb(kCream, 0.92f * e));
    if (!pad_only) keys(row.keys, c2, cy, c3 - c2 - 20 * u);
    keys(row.pad, c3, cy, right - c3);
    yy += row_h;
  }
  fill_rect(r_, {c1, yy + 14 * u, w - 60 * u, 1}, rgb(kCream, 0.12f * e));
  float ny = yy + 50 * u;
  for (const std::string &l : note) {
    text_.draw(l, c1, ny, Weight::kRegular, 21 * u, rgb(kCream, 0.74f * e));
    ny += 32 * u;
  }
}

// ---------------------------------------------------------------------------------------------------------------
// The Controls page: every binding of player 1, player 2 and the system, a key column and a pad column, the
// rapid-fire buttons' rates; the pads connected and what the selected binding does beside it.

namespace {

constexpr float kCaptureSeconds = 5.0f;  // a wait for a key with nothing pressed ends by itself

const S kActLabels[kActs] = {S::kActUp,    S::kActDown,  S::kActLeft,      S::kActRight,      S::kActShot,
                             S::kActBomb,  S::kActC,     S::kActD,         S::kActStart,      S::kActCoin,
                             S::kActRapidShot, S::kActRapidBomb, S::kActRapidC, S::kActRapidD};
const S kActNotes[kActs] = {S::kNoteMove, S::kNoteMove, S::kNoteMove,  S::kNoteMove,     S::kNoteShot,
                            S::kNoteBomb, S::kNoteC,    S::kNoteD,     S::kNoteStart,    S::kNoteCoin,
                            S::kRapidFireNote, S::kRapidFireNote, S::kRapidFireNote, S::kRapidFireNote};
const S kSysLabels[kSystems] = {S::kActService,    S::kActTest,         S::kActPause,     S::kActFastForward,
                                S::kActSlowMotion, S::kActFrameAdvance, S::kActScreenshot,  S::kActClip,
                                S::kActRankStory,  S::kActPracticeAgain};
const S kSysNotes[kSystems] = {S::kNoteService,    S::kNoteTest,         S::kNotePause,        S::kNoteFastForward,
                               S::kNoteSlowMotion, S::kNoteFrameAdvance, S::kScreenshotKeyNote, S::kNoteClip,
                               S::kNoteRankStory,  S::kNotePracticeAgain};

S bind_label(int i) { return is_system(i) ? kSysLabels[i - 2 * kActs] : kActLabels[i % kActs]; }

// Who a binding belongs to and what it is, as a line: "Player 2 · Shot".
std::string bind_title(int i) {
  const std::string who = is_system(i) ? tr(S::kCtlSystem) : fmt(tr(S::kPlayerN), std::to_string(player_of(i) + 1));
  return who + " · " + tr(bind_label(i));
}

// A warm red for what clashes, light enough to read on navy.
constexpr uint32_t kClash = 0xe0566e;

}  // namespace

std::vector<Ui::CtlRow> Ui::ctl_rows() const {
  std::vector<CtlRow> rows;
  if (ctl_tab_ < 2) {
    for (int a = 0; a < kActs; ++a)
      rows.push_back({bind_index(ctl_tab_, static_cast<Act>(a)), -1, kActLabels[a],
                      kActNotes[a] == S::kRapidFireNote && pad_in_use() ? S::kRapidFireNotePad : kActNotes[a],
                      K::kKey});
  } else {
    for (int s = 0; s < kSystems; ++s) {
      rows.push_back({bind_index(static_cast<Sys>(s)), -1, kSysLabels[s],
                      kSysNotes[s] == S::kNotePause && pad_in_use() ? S::kNotePausePad : kSysNotes[s], K::kKey});
      // With the pause menu's keys and buttons, the other way a pad opens it.
      if (static_cast<Sys>(s) == Sys::kPause)
        rows.push_back({-1, kIdHoldStart, S::kHoldStart, S::kHoldStartNote, K::kToggle});
    }
    rows.push_back({-1, kIdFreePlay, S::kFreePlay, S::kFreePlayNote, K::kToggle});
    rows.push_back({-1, kIdSwapPads, S::kSwapPads, S::kSwapPadsNote, K::kAction});
  }
  rows.push_back({-1, kIdResetPage, S::kResetPage, S::kResetPageNote, K::kAction});
  return rows;
}

void Ui::set_controls_tab(int t) {
  t = ((t % 3) + 3) % 3;
  if (t == ctl_tab_) return;
  ctl_tab_ = t;
  sel_[Page::kControls] = 0;
  sel_anim_.erase(Page::kControls);
  ctl_col_ = 1;
}

int Ui::controls_binding() const {
  const auto rows = ctl_rows();
  const int sel = selection(Page::kControls);
  return sel >= 0 && sel < static_cast<int>(rows.size()) ? rows[static_cast<size_t>(sel)].bind : -1;
}

int Ui::controls_column() const {
  const int b = controls_binding();
  return b < 0 ? 1 : ctl_col_ == 0 && !is_rapid(b) ? 1 : ctl_col_;
}

void Ui::ctl_rate(int bind, int dir) {
  int &rate = set_.controls.bind[static_cast<size_t>(bind)].rate;
  int at = 0;
  for (int k = 0; k < static_cast<int>(std::size(kRates)); ++k)
    if (std::abs(kRates[k] - rate) < std::abs(kRates[at] - rate)) at = k;
  const int next = std::clamp(at + dir, 0, static_cast<int>(std::size(kRates)) - 1);
  if (kRates[next] == rate) {
    play(UiSound::kLocked);
    shake_t0_ = now_;
    return;
  }
  rate = kRates[next];
  play(UiSound::kAdjust, 0.8f + 0.07f * static_cast<float>(next));
  settings_changed = true;
}

void Ui::ctl_activate(const CtlRow &row, int col, bool alt) {
  if (row.bind >= 0) {
    if (col == 0 && is_rapid(row.bind)) return ctl_rate(row.bind, alt ? -1 : +1);
    std::vector<std::string> &inputs =
        col == 2 ? set_.controls.bind[static_cast<size_t>(row.bind)].pad : set_.controls.bind[static_cast<size_t>(row.bind)].keys;
    if (alt) {  // clear the cell
      if (inputs.empty()) {
        play(UiSound::kLocked);
        shake_t0_ = now_;
        return;
      }
      inputs.clear();
      play(UiSound::kBack);
      settings_changed = true;
      return;
    }
    play(UiSound::kConfirm);
    capture_ = true;
    capture_strict_ = false;
    capture_add_ = false;
    capture_bind_ = row.bind;
    capture_col_ = col == 2 ? 1 : 0;
    capture_t0_ = now_;
    return;
  }
  switch (row.id) {
    case kIdFreePlay:
    case kIdHoldStart: {
      bool &on = row.id == kIdFreePlay ? set_.controls.free_play : set_.controls.hold_start_pause;
      on = !on;
      play(UiSound::kAdjust);
      settings_changed = true;
      return;
    }
    case kIdResetPage:
      for (int i = 0; i < kBinds; ++i)
        if (ctl_tab_ == 2 ? is_system(i) : player_of(i) == ctl_tab_)
          set_.controls.bind[static_cast<size_t>(i)] = default_binding(i);
      if (ctl_tab_ == 2) set_.controls.hold_start_pause = Controls{}.hold_start_pause;  // a way to the pause menu, as its buttons
      play(UiSound::kConfirm);
      toast(tr(S::kControlsReset));
      settings_changed = true;
      return;
    default: activate({row.id, row.label, row.note, row.kind}); return;
  }
}

void Ui::ctl_nav(Nav n) {
  const auto rows = ctl_rows();
  const int sel = std::clamp(selection(Page::kControls), 0, static_cast<int>(rows.size()) - 1);
  const CtlRow &row = rows[static_cast<size_t>(sel)];
  const int col = controls_column();
  switch (n) {
    case Nav::kUp: move(-1); return;
    case Nav::kDown: move(+1); return;
    case Nav::kPrevTab:
    case Nav::kNextTab:
      set_controls_tab(ctl_tab_ + (n == Nav::kPrevTab ? -1 : 1));
      play(UiSound::kPage);
      return;
    case Nav::kLeft:
    case Nav::kRight: {
      const int dir = n == Nav::kLeft ? -1 : 1;
      if (row.kind == K::kToggle) return ctl_activate(row, 0, false);
      if (row.bind < 0) return;
      const int c = std::clamp(col + dir, is_rapid(row.bind) ? 0 : 1, 2);
      if (c != col) {
        ctl_col_ = c;
        play(UiSound::kMove, c == 2 ? 1.06f : 1.0f);
      }
      return;
    }
    case Nav::kConfirm: return ctl_activate(row, col, false);
    case Nav::kAlt: return ctl_activate(row, col, true);
    case Nav::kAdd:
      // Binds a further input to the cell, keeping the one it has (a key cell, or a pad cell; not a rate).
      if (row.bind < 0 || col == 0) return;
      ctl_activate(row, col, false);
      capture_add_ = capture_;
      return;
    default: return;
  }
}

float Ui::input_cap(const std::string &name, bool pad, SDL_GamepadType type, float x, float cy, float a, bool lit,
                    bool clash, bool draw) {
  const float u = s_, h = std::round(40 * u), top = std::round(cy - h / 2);
  const float line = std::max(1.0f, std::round(1.5f * u)), lw = std::max(2.0f, 3 * u);
  const SDL_FColor gold = rgb(clash ? kCream : kGold, (lit ? 1.0f : 0.85f) * a);
  // A frame around a key's name (the keyboard's keys, the pad's named buttons): red ground where it clashes.
  auto framed = [&](float w, const std::function<void(float)> &inside) {
    if (!draw) return w;
    const SDL_FRect r{std::round(x), top, std::round(w), h};
    if (clash) fill_rect(r_, r, rgb(kCrimson, 0.92f * a));
    stroke_rect(r_, r, line, rgb(clash ? kClash : kCream, (clash ? 1.0f : lit ? 0.6f : 0.32f) * a));
    inside(std::round(x));
    return w;
  };
  auto text_cap = [&](const std::string &label) {
    const float tw = type_width(label, Face::kSmall, 2, Weight::kBold, 20 * u);
    return framed(tw + 24 * u, [&](float x0) { type_mid(label, x0 + 12 * u, cy, Face::kSmall, 2, Weight::kBold, 20 * u, gold); });
  };
  if (!pad) {
    // The arrow keys drawn as arrows.
    const char *arrows[4] = {"Up", "Down", "Left", "Right"};
    for (int d = 0; d < 4; ++d) {
      if (name != arrows[d]) continue;
      return framed(44 * u, [&](float x0) {
        const float mx = x0 + 22 * u, s = 8 * u;
        const float dx = d == 2 ? -1.0f : d == 3 ? 1.0f : 0.0f, dy = d == 0 ? -1.0f : d == 1 ? 1.0f : 0.0f;
        thick_line(r_, mx - dx * s, cy - dy * s, mx + dx * s, cy + dy * s, lw, gold);
        thick_line(r_, mx + dx * s, cy + dy * s, mx + dx * s * 0.1f - dy * s * 0.8f, cy + dy * s * 0.1f - dx * s * 0.8f, lw,
                   gold);
        thick_line(r_, mx + dx * s, cy + dy * s, mx + dx * s * 0.1f + dy * s * 0.8f, cy + dy * s * 0.1f + dx * s * 0.8f, lw,
                   gold);
      });
    }
    return text_cap(key_label(name));
  }
  // The face buttons as on the pad: a round button in the colour of its place (as the pad is drawn on the first-run
  // page), with its letter or its PlayStation shape.
  const SDL_GamepadButton b = SDL_GetGamepadButtonFromString(name.c_str());
  if (b == SDL_GAMEPAD_BUTTON_SOUTH || b == SDL_GAMEPAD_BUTTON_EAST || b == SDL_GAMEPAD_BUTTON_WEST ||
      b == SDL_GAMEPAD_BUTTON_NORTH) {
    const float w = 40 * u;
    if (!draw) return w;
    const uint32_t colour = b == SDL_GAMEPAD_BUTTON_SOUTH ? kCrimson : b == SDL_GAMEPAD_BUTTON_EAST ? 0xc08a2e
                            : b == SDL_GAMEPAD_BUTTON_WEST ? kTealDark : kViolet;
    const float mx = std::round(x + w / 2), rad = 17 * u;
    if (clash) fill_circle(r_, mx, cy, rad + 4 * u, rgb(kClash, a));
    fill_circle(r_, mx, cy, rad, rgb(colour, a));
    const SDL_FColor ink = rgb(kCream, a);
    switch (SDL_GetGamepadButtonLabelForType(type, b)) {
      case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
        thick_line(r_, mx - 6 * u, cy - 6 * u, mx + 6 * u, cy + 6 * u, lw * 0.8f, ink);
        thick_line(r_, mx + 6 * u, cy - 6 * u, mx - 6 * u, cy + 6 * u, lw * 0.8f, ink);
        break;
      case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: stroke_arc(r_, mx, cy, 7 * u, lw * 0.75f, 0, 6.2832f, ink); break;
      case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: stroke_rect(r_, {mx - 6 * u, cy - 6 * u, 12 * u, 12 * u}, lw * 0.7f, ink); break;
      case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
        thick_line(r_, mx, cy - 7 * u, mx + 7 * u, cy + 5 * u, lw * 0.7f, ink);
        thick_line(r_, mx + 7 * u, cy + 5 * u, mx - 7 * u, cy + 5 * u, lw * 0.7f, ink);
        thick_line(r_, mx - 7 * u, cy + 5 * u, mx, cy - 7 * u, lw * 0.7f, ink);
        break;
      default: {
        const SDL_GamepadButtonLabel l = SDL_GetGamepadButtonLabelForType(type, b);
        const std::string letter = l == SDL_GAMEPAD_BUTTON_LABEL_B   ? "B"
                                   : l == SDL_GAMEPAD_BUTTON_LABEL_X ? "X"
                                   : l == SDL_GAMEPAD_BUTTON_LABEL_Y ? "Y"
                                   : l == SDL_GAMEPAD_BUTTON_LABEL_A ? "A"
                                                                     : pad_label(name);
        type_mid(letter, mx - type_width(letter, Face::kSmall, 2, Weight::kBold, 18 * u) / 2, cy, Face::kSmall, 2,
                 Weight::kBold, 18 * u, ink);
      }
    }
    return w;
  }
  // The d-pad: a cross with the arm pressed lit.
  const char *dpad[4] = {"dpup", "dpdown", "dpleft", "dpright"};
  for (int d = 0; d < 4; ++d) {
    if (name != dpad[d]) continue;
    return framed(44 * u, [&](float x0) {
      const float mx = x0 + 22 * u, arm = 10 * u, t = 9 * u;
      const SDL_FColor dim = rgb(kCream, 0.30f * a);
      fill_rect(r_, {mx - t / 2, cy - arm - t / 2, t, 2 * arm + t}, dim);
      fill_rect(r_, {mx - arm - t / 2, cy - t / 2, 2 * arm + t, t}, dim);
      const float ox = d == 2 ? -arm : d == 3 ? arm : 0, oy = d == 0 ? -arm : d == 1 ? arm : 0;
      fill_rect(r_, {std::round(mx + ox - t / 2), std::round(cy + oy - t / 2), t, t}, gold);
    });
  }
  // A stick leaning: its ring, the way it leans as a dot, and L or R.
  for (const char *side : {"left", "right"})
    for (const char *ax : {"x-", "x+", "y-", "y+"}) {
      if (name != std::string(side) + ax) continue;
      const std::string letter = side[0] == 'l' ? "L" : "R";
      const float tw = type_width(letter, Face::kSmall, 2, Weight::kBold, 20 * u);
      return framed(46 * u + tw, [&](float x0) {
        const float mx = x0 + 24 * u, rad = 10 * u;
        stroke_arc(r_, mx, cy, rad, std::max(1.5f, 2 * u), 0, 6.2832f, rgb(kCream, 0.45f * a));
        const float dx = ax[0] == 'x' ? (ax[1] == '-' ? -1.0f : 1.0f) : 0.0f;
        const float dy = ax[0] == 'y' ? (ax[1] == '-' ? -1.0f : 1.0f) : 0.0f;
        fill_circle(r_, mx + dx * rad * 0.75f, cy + dy * rad * 0.75f, 4.5f * u, gold);
        type_mid(letter, x0 + 40 * u, cy, Face::kSmall, 2, Weight::kBold, 20 * u, gold);
      });
    }
  return text_cap(pad_label(name));
}

void Ui::draw_controls(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  if (covers_game())
    draw_frozen_game(st, 1.0f), fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.35f));
  else
    draw_backdrop(0.18f);
  if (capture_ && !capture_strict_ && now_ - capture_t0_ > kCaptureSeconds) cancel_capture();
  const float left = edge();
  draw_header(tr(S::kControls), 170 * u);
  draw_tabs({tr(S::kCtlPlayer1), tr(S::kCtlPlayer2), tr(S::kCtlSystem)}, ctl_tab_, std::round(250 * u), 1);

  const std::vector<CtlRow> rows = ctl_rows();
  const int n = static_cast<int>(rows.size());
  const int sel = std::clamp(selection(Page::kControls), 0, n - 1);
  const int col = controls_column();
  const Controls &c = set_.controls;
  const SDL_GamepadType type = ctl_tab_ < 2 ? st.pad_types[static_cast<size_t>(ctl_tab_)]
                               : st.pads[0].empty() ? st.pad_types[1] : st.pad_types[0];
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);

  // The table: the actions' names, then the keyboard's column, then the pad's.
  // Upright: the table across the page, the pads and the selected row's note side by side under it.
  const float x = left, y = std::round(tall_ ? std::max(320 * u, tabs_bottom_ + 40 * u) : 320 * u),
              w = std::round(tall_ ? W - 2 * left : std::min(1150 * u, W * 0.60f));
  const float below_h = tall_ ? std::round(380 * u) : 0, below_gap = tall_ ? std::round(36 * u) : 0;
  // Rows deep enough for the action's name in the chrome letters, tails below the line included, at any size.
  const float head_h = std::round(58 * u), row_h = row_for(Face::kLarge, 2, std::round(54 * u)), pad = 12 * u;
  const float list_top = y + head_h;
  const int shown = std::min(
      n, std::max(4, static_cast<int>((H - (tall_ ? 200 : 140) * u - below_h - below_gap - list_top - pad) / row_h)));
  const float c_key = std::round(x + w * (tall_ ? 0.47f : 0.41f)), c_pad = std::round(x + w * (tall_ ? 0.73f : 0.69f)),
              c_end = x + w - 24 * u;
  const float e = ease(t() / 0.45f);
  const SDL_FRect table{x, y, w, head_h + row_h * static_cast<float>(shown) + pad};
  fill_rect(r_, table, rgb(kDeepNavy, 0.82f));
  std::optional<InkLog::Region> in_table;
  in_table.emplace(ink_log(), "the controls table", table);
  {
    const float hy = y + head_h / 2 + 2 * u;
    type_mid(tr(S::kKeyboard), c_key, hy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f));
    const float pe = type_mid(tr(S::kGamepad), c_pad, hy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.7f));
    // Whose pad this column is: the player's pad by name, or every pad for the system's bindings.
    const std::string who = ctl_tab_ == 2 ? tr(S::kAnyPad)
                            : st.pads[static_cast<size_t>(ctl_tab_)].empty() ? tr(S::kPadNotConnected)
                                                                               : st.pads[static_cast<size_t>(ctl_tab_)];
    const bool none = ctl_tab_ < 2 && st.pads[static_cast<size_t>(ctl_tab_)].empty();
    text_mid(text_, elide_end(text_, who, Weight::kRegular, 19 * u, c_end - pe - 22 * u), pe + 16 * u, hy,
             Weight::kRegular, 19 * u, rgb(none ? kGold : kCream, none ? 0.8f : 0.55f));
    if (ctl_tab_ < 2) {
      const std::string rate = tr(S::kRate);
      type_mid(rate, c_key - 40 * u - type_width(rate, Face::kSmall, 2, Weight::kBold, 20 * u), hy, Face::kSmall, 2,
               Weight::kBold, 20 * u, rgb(kCream, 0.7f));
    }
    fill_rect(r_, {x + 24 * u, list_top - 1, w - 48 * u, 1}, rgb(kCream, 0.14f));
  }
  // The rows, scrolled so the selected one stays near the middle.
  const float target = static_cast<float>(std::clamp(sel - (shown - 1) / 2, 0, n - shown));
  ctl_scroll_ += (target - ctl_scroll_) * (1 - std::exp(-dt * 14));
  if (std::abs(target - ctl_scroll_) < 0.002f) ctl_scroll_ = target;
  float &anim = sel_anim_.try_emplace(Page::kControls, static_cast<float>(sel)).first->second;
  anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  const SDL_Rect clip{static_cast<int>(x), static_cast<int>(list_top), static_cast<int>(w),
                      static_cast<int>(row_h * static_cast<float>(shown))};
  SDL_SetRenderClipRect(r_, &clip);
  {
    const float by = std::round(list_top + (anim - ctl_scroll_) * row_h);
    fill_gradient_v(r_, {x, by, w, row_h}, rgb(kTealLight, 0.92f), rgb(kTealDark, 0.92f));
    fill_rect(r_, {x, by, 5 * u, row_h}, rgb(kCrimson, 1));
  }
  const float shake = now_ - shake_t0_ < 0.3f ? std::sin((now_ - shake_t0_) * 60) * 6 * u * (1 - (now_ - shake_t0_) / 0.3f) : 0;
  for (int i = 0; i < n; ++i) {
    const float ry = std::round(list_top + (static_cast<float>(i) - ctl_scroll_) * row_h), cy = std::round(ry + row_h / 2);
    if (ry + row_h < list_top || ry > list_top + row_h * static_cast<float>(shown)) continue;
    const CtlRow &row = rows[static_cast<size_t>(i)];
    const bool on = i == sel;
    const float ei = ease((t() - 0.02f * static_cast<float>(i)) / 0.4f);
    const float a = (on ? 1.0f : 0.84f) * ei;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, a} : rgb(kCream, a);
    if (i) fill_rect(r_, {x + 24 * u, ry, w - 48 * u, 1}, rgb(kCream, 0.07f));
    type_mid(tr(row.label), x + 40 * u, cy, Face::kLarge, 2, on ? Weight::kBold : Weight::kRegular, 30 * u, ink);
    hits_.push_back({{x, ry, c_key - x - 20 * u, row_h}, 0, i});
    if (row.bind >= 0) {
      const Binding &b = c.bind[static_cast<size_t>(row.bind)];
      if (is_rapid(row.bind)) {
        // The rate, between chevrons, at the right of the action's column.
        const std::string v = std::to_string(b.rate) + "/s";
        const float vw = type_width(v, Face::kSmall, 2, Weight::kBold, 20 * u);
        const float vr = c_key - 40 * u, vx = vr - vw;
        const bool focus = on && col == 0;
        if (focus) {
          const SDL_FRect plate{std::round(vx - 40 * u), cy - std::round(21 * u), std::round(vw + 68 * u), std::round(42 * u)};
          fill_rect(r_, plate, rgb(kDeepNavy, 0.94f * ei));
          stroke_rect(r_, plate, std::max(1.0f, std::round(1.5f * u)), rgb(kGold, ei));
        }
        const float ca = (focus ? 1.0f : on ? 0.55f : 0.3f) * ei;
        chevron(r_, vx - 16 * u, cy, 7 * u, std::max(2.0f, 2.5f * u), -1, rgb(kGold, ca));
        type_mid(v, vx + (focus ? shake : 0.0f), cy, Face::kSmall, 2, Weight::kBold, 20 * u,
                 rgb(focus ? kGold : kCream, (focus ? 1.0f : 0.8f) * ei));
        chevron(r_, vr + 14 * u, cy, 7 * u, std::max(2.0f, 2.5f * u), +1, rgb(kGold, ca));
        // The chevrons first: a hit list is searched in order, and the cell's own hit covers them.
        hits_.push_back({{vx - 44 * u, ry, 30 * u, row_h}, 2, i});
        hits_.push_back({{vr, ry, 30 * u, row_h}, 3, i});
        hits_.push_back({{vx - 44 * u, ry, vw + 72 * u, row_h}, 7, i * 3});
      }
      for (int k = 1; k <= 2; ++k) {
        const float cx0 = k == 1 ? c_key : c_pad, cw = (k == 1 ? c_pad : c_end) - cx0 - 18 * u;
        const bool focus = on && col == k;
        const bool waiting = capture_ && !capture_strict_ && capture_bind_ == row.bind && capture_col_ == k - 1;
        const std::vector<std::string> &inputs = k == 1 ? b.keys : b.pad;
        hits_.push_back({{cx0 - 14 * u, ry, cw + 14 * u, row_h}, 7, i * 3 + k});
        if (focus) {
          // The cell in hand on a dark plate with a gold frame; while it waits, the frame pulses and a bar runs out.
          const SDL_FRect plate{cx0 - std::round(12 * u), cy - std::round(23 * u), std::round(cw + 6 * u), std::round(46 * u)};
          fill_rect(r_, plate, rgb(kDeepNavy, 0.95f * ei));
          const float pulse = waiting ? 0.55f + 0.45f * std::cos((now_ - capture_t0_) * 6.0f) : 1.0f;
          stroke_rect(r_, plate, std::max(1.0f, std::round((waiting ? 2.0f : 1.5f) * u)), rgb(kGold, pulse * ei));
          if (waiting) {
            const float left_frac = clamp01(1 - (now_ - capture_t0_) / kCaptureSeconds);
            fill_rect(r_, {plate.x, plate.y + plate.h - std::round(3 * u), std::round(plate.w * left_frac), std::round(3 * u)},
                      rgb(kGold, 0.8f * ei));
            const std::string v = tr(S::kWaiting);
            const float dots = std::fmod(now_ - capture_t0_, 1.2f);
            const float end = type_mid(v, cx0 + shake, cy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, ei));
            for (int d = 0; d < 3; ++d)
              if (dots > 0.3f * static_cast<float>(d))
                fill_rect(r_, {std::round(end + (6 + 10 * static_cast<float>(d)) * u), cy + std::round(4 * u),
                               std::round(4 * u), std::round(4 * u)},
                          rgb(kGold, ei));
            continue;
          }
        }
        float cx = cx0 + (focus ? shake : 0);
        if (inputs.empty()) {
          fill_rect(r_, {cx, cy - std::max(1.0f, std::round(u)), std::round(22 * u), std::max(2.0f, std::round(2 * u))},
                    rgb(kCream, (focus ? 0.6f : 0.28f) * ei));
          continue;
        }
        // Each input as a cap; one that another binding shares, in red.
        float need = 0;
        for (const std::string &s : inputs) need += input_cap(s, k == 2, type, 0, cy, 1, false, false, false) + 10 * u;
        const size_t fit = need - 10 * u <= cw ? inputs.size() : 1;
        for (size_t q = 0; q < fit; ++q) {
          const bool clash = shared_input(c, row.bind, inputs[q], k - 1);
          cx += input_cap(inputs[q], k == 2, type, cx, cy, ei, focus, clash, true) + 10 * u;
        }
        if (fit < inputs.size())
          type_mid("+" + std::to_string(inputs.size() - fit), cx, cy, Face::kSmall, 2, Weight::kBold, 20 * u,
                   rgb(kCream, 0.7f * ei));
      }
    } else if (row.kind == K::kToggle) {
      const std::string v = tr(toggle_on(row.id) ? S::kOn : S::kOff);
      const float vw = type_width(v, Face::kLarge, 2, Weight::kBold, 28 * u), rx = c_end - 16 * u;
      const float arrows = on ? 1.0f : 0.35f;
      chevron(r_, rx - vw - 34 * u, cy, 9 * u, std::max(2.0f, 3 * u), -1, rgb(kGold, arrows * ei));
      type_mid(v, rx - vw - 16 * u, cy, Face::kLarge, 2, Weight::kBold, 28 * u, ink);
      chevron(r_, rx + 6 * u, cy, 9 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, arrows * ei));
      hits_.push_back({{x, ry, w, row_h}, 0, i});
    } else {
      chevron(r_, c_end - 10 * u, cy, 11 * u, std::max(2.0f, 3 * u), +1, rgb(kGold, (on ? 1.0f : 0.5f) * ei));
      hits_.push_back({{x, ry, w, row_h}, 0, i});
    }
  }
  SDL_SetRenderClipRect(r_, nullptr);
  in_table.reset();
  // More rows than fit: a slim scroll bar outside the panel's right edge, the part shown in gold.
  if (n > shown) {
    const float track = row_h * static_cast<float>(shown), bx = std::round(x + w + 14 * u), bw = std::round(4 * u);
    const float thumb = track * static_cast<float>(shown) / static_cast<float>(n);
    const float at = list_top + (track - thumb) * ctl_scroll_ / static_cast<float>(n - shown);
    fill_rect(r_, {bx, list_top, bw, track}, rgb(kCream, 0.14f * e));
    fill_rect(r_, {bx, std::round(at), bw, std::round(thumb)}, rgb(kGold, 0.9f * e));
  }

  // Right: the pads connected, then what the selected row does.
  const float table_bottom = list_top + row_h * static_cast<float>(shown) + pad;
  const float px0 = tall_ ? x : x + w + 60 * u, pw = tall_ ? std::round((w - 24 * u) / 2) : W - px0 - 120 * u;
  const float panel_bottom = tall_ ? std::round(table_bottom + below_gap + below_h) : table_bottom;
  const float er = ease((t() - 0.1f) / 0.5f);
  float py = tall_ ? std::round(table_bottom + below_gap) : y;
  float note_x = px0;
  {
    const float lines = 2 + (st.pads_waiting > 0 ? 0.8f : 0.0f);
    const float ph = tall_ ? below_h : std::round(74 * u + 52 * u * lines + 14 * u);
    fill_rect(r_, {px0, py, pw, ph}, rgb(kDeepNavy, 0.82f * er));
    const InkLog::Region in_pads(ink_log(), "the pads panel", {px0, py, pw, ph});
    type_mid(tr(S::kPadsTitle), px0 + 30 * u, py + 36 * u, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, er));
    fill_rect(r_, {px0 + 30 * u, py + 58 * u, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.9f * er));
    float ly = py + 74 * u + 26 * u;
    for (int p = 0; p < 2; ++p) {
      const bool mine = ctl_tab_ == p;
      const std::string &name = st.pads[static_cast<size_t>(p)];
      if (mine) fill_rect(r_, {px0, ly - 22 * u, std::round(4 * u), 44 * u}, rgb(kCrimson, er));
      type_mid(std::to_string(p + 1) + "P", px0 + 30 * u, ly, Face::kSmall, 3, Weight::kBold, 24 * u,
               rgb(kGold, (mine ? 1.0f : 0.7f) * er));
      const std::string shown_name = name.empty() ? tr(S::kPadNotConnected) : name;
      text_mid(text_, elide_end(text_, shown_name, Weight::kRegular, 22 * u, pw - 130 * u), px0 + 100 * u, ly,
               Weight::kRegular, 22 * u, rgb(kCream, (name.empty() ? 0.45f : mine ? 0.95f : 0.75f) * er));
      ly += 52 * u;
    }
    if (st.pads_waiting > 0)
      text_mid(text_, fmt(tr(S::kPadWaiting), std::to_string(st.pads_waiting)), px0 + 30 * u, ly - 8 * u,
               Weight::kRegular, 20 * u, rgb(kCream, 0.6f * er));
    if (tall_)
      note_x = px0 + pw + 24 * u;
    else
      py += ph + 24 * u;
  }
  {
    const CtlRow &row = rows[static_cast<size_t>(sel)];
    const float nw = tall_ ? x + w - note_x : pw;
    fill_rect(r_, {note_x, py, nw, panel_bottom - py}, rgb(kDeepNavy, 0.82f * er));
    const InkLog::Region in_note(ink_log(), "the note panel", {note_x, py, nw, panel_bottom - py});
    const float tx = note_x + 30 * u, tw = nw - 60 * u;
    float ty = py + 44 * u;
    type_mid(tr(row.label), tx, ty, Face::kLarge, 2, Weight::kBold, 30 * u, rgb(kCream, er));
    ty += 30 * u;
    fill_rect(r_, {tx, ty, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * er));
    ty += 42 * u;
    auto para = [&](const std::string &s, float px, SDL_FColor colour, Weight wt = Weight::kRegular) {
      for (const std::string &l : text_.wrap(s, wt, px, tw)) {
        text_.draw(l, tx, ty, wt, px, colour);
        ty += px * 1.5f;
      }
    };
    if (capture_ && !capture_strict_ && capture_bind_ == row.bind) {
      para(tr(pad_in_use() ? S::kCaptureForPad : S::kCaptureFor), 22 * u, rgb(kGold, er), Weight::kBold);
    } else {
      std::string note = tr(row.note);
      if (row.bind >= 0 && is_rapid(row.bind)) {
        const S own[4] = {S::kActShot, S::kActBomb, S::kActC, S::kActD};
        note = fmt(note.c_str(), tr(own[static_cast<int>(act_of(row.bind)) - static_cast<int>(Act::kRapidA)]));
      }
      para(note, 22 * u, rgb(kCream, 0.8f * er));
      if (row.bind >= 0 && is_rapid(row.bind)) {
        ty += 6 * u;
        para(fmt(tr(S::kPerSecond), std::to_string(c.bind[static_cast<size_t>(row.bind)].rate)), 24 * u, rgb(kGold, er),
             Weight::kBold);
      }
      if (row.bind >= 0) {
        // What shares an input with it, by column.
        std::vector<int> shared = conflicts(c, row.bind, 0);
        for (const int j : conflicts(c, row.bind, 1))
          if (std::find(shared.begin(), shared.end(), j) == shared.end()) shared.push_back(j);
        if (!shared.empty()) {
          ty += 14 * u;
          type_mid(tr(S::kConflictTitle), tx, ty, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kClash, er));
          ty += 38 * u;
          for (const int j : shared) {
            fill_rect(r_, {tx, ty - 9 * u, std::round(6 * u), std::round(6 * u)}, rgb(kClash, er));
            text_.draw(bind_title(j), tx + 20 * u, ty, Weight::kBold, 22 * u, rgb(kCream, 0.92f * er));
            ty += 33 * u;
          }
          ty += 6 * u;
          para(tr(S::kConflictNote), 20 * u, rgb(kCream, 0.62f * er));
        }
      }
    }
  }

  // The keys along the foot, for what the selected cell does.
  std::vector<std::pair<std::string, std::string>> keys;
  if (capture_ && !capture_strict_) {
    keys = {{"Esc", tr(S::kCancelCapture)}};
  } else if (rows[static_cast<size_t>(sel)].bind >= 0) {
    const bool rate = col == 0;
    keys = {{cap(Nav::kConfirm), tr(rate ? S::kFaster : S::kBind)},
            {cap(Nav::kAlt), tr(rate ? S::kSlower : S::kClear)}};
    if (!rate) keys.push_back({cap(Nav::kAdd), tr(S::kAddInput)});
    keys.push_back({cap(Nav::kLeft), tr(S::kColumn)});
    keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  } else {
    keys = {{cap(Nav::kConfirm), tr(S::kSelect)}, {cap(Nav::kBack), tr(S::kBack)}};
  }
  draw_keys(keys);
}

}  // namespace rg
