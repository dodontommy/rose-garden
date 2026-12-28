// The first start's display steps (app_selftest.cpp): the display settings and the screenshot, during play.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <string_view>

#include "app.h"
#include "cpu_time.h"
#include "hud.h"
#include "ink_log.h"
#include "miniz.h"
#include "selftest_groups.h"
#include "selftest_parts.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {

using namespace selftest_parts;
using selftest::ink_problems;
using selftest::upper;

void App::add_display_steps() {
  auto &S_ = st_->script;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      push_key(window_, sc, true);
      push_key(window_, sc, false);
      return true;
    };
  };
  auto select_entry = [&](int want) {
    S_.push_back([this, want] {
      const int at = ui_->selection(ui_->page());
      if (at == want) return true;
      if (st_->stage_frames % 3 == 0) {
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, true);
        push_key(window_, at > want ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN, false);
      }
      return false;
    });
    S_.push_back(wait(3));
  };
  // A setting changed as the Display page changes it: applied at once and written.
  auto set_display = [this](const std::function<void(Settings &)> &change) {
    change(settings_);
    apply_settings(false);
    save_settings_now();
  };

  // display-fit: the default, the picture as large as the screen's height allows, centred, upright.
  S_.push_back([=, this] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = game_picture(rgb, w, h);
    const SDL_FRect f = layout_.footprint;
    const int want_w = static_cast<int>(static_cast<float>(kGameWidth) * static_cast<float>(h) / kGameHeight) & ~1;
    const bool fills = static_cast<int>(f.h) == h && static_cast<int>(f.w) == want_w &&
                       std::abs(f.x + f.w / 2 - static_cast<float>(w) / 2) <= 1;
    const float up = read ? picture_error(rgb, w, f, 0) : 1e9f, over = read ? picture_error(rgb, w, f, 180) : 0;
    const bool ok = mode_ == Mode::kGame && settings_.scaling == Scaling::kFit && settings_.rotation == 0 && fills &&
                    up < 6 && up * 3 < over;
    const std::string note = std::string(settings_.scaling == Scaling::kFit ? "Fit (the default)" : "NOT Fit") +
                             ": the picture " + rect_text(f) + (fills ? ", the screen's whole height, centred" : ", NOT the screen's height centred") +
                             "; it differs from the board's picture by " + num(up) + " (turned over: " + num(over) + ")";
    const bool wrote = read && write_png(st_->out / "display-fit.png", rgb, w, h);
    step("display-fit", ok && wrote, "display-fit.png", note);
    return true;
  });

  // screenshot-native: the screenshot key in play writes the board's picture at 240 x 320 and the screen as shown.
  S_.push_back([this] {
    st_->shot_native.clear();
    const SDL_Scancode sc = SDL_GetScancodeFromName(shot_key(settings_).c_str());
    push_key(window_, sc, true);
    push_key(window_, sc, false);
    return true;
  });
  S_.push_back(wait(3));
  // The files are written on a worker thread while play goes on; the step reads them once it is done (a few
  // seconds at most, else the step reports that nothing was written).
  S_.push_back([this] { return (shot_jobs_.empty() && !st_->shot_native.empty()) || st_->stage_waited(120); });
  S_.push_back([=, this] {
    int w = 0, h = 0, sw = 0, sh = 0;
    std::vector<uint8_t> px, shown_px;
    const std::string why = st_->shot_native.empty() ? "NO screenshot was written" : read_png(st_->shot_native, w, h, &px);
    const std::string why_shown = st_->shot_shown.empty() ? "NO picture as shown" : read_png(st_->shot_shown, sw, sh, &shown_px);
    size_t differ = 0, checked = 0;
    if (why.empty() && w == kGameWidth && h == kGameHeight && st_->shot_upright.size() == static_cast<size_t>(w) * h)
      for (size_t i = 0; i < st_->shot_upright.size(); ++i, ++checked) {
        const uint32_t p = st_->shot_upright[i];
        differ += px[i * 3] != static_cast<uint8_t>(p >> 16) || px[i * 3 + 1] != static_cast<uint8_t>(p >> 8) ||
                  px[i * 3 + 2] != static_cast<uint8_t>(p);
      }
    std::error_code ec;
    const bool in_folder = !st_->shot_native.empty() &&
                           std::filesystem::equivalent(st_->shot_native.parent_path(),
                                                       game_dir(opt_.data, "ibara") / "screenshots", ec);
    const bool ok = why.empty() && w == kGameWidth && h == kGameHeight && checked > 0 && differ == 0 &&
                    why_shown.empty() && sw == canvas_w_ && sh == canvas_h_ && in_folder;
    const std::string name = path_to_utf8(st_->shot_native.filename());
    std::string note = shot_key(settings_) + " in play wrote " +
                       (st_->shot_native.empty() ? "NOTHING" : "ibara/screenshots/" + name) + ": " +
                       (why.empty() ? "a " + std::to_string(w) + "x" + std::to_string(h) + " PNG, " +
                                          std::to_string(checked) + " pixels checked against the board's picture, " +
                                          std::to_string(differ) + " differ"
                                    : why) +
                       "; the screen as shown: " +
                       (why_shown.empty() ? std::to_string(sw) + "x" + std::to_string(sh) : why_shown) +
                       (in_folder ? "" : "; NOT in the game's screenshots folder");
    // The two files as read back, for a person to look at: the native one at three times its size, and the one as
    // shown at half its size.
    bool wrote = false;
    if (why.empty() && why_shown.empty() && w == kGameWidth && h == kGameHeight && sw >= 2 && sh >= 2) {
      const int ow = 1920, oh = 1080;
      std::vector<uint8_t> sheet(static_cast<size_t>(ow) * oh * 3, 24);
      for (int y = 0; y < h * 3; ++y)
        for (int x = 0; x < w * 3; ++x)
          std::copy_n(&px[(static_cast<size_t>(y / 3) * w + x / 3) * 3], 3,
                      &sheet[(static_cast<size_t>(60 + y) * ow + 60 + x) * 3]);
      for (int y = 0; y < std::min(sh / 2, 540); ++y)
        for (int x = 0; x < std::min(sw / 2, 960); ++x)
          std::copy_n(&shown_px[(static_cast<size_t>(y * 2) * sw + x * 2) * 3], 3,
                      &sheet[(static_cast<size_t>(270 + y) * ow + 900 + x) * 3]);
      wrote = write_png(st_->out / "screenshot-native.png", sheet, ow, oh);
    }
    step("screenshot-native", ok && wrote, "screenshot-native.png", note + (wrote ? "" : "; no picture of them"));
    return true;
  });

  // settings-display: the Display page, reached from the pause menu as a player does; Right on Scaling chooses
  // Whole number, which the page shows, applies and writes.
  S_.push_back(key(SDL_SCANCODE_ESCAPE));
  S_.push_back(wait(10));
  select_entry(4);  // Settings
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(4));
  S_.push_back([this] {  // to the Display page
    if (ui_->page() != Page::kSettings) return false;
    if (ui_->tab() == 0) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, SDL_SCANCODE_Q, true);
      push_key(window_, SDL_SCANCODE_Q, false);
    }
    return false;
  });
  select_entry(1);  // Scaling
  S_.push_back(key(SDL_SCANCODE_RIGHT));
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const Settings disk = settings_on_disk(opt_.data);
    const std::string shown = ui_->row_value(S::kScaling);
    const bool on_page = ui_->page() == Page::kSettings && ui_->tab() == 0;
    const bool ok = on_page && settings_.scaling == Scaling::kInteger && disk.scaling == Scaling::kInteger &&
                    shown == tr(S::kScaleInteger) && ui_->wants_screen_preview() && preview_ && preview_half_;
    std::string note = std::string(on_page ? "the Display page, from the pause menu" : "NOT the Display page") +
                       "; Right on Scaling chose " + shown + ", settings.toml holds " +
                       (disk.scaling == Scaling::kInteger ? "integer" : "NOT integer") + "; the preview " +
                       (preview_ ? "shows the screen as set" : "is MISSING");
    const bool wrote = shoot("settings-display.png", note);
    step("settings-display", ok && wrote, "settings-display.png", note);
    return true;
  });

  // screenshot-rebind: Enter on Screenshot button waits for a key, its prompt clear of the row's label; a key the
  // game uses is refused, a free one is taken, shown and written.
  S_.push_back([this] {  // More, the page's last row
    const int last = ui_->entries(Page::kSettings) - 1;
    if (ui_->selection(Page::kSettings) == last) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, SDL_SCANCODE_DOWN, true);
      push_key(window_, SDL_SCANCODE_DOWN, false);
    }
    return st_->stage_frames > 200;
  });
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(4));
  S_.push_back([this] {  // Screenshot button, the last of those
    const int last = ui_->entries(Page::kSettings) - 1;
    if (ui_->more() && ui_->selection(Page::kSettings) == last) return true;
    if (st_->stage_frames % 3 == 0) {
      push_key(window_, SDL_SCANCODE_DOWN, true);
      push_key(window_, SDL_SCANCODE_DOWN, false);
    }
    return st_->stage_frames > 200;
  });
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back(wait(kSettle));
  S_.push_back([this] {  // a game key: refused, still waiting
    st_->rebind_waiting = ui_->capturing();
    st_->rebind_fits = ui_->capture_fits();
    std::string note;
    st_->rebind_shot = shoot("screenshot-rebind.png", note);
    push_key(window_, SDL_SCANCODE_Z, true);
    push_key(window_, SDL_SCANCODE_Z, false);
    return true;
  });
  S_.push_back(wait(4));
  S_.push_back([this] {  // a free key: taken
    st_->rebind_refused = ui_->capturing() && shot_key(settings_) == "F12";
    push_key(window_, SDL_SCANCODE_F10, true);
    push_key(window_, SDL_SCANCODE_F10, false);
    return true;
  });
  S_.push_back(wait(kSettle));
  S_.push_back([=, this] {
    const Settings disk = settings_on_disk(opt_.data);
    const std::string shown = ui_->row_value(S::kScreenshotKey);
    const bool taken = !ui_->capturing() && shot_key(settings_) == "F10" && shot_key(disk) == "F10" &&
                       shown.find("F10") != std::string::npos;
    const bool ok = st_->rebind_waiting && st_->rebind_fits && st_->rebind_refused && taken && st_->rebind_shot;
    const std::string note =
        std::string(st_->rebind_waiting ? "Enter on Screenshot button waited for a key" : "Enter did NOT wait for a key") +
        (st_->rebind_fits ? ", the prompt clear of the row's label" : ", the prompt OVERPRINTS the row's label") +
        "; Z (a game key) was " + (st_->rebind_refused ? "refused" : "NOT refused") + "; F10 " +
        (taken ? "was taken, shown as " + shown + " and written to settings.toml"
               : "was NOT taken (row shows " + shown + ", settings.toml holds " + shot_key(disk) + ")");
    step("screenshot-rebind", ok, "screenshot-rebind.png", note);
    set_display([](Settings &s) { s.controls.bind[bind_index(Sys::kScreenshot)] = default_binding(bind_index(Sys::kScreenshot)); });
    return true;
  });
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the page's everyday rows
  S_.push_back(wait(4));
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the pause menu
  S_.push_back(wait(4));
  S_.push_back(key(SDL_SCANCODE_ESCAPE));  // the game
  S_.push_back([this] { return mode_ == Mode::kGame; });
  S_.push_back(wait(3));

  // display-integer: every pixel of the board's picture is the same whole number of screen pixels, exactly.
  S_.push_back([=, this] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = game_picture(rgb, w, h);
    const SDL_FRect f = layout_.footprint;
    const int k = static_cast<int>(f.h) / kGameHeight;
    const int want_k = std::max(1, std::min(w / kGameWidth, h / kGameHeight));
    size_t checked = 0, differ = 0;
    if (read && k == want_k && static_cast<int>(f.w) == kGameWidth * k && static_cast<int>(f.h) == kGameHeight * k)
      for (int y = 0; y < static_cast<int>(f.h); ++y)
        for (int x = 0; x < static_cast<int>(f.w); ++x, ++checked) {
          const uint32_t p = upright_[static_cast<size_t>(y / k) * kGameWidth + x / k];
          const uint8_t *c = &rgb[(static_cast<size_t>(f.y + y) * w + static_cast<size_t>(f.x + x)) * 3];
          differ += c[0] != static_cast<uint8_t>(p >> 16) || c[1] != static_cast<uint8_t>(p >> 8) ||
                    c[2] != static_cast<uint8_t>(p);
        }
    const bool ok = mode_ == Mode::kGame && settings_.scaling == Scaling::kInteger && checked > 0 && differ == 0;
    const std::string note = std::string(settings_.scaling == Scaling::kInteger ? "Whole number (set on the Display page)"
                                                                                : "NOT Whole number") +
                             ": each of the board's pixels is " + std::to_string(k) + "x" + std::to_string(k) +
                             " screen pixels (" + std::to_string(want_k) + " fits), the picture " + rect_text(f) + "; " +
                             std::to_string(checked) + " pixels checked against the board's picture, " +
                             std::to_string(differ) + " differ";
    const bool wrote = read && write_png(st_->out / "display-integer.png", rgb, w, h);
    step("display-integer", ok && wrote, "display-integer.png", note);
    return true;
  });

  // display-rotated-90: turned a quarter clockwise for a monitor on its side, filling the screen's height.
  S_.push_back([=, this] {
    set_display([](Settings &s) {
      s.scaling = Scaling::kFit;
      s.rotation = 90;
    });
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const bool read = game_picture(rgb, w, h);
    const SDL_FRect f = layout_.footprint;
    const int want_w = static_cast<int>(static_cast<float>(kGameHeight) * static_cast<float>(h) / kGameWidth) & ~1;
    const bool fills = static_cast<int>(f.h) == h && static_cast<int>(f.w) == want_w;
    const float e90 = read ? picture_error(rgb, w, f, 90) : 1e9f, e270 = read ? picture_error(rgb, w, f, 270) : 0;
    const bool disk = settings_on_disk(opt_.data).rotation == 90;
    const bool ok = settings_.rotation == 90 && disk && fills && e90 < 6 && e90 * 3 < e270;
    const std::string note = "rotation 90 (settings.toml " + std::string(disk ? "holds it" : "does NOT hold it") +
                             "): the picture lies on its side, " + rect_text(f) +
                             (fills ? ", the screen's whole height" : ", NOT the screen's height") +
                             "; it differs from the board's picture turned clockwise by " + num(e90) +
                             " (turned the other way: " + num(e270) + ")";
    const bool wrote = read && write_png(st_->out / "display-rotated-90.png", rgb, w, h);
    step("display-rotated-90", ok && wrote, "display-rotated-90.png", note);
    return true;
  });

  // display-crt-filter: the arcade monitor's lines, grille and glow change the picture, line by line.
  S_.push_back([=, this] {
    set_display([](Settings &s) {
      s.rotation = 0;
      s.filter = Filter::kOff;
    });
    std::vector<uint8_t> plain, crt;
    int w = 0, h = 0, w2 = 0, h2 = 0;
    bool read = game_picture(plain, w, h);
    set_display([](Settings &s) {
      s.filter = Filter::kCrt;
      s.filter_strength = 60;
    });
    read = game_picture(crt, w2, h2) && read && w == w2 && h == h2;
    const SDL_FRect f = layout_.footprint;
    double diff = 0;
    float lo = 1e9f, hi = 0;
    if (read) {
      // Over the picture: the mean difference, and each column's light against the unfiltered one's (the board's
      // lines run up the upright picture, so the filter's lines are columns).
      size_t n = 0;
      for (int x = static_cast<int>(f.x) + 40; x < static_cast<int>(f.x) + 120; ++x) {
        double a = 0, b = 0;
        for (int y = static_cast<int>(f.y); y < static_cast<int>(f.y + f.h); ++y) {
          const size_t i = (static_cast<size_t>(y) * w + x) * 3;
          for (int c = 0; c < 3; ++c) {
            a += crt[i + c];
            b += plain[i + c];
          }
        }
        if (b > 0) {
          lo = std::min(lo, static_cast<float>(a / b));
          hi = std::max(hi, static_cast<float>(a / b));
        }
      }
      for (int y = static_cast<int>(f.y); y < static_cast<int>(f.y + f.h); y += 2)
        for (int x = static_cast<int>(f.x); x < static_cast<int>(f.x + f.w); x += 2, ++n) {
          const size_t i = (static_cast<size_t>(y) * w + x) * 3;
          for (int c = 0; c < 3; ++c) diff += std::abs(static_cast<int>(crt[i + c]) - static_cast<int>(plain[i + c]));
        }
      diff /= static_cast<double>(std::max<size_t>(1, n) * 3);
    }
    const bool disk = settings_on_disk(opt_.data).filter == Filter::kCrt;
    const bool ok = read && settings_.filter == Filter::kCrt && disk && diff > 4 && hi - lo > 0.15f;
    const std::string note = "the arcade monitor filter at 60% (settings.toml " +
                             std::string(disk ? "holds crt" : "does NOT hold crt") +
                             "): the picture differs from the unfiltered one by " + num(static_cast<float>(diff)) +
                             " on average; its columns hold " + num(lo * 100) + "% to " + num(hi * 100) +
                             "% of the unfiltered light, line by line";
    const bool wrote = read && write_png(st_->out / "display-crt-filter.png", crt, w, h);
    step("display-crt-filter", ok && wrote, "display-crt-filter.png", note);
    return true;
  });

  // display-side-art: the panels beside the playfield, composed from the game's own pictures (the ROM set's art), dim
  // beside the playfield, not one picture repeated, and nothing over the game.
  S_.push_back([=, this] {
    set_display([](Settings &s) {
      s.filter = Filter::kOff;
      s.side_panels = SidePanels::kPlain;
    });
    std::vector<uint8_t> plain, art;
    int w = 0, h = 0, w2 = 0, h2 = 0;
    bool read = game_picture(plain, w, h);
    set_display([](Settings &s) { s.side_panels = SidePanels::kArt; });
    read = game_picture(art, w2, h2) && read && w == w2 && h == h2;
    const SDL_FRect f = layout_.footprint;
    const SidePanelArt *made = screen_.shown_art();
    size_t game_differ = 0, panel_px = 0;
    double panel_diff = 0;
    std::set<uint32_t> colours;
    std::vector<int> lum_panel, lum_game;
    auto lum = [](const uint8_t *c) { return (c[0] * 299 + c[1] * 587 + c[2] * 114) / 1000; };
    if (read)
      for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
          const size_t i = (static_cast<size_t>(y) * w + x) * 3;
          const bool in_game = x >= f.x && x < f.x + f.w && y >= f.y && y < f.y + f.h;
          if (in_game) {
            game_differ += art[i] != plain[i] || art[i + 1] != plain[i + 1] || art[i + 2] != plain[i + 2];
            if ((x + y) % 3 == 0) lum_game.push_back(lum(&art[i]));
          } else {
            ++panel_px;
            for (int c = 0; c < 3; ++c) panel_diff += std::abs(static_cast<int>(art[i + c]) - static_cast<int>(plain[i + c]));
            if ((x + y) % 5 == 0) colours.insert((art[i] << 16) | (art[i + 1] << 8) | art[i + 2]);
            if ((x + y) % 3 == 0) lum_panel.push_back(lum(&art[i]));
          }
        }
    panel_diff /= static_cast<double>(std::max<size_t>(1, panel_px) * 3);
    // The brightness beside the game against the game's own: the mean, and the brightest 1% (the playfield's
    // explosions and texts; the panels' pale rose).
    auto mean = [](const std::vector<int> &v) {
      double sum = 0;
      for (const int l : v) sum += l;
      return static_cast<float>(sum / static_cast<double>(std::max<size_t>(1, v.size())));
    };
    auto top1 = [](std::vector<int> v) {
      if (v.empty()) return 0;
      const size_t at = v.size() * 99 / 100;
      std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(at), v.end());
      return v[at];
    };
    const float mean_panel = mean(lum_panel), mean_game = mean(lum_game);
    const int top_panel = top1(lum_panel), top_game = top1(lum_game);
    // What the panels show against the ROM's picture they were made from, sampled the way they say they were: over
    // the upper half of each panel (the silhouettes stand lower), clear of the shadow along the playfield, in blocks
    // of 16 x 16 pixels. And the left panel against the right one turned over (the same picture repeated would match).
    float corr = 0, mad = 0, mirror = 0;
    int blocks_n = 0;
    std::string base = made ? made->base : "";
    const auto piece = made ? st_->art_set.pieces.find(made->base) : st_->art_set.pieces.end();
    if (read && made && piece != st_->art_set.pieces.end()) {
      const ArtImage &im = piece->second;
      const int lw = made->left_w, x1 = static_cast<int>(f.x + f.w), shade = static_cast<int>(70.0f * h / 1080.0f);
      std::vector<double> got, want;
      auto block = [&](int sx, int sy, bool right) {
        double g = 0, e = 0;
        for (int y = sy; y < sy + 16; ++y)
          for (int x = sx; x < sx + 16; ++x) {
            const int cx = right ? lw + (x - x1) : x;  // in the composed picture
            const float u = (static_cast<float>(cx) + made->ox + 0.5f) / made->scale - 0.5f;
            const float v = (static_cast<float>(y) + made->oy + 0.5f) / made->scale - 0.5f;
            const int px = std::clamp(static_cast<int>(std::lround(u)), 0, im.w - 1);
            const int py = std::clamp(static_cast<int>(std::lround(v)), 0, im.h - 1);
            const uint32_t p = im.px[static_cast<size_t>(py) * im.w + px];
            const uint8_t c[3] = {static_cast<uint8_t>(p >> 16), static_cast<uint8_t>(p >> 8), static_cast<uint8_t>(p)};
            e += lum(c) * side_panel_dim(*made, cx, y);
            g += lum(&art[(static_cast<size_t>(y) * w + x) * 3]);
          }
        got.push_back(g / 256);
        want.push_back(e / 256);
      };
      const int rows = h / 2 / 16;
      for (int by = 0; by < rows; ++by) {
        for (int bx = 0; (bx + 1) * 16 <= static_cast<int>(f.x) - shade; ++bx) block(bx * 16, by * 16, false);
        for (int bx = 0; x1 + shade + (bx + 1) * 16 <= w; ++bx) block(x1 + shade + bx * 16, by * 16, true);
      }
      blocks_n = static_cast<int>(got.size());
      double mg = 0, mw = 0;
      for (int i = 0; i < blocks_n; ++i) mg += got[i], mw += want[i];
      mg /= std::max(1, blocks_n);
      mw /= std::max(1, blocks_n);
      double sgw = 0, sgg = 0, sww = 0;
      for (int i = 0; i < blocks_n; ++i) {
        sgw += (got[i] - mg) * (want[i] - mw);
        sgg += (got[i] - mg) * (got[i] - mg);
        sww += (want[i] - mw) * (want[i] - mw);
        mad += static_cast<float>(std::abs(got[i] - want[i]));
      }
      corr = sgg > 0 && sww > 0 ? static_cast<float>(sgw / std::sqrt(sgg * sww)) : 0;
      mad /= static_cast<float>(std::max(1, blocks_n));
      // The left panel beside the right one turned over, pixel by pixel from their outer edges.
      const int pw = std::min(static_cast<int>(f.x), w - x1);
      size_t n = 0;
      for (int y = 0; y < h; y += 4)
        for (int x = 0; x < pw; x += 4, ++n) {
          const uint8_t *a = &art[(static_cast<size_t>(y) * w + x) * 3];
          const uint8_t *b = &art[(static_cast<size_t>(y) * w + (w - 1 - x)) * 3];
          for (int c = 0; c < 3; ++c) mirror += static_cast<float>(std::abs(a[c] - b[c]));
        }
      mirror /= static_cast<float>(std::max<size_t>(1, n) * 3);
    }
    const bool disk = settings_on_disk(opt_.data).side_panels == SidePanels::kArt;
    const bool from_rom = made && !base.empty() && blocks_n >= 200 && corr > 0.9f && mad < 10;
    const bool dim = mean_panel < 0.7f * mean_game && top_panel < top_game;
    const bool ok = read && settings_.side_panels == SidePanels::kArt && disk && f.x >= 300 && game_differ == 0 &&
                    panel_diff > 15 && colours.size() > 1000 && from_rom && dim && mirror > 12;
    const std::string note =
        "side panels: art (settings.toml " + std::string(disk ? "holds it" : "does NOT hold it") + "), " +
        std::to_string(static_cast<int>(f.x)) + " px each side of the playfield; " +
        (made ? "composed from the ROM set's " + base + " at " + num(made->scale) + "x both ways" +
                    (made->figures_k ? ", the silhouettes at " + std::to_string(made->figures_k) + "x"
                                     : ", NO silhouettes")
              : std::string("NO art shown")) +
        "; over " + std::to_string(blocks_n) + " blocks of the panels' upper half the picture follows that piece " +
        "(correlation " + num(corr) + ", mean difference " + num(mad) + "); the left panel differs from the right " +
        "turned over by " + num(mirror) + "; brightness beside the game " + num(mean_panel) + " on average against " +
        "the playfield's " + num(mean_game) + ", its brightest 1% from " + std::to_string(top_panel) + " against " +
        std::to_string(top_game) + "; " + std::to_string(colours.size()) + " colours, " +
        num(static_cast<float>(panel_diff)) + " from the plain panels on average; " + std::to_string(game_differ) +
        " pixels of the playfield changed";
    const bool wrote = read && write_png(st_->out / "display-side-art.png", art, w, h);
    step("display-side-art", ok && wrote, "display-side-art.png", note);
    // Back to the defaults for what follows.
    set_display([](Settings &s) {
      const Settings d;
      s.rotation = d.rotation;
      s.scaling = d.scaling;
      s.filter = d.filter;
      s.filter_strength = d.filter_strength;
      s.side_panels = d.side_panels;
    });
    return true;
  });
}

}  // namespace rg
