// The Gadgets page of Settings, its right side: the screen as it will look with the gadgets on it, the selected row's
// note, and whether the gadgets show, or why not (a turned screen, no room beside the game, the layout off).
#include <algorithm>
#include <cmath>

#include "gadgets.h"
#include "ink_log.h"
#include "ui.h"

namespace rg {

using namespace palette;

void Ui::draw_gadgets_side(const UiState &st, float x, float y, float w, S label, S note) {
  const float u = s_, e = ease_out_cubic(std::clamp((t() - 0.1f) / 0.5f, 0.0f, 1.0f));
  const float sw = static_cast<float>(std::max(1, st.screen_w)), sh = static_cast<float>(std::max(1, st.screen_h));
  // The whole screen in a thin dark bezel, as the Display page shows it: the gadgets as play will show them.
  const float mw = std::round(w), mh = std::round(w * sh / sw), bz = std::round(12 * u);
  const SDL_FRect mon{std::round(x), std::round(y), mw, mh};
  const SDL_FRect bezel{mon.x - bz, mon.y - bz, mw + 2 * bz, mh + 2 * bz};
  fill_rect(r_, {bezel.x + 8 * u, bezel.y + 18 * u, bezel.w, bezel.h}, rgb(0x000000, 0.35f * e));
  fill_rect(r_, bezel, rgb(kPlate, 0.97f * e));
  const float line = std::max(1.0f, std::round(1.5f * u));
  fill_rect(r_, {bezel.x, bezel.y, bezel.w, line}, rgb(kCream, 0.22f * e));
  fill_rect(r_, {bezel.x, bezel.y + bezel.h - line, bezel.w, line}, rgb(kCream, 0.22f * e));
  fill_rect(r_, {bezel.x, bezel.y, line, bezel.h}, rgb(kCream, 0.22f * e));
  fill_rect(r_, {bezel.x + bezel.w - line, bezel.y, line, bezel.h}, rgb(kCream, 0.22f * e));
  if (st.screen_preview) {
    SDL_SetTextureAlphaModFloat(st.screen_preview, e);
    SDL_RenderTexture(r_, st.screen_preview, nullptr, &mon);
    SDL_SetTextureAlphaModFloat(st.screen_preview, 1);
  }
  const GadgetPlan plan =
      plan_gadgets(set_, st.screen_w, st.screen_h, 1, st.game && gadget_play_known(st.game->id));
  // Where each gadget sits, framed in gold on the small screen.
  const float kx = mw / sw, ky = mh / sh;
  for (const SDL_FRect &b : plan.boxes()) {
    if (b.w <= 0) continue;
    const SDL_FRect m{std::round(mon.x + b.x * kx) - line, std::round(mon.y + b.y * ky) - line,
                      std::round(b.w * kx) + 2 * line, std::round(b.h * ky) + 2 * line};
    fill_rect(r_, {m.x, m.y, m.w, line}, rgb(kGold, 0.9f * e));
    fill_rect(r_, {m.x, m.y + m.h - line, m.w, line}, rgb(kGold, 0.9f * e));
    fill_rect(r_, {m.x, m.y, line, m.h}, rgb(kGold, 0.9f * e));
    fill_rect(r_, {m.x + m.w - line, m.y, line, m.h}, rgb(kGold, 0.9f * e));
  }

  // Under it: the selected row, what it does, and whether the gadgets show.
  float ty = bezel.y + bezel.h + 56 * u;
  type_mid(tr(label), x, ty, Face::kLarge, 2, Weight::kBold, 30 * u, rgb(kCream, e));
  ty += 30 * u;
  fill_rect(r_, {x, ty, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
  ty += 44 * u;
  for (const std::string &l : text_.wrap(tr(note), Weight::kRegular, 22 * u, w)) {
    text_.draw(l, x, ty, Weight::kRegular, 22 * u, rgb(kCream, 0.8f * e));
    ty += 33 * u;
  }
  ty += 18 * u;
  S status = S::kGadgetsShown;
  bool shown = plan.shown();
  using Off = GadgetPlan::Off;
  switch (plan.off) {
    case Off::kLayout: status = S::kGadgetsOffLayout; break;
    case Off::kAllOff: status = S::kGadgetsOffNone; break;
    case Off::kRotated: status = S::kGadgetsOffRotated; break;
    case Off::kNoRoom: status = S::kGadgetsOffNoRoom; break;
    case Off::kNone:
      status = plan.crowded ? S::kGadgetsCrowded : plan.fell_back ? S::kGadgetsCompactOnly : S::kGadgetsShown;
      break;
  }
  // A plate: gold mark when they show, crimson when they are off.
  const std::vector<std::string> lines = text_.wrap(tr(status), Weight::kBold, 22 * u, w - 70 * u);
  const float ph = std::round(30 * u + 33 * u * static_cast<float>(lines.size()));
  const SDL_FRect plate{std::round(x), std::round(ty), std::round(w), ph};
  fill_rect(r_, plate, rgb(kDeepNavy, 0.86f * e));
  fill_rect(r_, {plate.x, plate.y, std::round(5 * u), plate.h}, rgb(shown ? kGold : kCrimson, e));
  const InkLog::Region in_plate(ink_log(), "the gadgets' status", plate);
  float ly = plate.y + 15 * u + 24 * u;
  for (const std::string &l : lines) {
    text_.draw(l, plate.x + 34 * u, ly, Weight::kBold, 22 * u, rgb(shown ? kCream : 0xffb3bf, e));
    ly += 33 * u;
  }
}

}  // namespace rg
