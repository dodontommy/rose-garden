// The Gadgets page of Settings, its right side: the screen as it will look with the gadgets on it, the selected row's
// note, and whether the gadgets show, or why not (a turned screen, no room beside the game, the layout off).
#include <algorithm>
#include <cmath>

#include "gadgets.h"
#include "ink_log.h"
#include "ui.h"

namespace rg {

using namespace palette;

void Ui::draw_gadgets_side(const UiState &st, float x, float y, float w, S label, S note, float h) {
  const float u = s_, e = ease_out_cubic(std::clamp((t() - 0.1f) / 0.5f, 0.0f, 1.0f));
  // On a screen of their own: that screen, as the dashboard shows them there; else the game's, with them beside it.
  const bool away = st.gadget_screen > 0 && st.gadget_w > 0 && st.gadget_h > 0;
  const float sw = static_cast<float>(std::max(1, away ? st.gadget_w : st.screen_w)),
              sh = static_cast<float>(std::max(1, away ? st.gadget_h : st.screen_h));
  // The whole screen in a thin dark bezel, as the Display page shows it: the gadgets as play will show them. Given a
  // height (an upright screen's page, the room under the rows), it stands at the left as high as that room, the words
  // at its right.
  const float bz = std::round(12 * u);
  float mw = std::round(w), mh = std::round(w * sh / sw);
  if (h > 0) {
    mh = std::round(h - 2 * bz);
    mw = std::round(mh * sw / sh);
    if (mw > w * 0.5f) {
      mw = std::round(w * 0.5f);
      mh = std::round(mw * sh / sw);
    }
  }
  const SDL_FRect mon{std::round(h > 0 ? x + bz : x), std::round(h > 0 ? y + bz : y), mw, mh};
  const SDL_FRect bezel{mon.x - bz, mon.y - bz, mw + 2 * bz, mh + 2 * bz};
  fill_rect(r_, {bezel.x + 8 * u, bezel.y + 18 * u, bezel.w, bezel.h}, rgb(0x000000, 0.35f * e));
  fill_rect(r_, bezel, rgb(kPlate, 0.97f * e));
  const float line = std::max(1.0f, std::round(1.5f * u));
  fill_rect(r_, {bezel.x, bezel.y, bezel.w, line}, rgb(kCream, 0.22f * e));
  fill_rect(r_, {bezel.x, bezel.y + bezel.h - line, bezel.w, line}, rgb(kCream, 0.22f * e));
  fill_rect(r_, {bezel.x, bezel.y, line, bezel.h}, rgb(kCream, 0.22f * e));
  fill_rect(r_, {bezel.x + bezel.w - line, bezel.y, line, bezel.h}, rgb(kCream, 0.22f * e));
  if (SDL_Texture *pic = away ? st.gadget_preview : st.screen_preview) {
    SDL_SetTextureAlphaModFloat(pic, e);
    SDL_RenderTexture(r_, pic, nullptr, &mon);
    SDL_SetTextureAlphaModFloat(pic, 1);
  }
  const GadgetPlan plan = away ? plan_dashboard(set_, st.gadget_w, st.gadget_h, 1, st.game ? gadget_set(st.game->id) : 0)
                               : plan_gadgets(set_, st.screen_w, st.screen_h, 1, st.game ? gadget_set(st.game->id) : 0);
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

  // Under it (or at its right): the selected row, what it does, and whether the gadgets show.
  const float tx = h > 0 ? bezel.x + bezel.w + 44 * u : x, tw = h > 0 ? x + w - tx : w;
  float ty = h > 0 ? y + 26 * u : bezel.y + bezel.h + 56 * u;
  type_mid(tr(label), tx, ty, Face::kLarge, h > 0 ? fit_scale({tr(label)}, Face::kLarge, 2, tw) : 2, Weight::kBold,
           30 * u, rgb(kCream, e));
  ty += 30 * u;
  fill_rect(r_, {tx, ty, 44 * u, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.95f * e));
  ty += 44 * u;
  for (const std::string &l : text_.wrap(tr(note), Weight::kRegular, 22 * u, tw)) {
    text_.draw(l, tx, ty, Weight::kRegular, 22 * u, rgb(kCream, 0.8f * e));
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
    case Off::kNoRoom: status = gadget_bands() ? S::kGadgetsOffNoRoomTall : S::kGadgetsOffNoRoom; break;
    case Off::kAway: break;
    case Off::kNone:
      status = away ? S::kGadgetsAway
               : plan.crowded ? (plan.bands ? S::kGadgetsCrowdedTall : S::kGadgetsCrowded)
               : plan.fell_back ? S::kGadgetsCompactOnly
                                : S::kGadgetsShown;
      break;
  }
  // A plate: gold mark when they show, crimson when they are off.
  std::string said = tr(status);
  if (status == S::kGadgetsAway && st.gadget_screen > 0 && static_cast<size_t>(st.gadget_screen) <= st.screens.size())
    said = rg::format(tr(status), {screen_label(st.gadget_screen, st.screens[static_cast<size_t>(st.gadget_screen) - 1])});
  const std::vector<std::string> lines = text_.wrap(said, Weight::kBold, 22 * u, tw - 70 * u);
  const float ph = std::round(30 * u + 33 * u * static_cast<float>(lines.size()));
  const SDL_FRect plate{std::round(tx), std::round(ty), std::round(tw), ph};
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
