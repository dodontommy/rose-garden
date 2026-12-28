// The Records page, from the title menu: the game's achievements with what this player has earned, and their best
// scores (records_view.h, achievements.h). The list on the left in the replays' manner, the band under the one
// selected; beside it the selected achievement at full size, and the best scores under it.
#include <algorithm>
#include <cmath>
#include <optional>

#include "ink_log.h"
#include "replay.h"
#include "ui.h"

namespace rg {

using namespace palette;

namespace {

float ease(float t) { return ease_out_cubic(std::clamp(t, 0.0f, 1.0f)); }

float text_mid(Text &t, const std::string &s, float x, float cy, Weight w, float px, SDL_FColor c) {
  const float base = cy + (t.ascent(w, px) - t.descent(w, px)) / 2;
  return t.draw(s, x, base, w, px, c);
}

// The tile's colour: the list's icon colour, as the palette's role nearest to it (the menus keep to the palette).
uint32_t tile_colour(const std::string &c) {
  if (c == "red" || c == "orange") return kCrimson;
  if (c == "pink") return kPaleRose;
  if (c == "purple" || c == "blue") return kViolet;
  if (c == "cyan" || c == "green") return kTealLight;
  if (c == "gray") return kCream;
  return kGold;
}

// A frame `w` wide inside `r`.
void frame(SDL_Renderer *r, const SDL_FRect &f, float w, SDL_FColor c) {
  fill_rect(r, {f.x, f.y, f.w, w}, c);
  fill_rect(r, {f.x, f.y + f.h - w, f.w, w}, c);
  fill_rect(r, {f.x, f.y + w, w, f.h - 2 * w}, c);
  fill_rect(r, {f.x + f.w - w, f.y + w, w, f.h - 2 * w}, c);
}

}  // namespace

void Ui::records_nav(Nav n) {
  const int count_ = count(Page::kRecords);
  const int sel = std::clamp(selection(Page::kRecords), 0, std::max(0, count_ - 1));
  sel_[Page::kRecords] = sel;
  auto to = [&](int i) {
    i = std::clamp(i, 0, std::max(0, count_ - 1));
    if (i == sel) return;
    sel_[Page::kRecords] = i;
    play(UiSound::kMove, 1.0f + 0.02f * static_cast<float>(std::min(i, 12)));
  };
  switch (n) {
    case Nav::kUp: to(sel - 1); return;
    case Nav::kDown: to(sel + 1); return;
    case Nav::kLeft: to(sel - 6); return;
    case Nav::kRight: to(sel + 6); return;
    case Nav::kPrevTab:
    case Nav::kNextTab:
      set_collection_tab(n == Nav::kPrevTab ? 1 : 0);
      play(UiSound::kPage);
      return;
    case Nav::kAlt: shelf_next(); return;
    case Nav::kAdd:
      if (shelf_ && st_ && shelf_ != st_->game) {  // the best credit is replayed on the game at hand's board
        play(UiSound::kLocked);
        return;
      }
      play(UiSound::kConfirm);
      actions.push_back(Action::kRankOfBest);
      return;
    default: return;
  }
}

void Ui::draw_records(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  const RecordsView &v = st.records;
  draw_backdrop_headed(0.22f);
  const float left = edge();
  draw_header(tr(S::kCollection), 170 * u);
  draw_tabs({tr(S::kMuseumPictures), tr(S::kMuseumMusic), tr(S::kRecords)}, 2, std::round(250 * u), 1);
  const float e = ease((t() - 0.05f) / 0.45f);
  const int n = static_cast<int>(v.achievements.size());
  draw_shelf(e);
  const GameDesc *shown_game = shelf_game();
  // The rank's story of the player's best credit kept (its replay), a press away.
  std::vector<std::pair<std::string, std::string>> keys;
  if (shown_game == st.game) keys.push_back({cap(Nav::kAdd), tr(S::kRankBest)});
  keys.push_back({cap(Nav::kBack), tr(S::kBack)});
  // Over the keys, when what is earned here is not sent: started by the launcher for another game (only that one
  // counts this session), by the launcher with no game named, or not by the launcher.
  std::vector<std::string> note;
  {
    const float note_px = 21 * u, note_w = W - 2 * left - 26 * u;
    std::vector<std::string> words;  // each from a line of its own
    const GameDesc *session = v.only_for.empty() ? nullptr : game_by_id(v.only_for);
    if (session && shown_game) {
      const bool ja = japanese();
      words = {format(tr(S::kSessionOnlyFor), {ja ? session->title_ja : session->title_en}),
               format(tr(S::kSessionOtherTile), {ja ? shown_game->title_ja : shown_game->title_en})};
    } else if (v.no_session) {
      words = {tr(S::kSessionNone)};
    } else if (!v.reporting) {
      words = {tr(S::kRecordsOffline)};
    }
    for (const std::string &w : words)
      for (std::string &l : text_.wrap(w, Weight::kRegular, note_px, note_w)) note.push_back(std::move(l));
  }
  const float note_lh = std::round(30 * u);
  auto draw_note = [&] {
    if (note.empty()) return;
    float ny = H - 160 * u - static_cast<float>(note.size() - 1) * note_lh;
    fill_circle(r_, left + 7 * u, ny, 6 * u, rgb(kCrimson, e));
    for (const std::string &l : note) {
      text_mid(text_, l, left + 26 * u, ny, Weight::kRegular, 21 * u, rgb(kCream, 0.75f * e));
      ny += note_lh;
    }
  };
  if (n == 0) {
    // No list for this game: say so, in the empty replays' manner.
    const float pw = std::min(1400 * u, W - 2 * left), py = std::round(330 * u), ph = std::round(260 * u);
    const SDL_FRect panel{left, py + (1 - e) * 30 * u, pw, ph};
    fill_rect(r_, panel, rgb(kDeepNavy, 0.86f * e));
    fill_rect(r_, {panel.x, panel.y, 6 * u, ph}, rgb(kCrimson, e));
    const InkLog::Region in_panel(ink_log(), "the records' empty panel", panel);
    float y = panel.y + 100 * u;
    for (const std::string &l : text_.wrap(tr(S::kRecordsNoList), Weight::kBold, 34 * u, pw - 120 * u)) {
      text_.draw(l, left + 60 * u, y, Weight::kBold, 34 * u, rgb(kCream, e));
      y += 50 * u;
    }
    draw_note();
    draw_keys(keys);
    return;
  }
  // Beside the tabs: how much is earned.
  float ly = 0;
  {
    const std::string earned = format(tr(S::kRecordsEarnedCount), {std::to_string(v.earned), std::to_string(n)});
    const std::string points = format(tr(S::kRecordsPoints), {std::to_string(v.points), std::to_string(v.points_total)});
    const float ew = type_width(earned, Face::kSmall, 2, Weight::kBold, 20 * u);
    const float pw = type_width(points, Face::kSmall, 2, Weight::kBold, 20 * u);
    float x = 0, cy = 0;
    ly = beside_tabs(ew + 44 * u + pw, x, cy);
    type_mid(earned, x, cy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kCream, 0.75f * e));
    type_mid(points, x + ew + 44 * u, cy, Face::kSmall, 2, Weight::kBold, 20 * u, rgb(kGold, 0.9f * e));
  }
  const int sel = std::clamp(selection(Page::kRecords), 0, n - 1);

  // The list: each achievement's tile (its points), its title and what it asks, and the day it was earned.
  // Upright: the list across the page, the selected one's panel under it.
  const float lx = left, lw = std::round(tall_ ? W - 2 * left : std::min(880 * u, W * 0.46f));
  const float detail_h = tall_ ? std::round(600 * u) : 0, detail_gap = tall_ ? std::round(40 * u) : 0;
  const float list_pad = std::round(14 * u);
  // Room for the keys, and the note over them.
  const float foot = note.empty() ? 150 * u : 196 * u + static_cast<float>(note.size() - 1) * note_lh;
  // As many rows as fit at 72 or more, sharing the room exactly, so the list ends where the panel beside it does. On a
  // small screen, where the least size sets the two lines larger, the rows and the lines' gap grow with them.
  const float g = 0.5f * (1 + grown(18 * u));
  const float room = H - foot - ly - 2 * list_pad - detail_h - detail_gap;
  const int visible = std::max(1, static_cast<int>(room / (72 * u * g)));
  const float row_h = room / static_cast<float>(visible), mid = row_h / 2;
  {
    const float want = std::clamp(static_cast<float>(sel) - static_cast<float>(visible) / 2 + 0.5f, 0.0f,
                                  static_cast<float>(std::max(0, n - visible)));
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    records_scroll_ += (std::round(want) - records_scroll_) * (1 - std::exp(-dt * 14));
  }
  const float lh = static_cast<float>(std::min(n, visible)) * row_h + 2 * list_pad;
  fill_rect(r_, {lx, ly, lw, lh}, rgb(kDeepNavy, 0.86f * e));
  std::optional<InkLog::Region> in_list;
  in_list.emplace(ink_log(), "the achievement list", SDL_FRect{lx, ly, lw, lh});
  float &anim = sel_anim_.try_emplace(Page::kRecords, static_cast<float>(sel)).first->second;
  {
    const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
    anim += (static_cast<float>(sel) - anim) * (1 - std::exp(-dt * 16));
  }
  const SDL_Rect clip{static_cast<int>(lx), static_cast<int>(ly + list_pad), static_cast<int>(lw),
                      static_cast<int>(lh - 2 * list_pad)};
  SDL_SetRenderClipRect(r_, &clip);
  {
    const float by = std::round(ly + list_pad + (anim - records_scroll_) * row_h);
    fill_gradient_v(r_, {lx, by, lw, row_h}, rgb(kTealLight, 0.92f * e), rgb(kTealDark, 0.92f * e));
    fill_rect(r_, {lx, by, 5 * u, row_h}, rgb(kCrimson, e));
  }
  const float tile_w = std::round(76 * u), tile = std::round(56 * u), line = std::max(1.0f, std::round(2 * u));
  const int first = std::max(0, static_cast<int>(std::floor(records_scroll_)));
  for (int i = first; i < n && i <= first + visible; ++i) {
    const RecordsView::Entry &a = v.achievements[static_cast<size_t>(i)];
    const bool on = i == sel, got = !a.earned.empty();
    const float ry = std::round(ly + list_pad + (static_cast<float>(i) - records_scroll_) * row_h);
    const float er = ease((t() - 0.03f * static_cast<float>(i - first)) / 0.4f);
    if (i > first) fill_rect(r_, {lx + 30 * u, ry, lw - 60 * u, 1}, rgb(kCream, 0.07f));
    if (ry + row_h > ly + list_pad && ry < ly + lh - list_pad) hits_.push_back({{lx, std::max(ry, ly), lw, row_h}, 0, i});
    // The tile: a lit ring in the icon's colour and the points bright when earned; a faint frame and the points dim
    // when not. The points in the game's numerals.
    const SDL_FRect tr_{std::round(lx + 32 * u), std::round(ry + (row_h - tile) / 2), tile_w, tile};
    const uint32_t c = tile_colour(a.colour);
    if (got) {
      const float ring = std::max(2.0f, std::round(4 * u));
      fill_rect(r_, tr_, rgb(c, er));
      fill_rect(r_, {tr_.x + ring, tr_.y + ring, tile_w - 2 * ring, tile - 2 * ring}, rgb(kNight, er));
    } else {
      fill_rect(r_, tr_, rgb(kNight, 0.55f * er));
      frame(r_, tr_, line, rgb(c, 0.4f * er));
    }
    const std::string pts = std::to_string(a.points);
    const float pw = type_width(pts, Face::kNumerals, 2, Weight::kBold, 22 * u);
    type_mid(pts, tr_.x + (tile_w - pw) / 2, tr_.y + tile / 2, Face::kNumerals, 2, Weight::kBold, 22 * u,
             got ? SDL_FColor{1, 1, 1, er} : rgb(c, 0.45f * er));
    // The words, and at the right the day it was earned.
    const float x = tr_.x + tile_w + 24 * u;
    const SDL_FColor ink = on ? SDL_FColor{1, 1, 1, er} : rgb(kCream, (got ? 0.95f : 0.75f) * er);
    const SDL_FColor dim = on ? SDL_FColor{1, 1, 1, 0.75f * er} : rgb(kCream, (got ? 0.62f : 0.48f) * er);
    float right = lx + lw - 30 * u;
    if (got) {
      const float dw = text_.width(a.earned, Weight::kRegular, 18 * u);
      text_mid(text_, a.earned, right - dw, ry + mid - 11 * u * g, Weight::kRegular, 18 * u,
               on ? SDL_FColor{1, 1, 1, er} : rgb(kGold, 0.9f * er));
      right -= dw + 20 * u;
    }
    float xe = text_mid(text_, a.title, x, ry + mid - 11 * u * g, Weight::kBold, 24 * u, ink);
    if (a.bonus) {
      const float bx = xe + 16 * u;
      if (bx + 80 * u < right)
        type_mid(tr(S::kRecordsBonus), bx, ry + mid - 11 * u * g, Face::kSmall, 1, Weight::kBold, 15 * u, dim);
    }
    std::string desc = a.description;
    const float dw_max = lx + lw - 30 * u - x;
    while (desc.size() > 4 && text_.width(desc, Weight::kRegular, 18 * u) > dw_max) desc = desc.substr(0, desc.size() - 4) + "...";
    text_mid(text_, desc, x, ry + mid + 17 * u * g, Weight::kRegular, 18 * u, dim);
  }
  SDL_SetRenderClipRect(r_, nullptr);
  in_list.reset();
  if (n > visible) {
    const float track = lh - 2 * list_pad, bar = std::max(30 * u, track * static_cast<float>(visible) / static_cast<float>(n));
    const float at = (track - bar) * records_scroll_ / static_cast<float>(n - visible);
    fill_rect(r_, {lx + lw + 10 * u, ly + list_pad, 3 * u, track}, rgb(kCream, 0.12f * e));
    fill_rect(r_, {lx + lw + 10 * u, ly + list_pad + at, 3 * u, bar}, rgb(kGold, 0.8f * e));
  }

  // Beside it: the achievement selected, at full size, and the best scores.
  const RecordsView::Entry &a = v.achievements[static_cast<size_t>(sel)];
  const float ex = ease((t() - 0.1f) / 0.5f);
  const float px = tall_ ? lx : std::round(lx + lw + 70 * u), top = tall_ ? std::round(ly + lh + detail_gap) : ly;
  const SDL_FRect panel{px, top + (1 - ex) * 30 * u, tall_ ? lw : W - px - left, tall_ ? detail_h : H - foot - top};
  fill_rect(r_, panel, rgb(kDeepNavy, 0.88f * ex));
  fill_rect(r_, {panel.x, panel.y, panel.w, line}, rgb(kGold, 0.6f * ex));
  std::optional<InkLog::Region> in_detail;
  in_detail.emplace(ink_log(), "the record's panel", panel);
  const float ix = panel.x + 44 * u, iw = panel.w - 88 * u;
  float y = panel.y + 40 * u;
  {
    const bool got = !a.earned.empty();
    const float big = std::round(96 * u), big_w = std::round(136 * u);
    const SDL_FRect bt{std::round(ix), std::round(y), big_w, big};
    const uint32_t c = tile_colour(a.colour);
    if (got) {
      const float ring = std::max(3.0f, std::round(6 * u));
      fill_rect(r_, bt, rgb(c, ex));
      fill_rect(r_, {bt.x + ring, bt.y + ring, big_w - 2 * ring, big - 2 * ring}, rgb(kNight, ex));
    } else {
      fill_rect(r_, bt, rgb(kNight, 0.6f * ex));
      frame(r_, bt, std::max(1.0f, std::round(3 * u)), rgb(c, 0.45f * ex));
    }
    const std::string pts = std::to_string(a.points);
    int k = 4;  // the numerals as large as fit inside the ring
    auto px_of = [u](int s) { return 11.0f * static_cast<float>(s) * u; };
    while (k > 2 && type_width(pts, Face::kNumerals, k, Weight::kBold, px_of(k)) > big_w - 20 * u) --k;
    const float npx = px_of(k);
    const float pw = type_width(pts, Face::kNumerals, k, Weight::kBold, npx);
    type_mid(pts, bt.x + (big_w - pw) / 2, bt.y + big / 2, Face::kNumerals, k, Weight::kBold, npx,
             got ? SDL_FColor{1, 1, 1, ex} : rgb(c, 0.5f * ex));
    // Earned or not, beside the tile.
    const float sx = bt.x + big_w + 30 * u;
    const std::string status = got ? format(tr(S::kRecordsEarnedOn), {a.earned}) : tr(S::kRecordsNotEarned);
    if (got) fill_circle(r_, sx + 7 * u, bt.y + big / 2, 7 * u, rgb(kGold, ex));
    text_mid(text_, status, sx + (got ? 26 * u : 0), bt.y + big / 2, Weight::kBold, 24 * u,
             got ? rgb(kGold, ex) : rgb(kCream, 0.6f * ex));
    if (a.bonus)
      type_mid(tr(S::kRecordsBonus), sx, bt.y + big / 2 + 36 * u, Face::kSmall, 2, Weight::kBold, 18 * u,
               rgb(kCream, 0.6f * ex));
    y += big + 58 * u;
  }
  {
    int k = 3;
    while (k > 1 && type_width(a.title, Face::kLarge, k, Weight::kDisplay, 44 * u) > iw) --k;
    type_base(a.title, ix, y, Face::kLarge, k, Weight::kDisplay, 44 * u, rgb(kCream, ex));
    y += 26 * u;
    fill_rect(r_, {ix, y, 44 * u, line}, rgb(kGold, 0.95f * ex));
    y += 46 * u;
    for (const std::string &l : text_.wrap(a.description, Weight::kRegular, 24 * u, iw)) {
      text_.draw(l, ix, y, Weight::kRegular, 24 * u, rgb(kCream, 0.85f * ex));
      y += 36 * u;
    }
  }
  // The best scores: each leaderboard and the best this player sent to it, in two columns read downwards.
  if (!v.boards.empty()) {
    y += 34 * u;
    type_mid(tr(S::kRecordsBest), ix, y, Face::kSmall, 2, Weight::kBold, 18 * u, rgb(kGold, 0.95f * ex));
    y += 22 * u;
    const int nb = static_cast<int>(v.boards.size());
    const float gap = std::round(36 * u);
    // Two columns where a board's name and its score stand apart in one, else one across (a small screen's larger
    // words).
    float need = 0;
    for (const RecordsView::Board &b : v.boards) {
      const std::string s = b.best >= 0 ? shown_score(b.best) : std::string(tr(S::kRecordsNoScore));
      need = std::max(need, text_.width(b.title, Weight::kBold, 21 * u) + 24 * u +
                                text_.width(s, b.best >= 0 ? Weight::kBold : Weight::kRegular, b.best >= 0 ? 21 * u : 18 * u));
    }
    const bool two = need <= (iw - gap) / 2;
    const int rows = two ? (nb + 1) / 2 : nb;
    const float cw = two ? (iw - gap) / 2 : iw;
    const float least_h = std::min(46 * u, 30 * u * grown(21 * u, Weight::kBold));
    const float bh = std::round(std::clamp((panel.y + panel.h - 20 * u - y) / static_cast<float>(rows), least_h, 46 * u));
    for (int i = 0; i < nb; ++i) {
      const RecordsView::Board &b = v.boards[static_cast<size_t>(i)];
      const float bx = ix + static_cast<float>(i / rows) * (cw + gap);
      const float by = y + static_cast<float>(i % rows) * bh;
      if (by + bh > panel.y + panel.h - 8 * u) continue;
      fill_rect(r_, {bx, by, cw, 1}, rgb(kCream, 0.1f * ex));
      text_mid(text_, b.title, bx, by + bh / 2, Weight::kBold, 21 * u, rgb(kCream, 0.9f * ex));
      if (b.best >= 0) {
        const std::string s = shown_score(b.best);
        const float sw = text_.width(s, Weight::kBold, 21 * u);
        text_mid(text_, s, bx + cw - sw, by + bh / 2, Weight::kBold, 21 * u, rgb(kGold, ex));
      } else {
        const std::string s = tr(S::kRecordsNoScore);
        const float sw = text_.width(s, Weight::kRegular, 18 * u);
        text_mid(text_, s, bx + cw - sw, by + bh / 2, Weight::kRegular, 18 * u, rgb(kCream, 0.45f * ex));
      }
    }
  }
  in_detail.reset();
  // Where nothing new is sent: said once, over the keys.
  draw_note();
  draw_keys(keys);
}

}  // namespace rg
