// The marks over the game in play (ui.h): a replay playing, slow motion, frame advance, fast-forward, casual.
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

void Ui::draw_play_marks(const UiState &st, int width, int height, float now) {
  W_ = width;
  H_ = height;
  s_ = std::min(static_cast<float>(width) / 1920.0f, static_cast<float>(height) / 1080.0f);
  now_ = now;
  // On an upright screen: in the strip beside the gadgets above or below the game.
  const MarksPlace place = marks_place(set_, width, height, st.game ? gadget_set(st.game->id) : 0);
  if (place.bands) s_ = place.u;
  const float u = s_;
  if (!text_.ok()) return;
  SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
  std::optional<InkLog::Region> in_strip;  // the self-test's measure: their words stay in the strip
  if (place.bands) in_strip.emplace(ink_log(), "the marks' strip", place.strip);
  // At the top left of the screen, beside the game where there is room: a plate for each, one under another.
  float y = std::round(place.bands ? place.strip.y : 36 * u);
  float x = std::round(36 * u);
  auto plate = [&](std::string title, const std::string &hint, SDL_FColor accent, float progress) {
    float tw = type_width(title, Face::kSmall, 2, Weight::kBold, 18 * u);
    const float hw = hint.empty() ? 0 : text_.width(hint, Weight::kRegular, 17 * u);
    float w = std::round(std::max({tw + 48 * u, hw + 48 * u, progress >= 0 ? 260 * u : 0.0f}));
    // Upright, in the strip: as wide as it at most, set against its right end; a title too long for it gives what
    // follows its first wide gap (the replay's date) a line of its own, and the hint goes over as many as it needs.
    std::string after;
    std::vector<std::string> hints;
    if (!hint.empty()) hints.push_back(hint);
    if (place.bands) {
      w = std::min(w, place.strip.w);
      x = place.strip.x + place.strip.w - w;
      if (tw + 48 * u > w) {
        if (const size_t gap = title.find("  "); gap != std::string::npos) {
          after = title.substr(gap + 2);
          while (!after.empty() && after.front() == ' ') after.erase(0, 1);
          title.erase(gap);
          tw = type_width(title, Face::kSmall, 2, Weight::kBold, 18 * u);
        }
      }
      if (!hint.empty()) hints = text_.wrap(hint, Weight::kRegular, 17 * u, w - 48 * u);
    }
    const float lines = static_cast<float>(hints.size()) + (after.empty() ? 0.0f : 1.0f);
    const float h = place.bands ? std::round(44 * u + (lines > 0 ? 30 * u + 26 * u * (lines - 1) : 0) +
                                             (progress >= 0 ? 14 * u : 0))
                                : std::round((hint.empty() ? 44 : 74) * u + (progress >= 0 ? 14 * u : 0));
    fill_rect(r_, {x, y, w, h}, rgb(kDeepNavy, 0.86f));
    fill_rect(r_, {x, y, std::round(4 * u), h}, accent);
    type_mid(title, x + 24 * u, y + 22 * u, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kCream, 0.95f));
    float yy = y + 44 * u;
    if (!after.empty()) {
      text_mid(text_, after, x + 24 * u, yy + 4 * u, Weight::kRegular, 17 * u, rgb(kCream, 0.85f));
      yy += 26 * u;
    }
    if (progress >= 0) {
      fill_rect(r_, {x + 24 * u, yy, w - 48 * u, std::round(4 * u)}, rgb(kCream, 0.18f));
      fill_rect(r_, {x + 24 * u, yy, std::round((w - 48 * u) * std::clamp(progress, 0.0f, 1.0f)), std::round(4 * u)},
                rgb(kGold, 0.95f));
      yy += 14 * u;
    }
    for (const std::string &l : hints) {
      text_mid(text_, l, x + 24 * u, yy + 12 * u, Weight::kRegular, 17 * u, rgb(kCream, 0.7f));
      yy += 26 * u;
    }
    y += h + 12 * u;
  };
  if (st.replay)
    plate(tr(S::kBadgeReplay) + std::string("  ") + st.replay_when,
          st.fast ? std::string(tr(S::kBadgeFast)) + "  ×3" : fmt(tr(S::kBadgeFastHint), st.fast_key),
          rgb(kGold), st.replay_progress);
  else if (st.fast)
    plate(tr(S::kBadgeFast), "×3", rgb(kGold), -1);
  const PracticeView &pv = st.practice;
  const bool practising = pv.active && !st.replay;
  if (practising) {
    // In practice: the place, this sitting's tries and best, and the Start again key (a binding of its own).
    std::string hint = fmt(tr(S::kPracticeTry), std::to_string(std::max(1, pv.tries)));
    if (pv.best >= 0) hint += "  ·  " + fmt(tr(S::kPracticeBest), shown_score(pv.best));
    if (!pv.again_key.empty()) hint += "  ·  " + fmt(tr(S::kPracticeAgainHint), pv.again_key);
    plate(tr(S::kPractice) + std::string("  ") + pv.what, hint, rgb(kCrimson), -1);
  }
  if (st.stepping)
    plate(tr(S::kBadgeStep), fmt(tr(S::kBadgeStepHint), st.step_key), rgb(kViolet), -1);
  else if (st.slow)
    plate(tr(S::kBadgeSlow), "×½", rgb(kViolet), -1);
  // After a game over: the rank's story is a key away. Quiet, and never in the way of the next credit.
  if (st.rank_note && !st.rank_key.empty())
    plate(tr(S::kRankStory), fmt(tr(S::kRankNoteHint), st.rank_key), rgb(kTealLight), -1);
  if (practising && pv.prompt > 0) {
    // After a life lost: a moment's choice to start again, in the middle of the screen, going as its bar runs out.
    in_strip.reset();
    const float W = static_cast<float>(W_), H = static_cast<float>(H_), a = std::clamp(pv.prompt * 6, 0.0f, 1.0f);
    const std::string title = tr(S::kPracticePromptTitle);
    const std::string key = pv.again_key.empty() ? std::string() : fmt(tr(S::kPracticeAgainHint), pv.again_key);
    const float kw = text_.width(key, Weight::kBold, 22 * u);
    const float tw = type_width(title, Face::kLarge, 2, Weight::kBold, 30 * u);
    const float w = std::round(std::max(tw, kw) + 96 * u), h = std::round(130 * u);
    const float px = std::round((W - w) / 2), py = std::round(H * 0.62f - h / 2);
    const InkLog::Region in_prompt(ink_log(), "the practice prompt", SDL_FRect{px, py, w, h});
    fill_rect(r_, {px, py, w, h}, rgb(kDeepNavy, 0.9f * a));
    fill_rect(r_, {px, py, std::round(5 * u), h}, rgb(kCrimson, a));
    type_mid(title, px + 48 * u, py + 40 * u, Face::kLarge, 2, Weight::kBold, 30 * u, rgb(kCream, a));
    text_mid(text_, key, px + 48 * u, py + 84 * u, Weight::kBold, 22 * u, rgb(kGold, a));
    fill_rect(r_, {px + 48 * u, py + h - 20 * u, std::round((w - 96 * u) * std::clamp(pv.prompt, 0.0f, 1.0f)),
                   std::round(4 * u)},
              rgb(kGold, 0.9f * a));
  }
  if (st.casual && !st.replay && !practising) {
    // The casual mark: small and quiet, at the foot of the same side.
    const std::string c = tr(S::kBadgeCasual);
    const float tw = type_width(c, Face::kSmall, 2, Weight::kBold, 17 * u);
    const float h = std::round(36 * u), w = std::round(tw + 56 * u);
    float by = std::round(static_cast<float>(H_) - 36 * u - h);
    if (place.bands) {
      // Under the plates in the strip, at its right end.
      x = place.strip.x + place.strip.w - w;
      by = y;
    }
    fill_rect(r_, {x, by, w, h}, rgb(kDeepNavy, 0.72f));
    fill_circle(r_, x + 20 * u, by + h / 2, 6 * u, rgb(kCrimson, 0.95f));
    type_mid(c, x + 36 * u, by + h / 2, Face::kSmall, 2, Weight::kBold, 17 * u, rgb(kCream, 0.8f));
  }
}

}  // namespace rg
