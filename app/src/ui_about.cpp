// About (ui.h): the program, its version and the licence texts it shows.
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

void Ui::load_legal(const std::filesystem::path &dir) {
  legal_.clear();
  for (const char *name : {"THIRD_PARTY.md", "LICENSE"}) {
    std::ifstream in(dir / name, std::ios::binary);
    if (!in) continue;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    if (!legal_.empty()) legal_ += "\n# Rose Garden: LICENSE\n\n";
    legal_ += text;
  }
  legal_wrap_w_ = 0;
}

void Ui::draw_about(const UiState &st) {
  const float u = s_, W = static_cast<float>(W_), H = static_cast<float>(H_);
  if (covers_game())
    draw_frozen_game(st, 1.0f), fill_rect(r_, {0, 0, W, H}, rgb(kDeepNavy, 0.4f));
  else
    draw_backdrop(0.25f);
  const float left = edge();
  draw_header(tr(S::kAboutTitle), 170 * u);
  const float e = ease((t() - 0.05f) / 0.5f);
  // Left: what the program is. Upright, across the page above the licences.
  const float lw = tall_ ? W - 2 * left : std::min(640 * u, W * 0.34f);
  float y = 270 * u;
  // The version, which the update check compares with the newest release's.
  text_.draw(format(tr(S::kAboutVersion), {program_version()}), left, y - 4 * u, Weight::kBold, 22 * u,
             rgb(kGold, 0.9f * e));
  y += 50 * u;
  // What runs the board's CPU, under the version (no menu entry: settings.toml's cpu_engine chooses).
  if (st.cpu_engine != CpuEngineUse::kNone) {
    const S line = st.cpu_engine == CpuEngineUse::kRecompiler          ? S::kAboutCpuRecompiler
                   : st.cpu_engine == CpuEngineUse::kInterpreterChosen ? S::kAboutCpuInterpreter
                                                                       : S::kAboutCpuNoMemory;
    for (const std::string &l : text_.wrap(tr(line), Weight::kBold, 22 * u, lw)) {
      text_.draw(l, left, y - 18 * u, Weight::kBold, 22 * u, rgb(kGold, 0.7f * e));
      y += 32 * u * grown(22 * u, Weight::kBold);
    }
    y += 24 * u;
  }
  for (const S para : {S::kAboutLead, S::kAboutBuild, S::kAboutNoData}) {
    for (const std::string &l : text_.wrap(tr(para), Weight::kRegular, 26 * u, lw)) {
      text_.draw(l, left, y, Weight::kRegular, 26 * u, rgb(kCream, (para == S::kAboutLead ? 0.95f : 0.74f) * e));
      y += 40 * u;
    }
    y += 22 * u;
  }
  {
    // The sisters' silhouettes, or the game's emblem where it has none (Pink Sweets).
    const char *piece = art_.get("silhouettes") ? "silhouettes" : "emblem";
    const float k = piece_scale(piece, lw, H - y - 140 * u);
    int w = 0, h = 0;
    const float art_a = art_.ok() ? ease((now_ - art_.appeared_at) / 0.9f) : 0.0f;
    if (tall_) {
      // Upright: at the right of the keys' row under the licences, as large as that row lets them be.
      const float kt = piece_scale(piece, W * 0.4f, 84 * u);
      if (kt > 0 && art_.get(piece, &w, &h))
        draw_piece(piece, W - left - static_cast<float>(w) * std::min(kt, 2.0f) / 2,
                   H - 30 * u - static_cast<float>(h) * std::min(kt, 2.0f), static_cast<int>(std::min(kt, 2.0f)),
                   art_a * e, true);
    } else if (k > 0 && art_.get(piece, &w, &h) && y + static_cast<float>(h) * std::min(k, 2.0f) < H - 110 * u)
      draw_piece(piece, left + static_cast<float>(w) * std::min(k, 2.0f) / 2, H - 110 * u - static_cast<float>(h) * std::min(k, 2.0f),
                 static_cast<int>(std::min(k, 2.0f)), art_a * e, true);
  }
  // Right: the licences, scrolled. Upright: under the words, across the page.
  const float px = tall_ ? left : std::round(left + lw + 90 * u),
              pw = tall_ ? W - 2 * left : std::round(W - px - 120 * u),
              py = tall_ ? std::round(y + 10 * u) : std::round(230 * u),
              ph = std::round(H - py - (tall_ ? 130 : 120) * u);
  fill_rect(r_, {px, py, pw, ph}, rgb(kDeepNavy, 0.86f * e));
  fill_rect(r_, {px, py, pw, std::max(1.0f, std::round(2 * u))}, rgb(kGold, 0.6f * e));
  type_base(tr(S::kAboutLicences), px + 40 * u, py + 58 * u, Face::kLarge, 2, Weight::kBold, 28 * u, rgb(kCream, e));
  const float tx = px + 40 * u, tw = pw - 100 * u, top = py + 84 * u, bottom = py + ph - 26 * u;
  const float body = 21 * u, line_h = std::round(31 * u * grown(body));  // the lines part as their letters grow
  if (legal_wrap_w_ != tw || legal_lang_ != language()) {
    legal_wrap_w_ = tw;
    legal_lang_ = language();
    legal_lines_.clear();
    std::string text = legal_.empty() ? std::string(tr(S::kAboutMissing)) : legal_;
    // Light Markdown: the files are wrapped by hand, so a line that does not start a heading, a bullet or a
    // numbered clause continues the one before it. Headings (style 1), bullets (2), text (0); blank lines kept.
    std::vector<std::pair<int, std::string>> blocks;
    size_t at = 0;
    while (at <= text.size()) {
      size_t nl = text.find('\n', at);
      if (nl == std::string::npos) nl = text.size();
      std::string line = text.substr(at, nl - at);
      at = nl + 1;
      if (!line.empty() && line.back() == '\r') line.pop_back();
      size_t lead = 0;
      while (lead < line.size() && line[lead] == ' ') ++lead;
      line.erase(0, lead);
      if (line.empty()) {
        blocks.push_back({0, ""});
        continue;
      }
      int style = 0;
      if (line[0] == '#') {
        style = 1;
        while (!line.empty() && (line[0] == '#' || line[0] == ' ')) line.erase(0, 1);
      } else if (line.rfind("- ", 0) == 0) {
        style = 2;
        line.erase(0, 2);
      }
      const bool numbered = line.size() > 2 && line[0] >= '0' && line[0] <= '9' && line[1] == '.';
      if (style == 0 && !numbered && !blocks.empty() && !blocks.back().second.empty() && blocks.back().first != 1) {
        blocks.back().second += " " + line;
        continue;
      }
      blocks.push_back({style, line});
    }
    for (const auto &[style, line] : blocks) {
      std::string clean;
      for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '*' || line[i] == '`') continue;
        clean += line[i];
      }
      if (clean.empty()) {
        if (legal_lines_.empty() || !legal_lines_.back().second.empty()) legal_lines_.push_back({0, ""});
        continue;
      }
      const Weight w = style == 1 ? Weight::kBold : Weight::kRegular;
      const auto wrapped = text_.wrap(clean, w, style == 1 ? 24 * u : body, style == 2 ? tw - 30 * u : tw);
      for (size_t k = 0; k < wrapped.size(); ++k) legal_lines_.push_back({k == 0 ? style : (style == 2 ? 3 : style), wrapped[k]});
    }
  }
  const float content = static_cast<float>(legal_lines_.size()) * line_h;
  scroll_max_ = std::max(0.0f, content - (bottom - top) + 20 * u);
  scroll_ = std::clamp(scroll_, 0.0f, scroll_max_);
  const float dt = std::clamp(now_ - last_now_, 0.0f, 0.1f);
  scroll_anim_ += (scroll_ - scroll_anim_) * (1 - std::exp(-dt * 14));
  const SDL_Rect clip{static_cast<int>(px), static_cast<int>(top), static_cast<int>(pw), static_cast<int>(bottom - top)};
  SDL_SetRenderClipRect(r_, &clip);
  float ly = top + line_h - scroll_anim_;
  for (const auto &[style, l] : legal_lines_) {
    if (ly > top - line_h && ly < bottom + line_h) {
      if (style == 1)
        text_.draw(l, tx, ly + 4 * u, Weight::kBold, 24 * u, rgb(kCream, e));
      else if (style == 2 || style == 3) {
        if (style == 2) fill_rect(r_, {std::round(tx + 5 * u), std::round(ly - 10 * u), std::round(6 * u), std::round(6 * u)}, rgb(kGold, e));
        text_.draw(l, tx + 30 * u, ly, Weight::kRegular, body, rgb(kCream, 0.8f * e));
      } else {
        text_.draw(l, tx, ly, Weight::kRegular, body, rgb(kCream, 0.8f * e));
      }
    }
    ly += line_h;
  }
  SDL_SetRenderClipRect(r_, nullptr);
  // The scroll bar.
  if (scroll_max_ > 0) {
    const float track = bottom - top, thumb = std::max(40 * u, track * (bottom - top) / content);
    const float at = top + (track - thumb) * (scroll_anim_ / scroll_max_);
    fill_rect(r_, {px + pw - 26 * u, top, std::round(4 * u), track}, rgb(kCream, 0.10f * e));
    fill_rect(r_, {px + pw - 26 * u, std::round(at), std::round(4 * u), thumb}, rgb(kGold, 0.85f * e));
  }
  draw_keys({{"↑↓", tr(S::kScroll)}, {cap(Nav::kBack), tr(S::kBack)}});
}

}  // namespace rg
