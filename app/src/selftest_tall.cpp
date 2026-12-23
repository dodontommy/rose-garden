// The upright screen's self-test (the groups `tall`, `tall-blk` and `tall-pink`): a start of a game on a display taller
// than wide (the self-test's canvas set to 1080 x 1920 before anything is drawn), and:
//   tall-pages     every page, dialog, message screen and first-run step in English and Japanese, each entry selected in
//                  turn, every line of words measured (copy_fits): none off the screen, out of its panel or into
//                  another. Pictures in tall-pages/.
//   tall-play      a credit: the game with Full, Compact and no gadgets, each picture against the one without them (the
//                  game's pixels untouched), every gadget whole inside the room above or below the game and none over
//                  it, its words inside it; the marks (fast forward, a casual credit; a replay's and slow play's, in
//                  English and Japanese) inside their strip, covering neither; Full in the bands with a set that has
//                  room; every gadget the game has asked for in one band of a display with room for one row (1080 x
//                  1800): the first in order shown, the plan saying the rest are left out; the sisters' silhouettes in
//                  the band below only while no gadget stands there.
//   tall-gadget-sizes  the gadgets at their fullest with a boss up, Full and Compact, at 1080 x 1920, 1440 x 2560 and
//                  800 x 1280, and with whole-number scaling: placed, centred, sized and kept apart as they should be.
//                  Pictures tall-gadgets-*.png.
//   tall-rotated   (Ibara's start) the picture turned a quarter: across the screen's width, turned right, no gadget.
//   tall-sizes     (Ibara's start) the main pages and the game at 2160 x 3840 and at 800 x 1280, measured the same way.
//   tall-resize    (Ibara's start) a wide display made upright and back, in a menu and in play, across the square: laid
//                  out again at once, the page, its tab and its entry kept.
// The other games' groups run tall-pages, tall-play and tall-gadget-sizes in their looks (their steps named tall-blk-*
// and tall-pink-*).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>

#include "app.h"
#include "ink_log.h"
#include "png.h"
#include "replay.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"

namespace rg {
namespace {

using selftest::ink_problems;
using selftest::push_key;

struct TallProbe {
  std::vector<uint8_t> off;  // the game with no gadgets, the picture the others are held against
  int w = 0, h = 0;
  std::string play_note;
  bool play_ok = true;
};

const char *prefix(int phase) {
  return phase == kTallBlkSelftestPhase ? "tall-blk-" : phase == kTallPinkSelftestPhase ? "tall-pink-" : "tall-";
}

std::string rect_text(const SDL_FRect &r) {
  char b[96];
  std::snprintf(b, sizeof b, "%.0fx%.0f at %.0f,%.0f", r.w, r.h, r.x, r.y);
  return b;
}

bool overlaps(const SDL_FRect &a, const SDL_FRect &b) {
  SDL_FRect both{};
  return SDL_GetRectIntersectionFloat(&a, &b, &both) && both.w > 0.5f && both.h > 0.5f;
}

bool inside(const SDL_FRect &a, const SDL_FRect &in) {
  return a.x >= in.x - 0.5f && a.y >= in.y - 0.5f && a.x + a.w <= in.x + in.w + 0.5f && a.y + a.h <= in.y + in.h + 0.5f;
}

size_t changed_in(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, int w, int h, const SDL_FRect &r) {
  size_t n = 0;
  const int x0 = std::max(0, static_cast<int>(r.x)), y0 = std::max(0, static_cast<int>(r.y));
  const int x1 = std::min(w, static_cast<int>(r.x + r.w)), y1 = std::min(h, static_cast<int>(r.y + r.h));
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) {
      const size_t i = (static_cast<size_t>(y) * w + x) * 3;
      n += a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2];
    }
  return n;
}

}  // namespace

void tall_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase) {
  std::error_code ec;
  const bool ibara = phase == kTallSelftestPhase;
  const char *id = phase == kTallBlkSelftestPhase ? "ibarablk" : phase == kTallPinkSelftestPhase ? "pinkswts" : "ibara";
  const std::string pre = prefix(phase);
  std::vector<std::string> steps = {pre + "pages", pre + "play", pre + "gadget-sizes"};
  if (ibara) steps.insert(steps.end(), {"tall-rotated", "tall-sizes", "tall-resize"});
  Options o = options;
  if (!ibara) {
    const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
    const std::filesystem::path zip =
        roms && *roms ? path_from_utf8(roms) / (std::string(game_by_id(id)->mame_set) + ".zip") : std::filesystem::path();
    if (zip.empty() || !std::filesystem::is_regular_file(zip, ec)) {
      for (const std::string &s : steps)
        log.steps.push_back({s, true, "",
                             zip.empty() ? "skipped: ROSEGARDEN_SELFTEST_ROMS is not set, so no set of this game is known"
                                         : "skipped: there is no " + path_to_utf8(zip.filename()) + " in " + roms});
      return;
    }
    o.game.reset();
    o.play = id;
    o.roms = {{id, zip}};
  } else if (!options.game) {
    for (const std::string &s : steps) log.steps.push_back({s, false, "", "no ROM set given"});
    return;
  }
  // A folder of its own with the game's art (cut by the group before it), the guide done.
  const std::filesystem::path d = options.data / ("selftest-" + pre.substr(0, pre.size() - 1));
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(game_dir(d, id) / "cache", ec);
  const std::filesystem::path from =
      ibara ? first : options.data / (phase == kTallBlkSelftestPhase ? "selftest-blk" : "selftest-pink");
  for (const auto &f : std::filesystem::directory_iterator(game_dir(from, id) / "cache", ec))
    std::filesystem::copy_file(f.path(), game_dir(d, id) / "cache" / f.path().filename(), ec);
  Settings set;
  set.first_run_done = true;
  save_settings(d, set);
  o.selftest_phase = phase;
  o.log = &log;
  o.data = d;
  const size_t before = log.steps.size();
  {
    App app(std::move(o));
    app.run();
  }
  for (const std::string &s : steps) {
    bool seen = false;
    for (size_t i = before; i < log.steps.size(); ++i) seen = seen || log.steps[i].name == s;
    if (!seen) log.steps.push_back({s, false, "", "its start ended before this step"});
  }
}

void App::add_tall_steps() {
  auto &S_ = st_->script;
  const int phase = opt_.selftest_phase;
  const bool ibara = phase == kTallSelftestPhase;
  const std::string pre = prefix(phase);
  auto probe = std::make_shared<TallProbe>();
  // The display stands upright from the first picture on.
  test_canvas_ = {1080, 1920};
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto key_down = [this](SDL_Scancode sc, bool down) {
    return [this, sc, down] {
      push_key(window_, sc, down);
      return true;
    };
  };
  auto art_ready = [this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  };
  // Rendered with the words measured; the canvas read back. Returns the words' boxes.
  auto measured = [this](std::vector<uint8_t> &rgb, int &w, int &h) {
    render();
    if (screen_.art_pending()) {
      screen_.finish_art(renderer_);
      render();
    }
    InkLog &log = ink_log();
    log.boxes.clear();
    log.regions.clear();
    log.on = true;
    render();
    log.on = false;
    std::vector<InkBox> boxes = std::move(log.boxes);
    log.boxes.clear();
    if (!read_canvas(rgb, w, h)) rgb.clear();
    present();
    return boxes;
  };

  S_.push_back(art_ready);
  S_.push_back(wait(70));

  // tall-pages: every page in both languages, measured.
  S_.push_back([=, this] {
    std::string note;
    const bool ok = copy_fits(pre + "pages.png", note, pre + "pages");
    step(pre + "pages", ok && canvas_w_ == 1080 && canvas_h_ == 1920, pre + "pages.png",
         "on a 1080 x 1920 display: " + note);
    return true;
  });

  // tall-play: a credit, the gadgets measured over it.
  S_.push_back([this] {
    ui_->open(Page::kTitle);
    return true;
  });
  S_.push_back(wait(10));
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  S_.push_back([this] {
    if (ui_->page() != Page::kTitle) return false;
    ui_->set_selection(Page::kTitle, 0);  // Play
    push_key(window_, SDL_SCANCODE_RETURN, true);
    push_key(window_, SDL_SCANCODE_RETURN, false);
    return true;
  });
  S_.push_back([this] { return mode_ == Mode::kGame || st_->stage_frames > 300; });
  S_.push_back(wait(20));
  S_.push_back(key_down(SDL_SCANCODE_5, true));  // a coin
  S_.push_back(wait(6));
  S_.push_back(key_down(SDL_SCANCODE_5, false));
  S_.push_back(wait(90));
  S_.push_back(key_down(SDL_SCANCODE_1, true));  // Start
  S_.push_back(wait(6));
  S_.push_back(key_down(SDL_SCANCODE_1, false));
  S_.push_back(wait(420));
  S_.push_back([=, this] {
    TallProbe &p = *probe;
    const Settings keep = settings_;
    const ScreenLayout l = layout_screen(settings_, canvas_w_, canvas_h_);
    const SDL_FRect screen{0, 0, static_cast<float>(canvas_w_), static_cast<float>(canvas_h_)};
    if (mode_ != Mode::kGame || !l.bands) {
      p.play_ok = false;
      p.play_note += std::string(mode_ != Mode::kGame ? "NOT in play; " : "") +
                     (l.bands ? "" : "the layout has NO room above and below the game; ");
    }
    p.play_note += "the game " + rect_text(l.footprint) + ", room above " + rect_text(l.band[0]) + ", below " +
                   rect_text(l.band[1]) + "; ";
    settings_.gadget_layout = GadgetLayout::kOff;
    measured(p.off, p.w, p.h);
    const char *names[] = {"full", "compact", "off"};
    const GadgetLayout lays[] = {GadgetLayout::kFull, GadgetLayout::kCompact, GadgetLayout::kOff};
    for (int k = 0; k < 3; ++k) {
      settings_ = keep;
      settings_.gadget_layout = lays[k];
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      const std::vector<InkBox> boxes = measured(rgb, w, h);
      const GadgetPlan plan = gadgets_.last_plan();
      int shown = 0;
      std::vector<std::string> wrong;
      const auto all = plan.boxes();
      for (size_t i = 0; i < all.size(); ++i) {
        const SDL_FRect &b = all[i];
        if (b.w <= 0) continue;
        ++shown;
        if (overlaps(b, l.footprint)) wrong.push_back("a gadget " + rect_text(b) + " OVER the game");
        if (!inside(b, l.band[0]) && !inside(b, l.band[1])) wrong.push_back("a gadget " + rect_text(b) + " NOT inside a band");
        for (size_t j = 0; j < i; ++j)
          if (all[j].w > 0 && overlaps(b, all[j])) wrong.push_back("two gadgets overlap at " + rect_text(b));
      }
      for (const InkBox &b : boxes)
        if (overlaps(b.ink, l.footprint)) wrong.push_back("\"" + b.text + "\" OVER the game");
      for (const std::string &q : ink_problems(boxes, w, h)) wrong.push_back(q);
      const bool read = !rgb.empty() && rgb.size() == p.off.size();
      const size_t game_changed = read ? changed_in(p.off, rgb, w, h, l.footprint) : 1;
      if (game_changed) wrong.push_back(std::to_string(game_changed) + " of the game's pixels CHANGED by them");
      const bool want_shown = lays[k] != GadgetLayout::kOff;
      if (want_shown != (shown > 0)) wrong.push_back(want_shown ? "NONE shown" : "some shown with the layout off");
      if (want_shown && !plan.bands) wrong.push_back("NOT planned above and below");
      const std::string file = pre + "play-" + names[k] + ".png";
      const bool wrote = read && write_png(st_->out / file, rgb, w, h);
      p.play_ok = p.play_ok && wrong.empty() && wrote && inside(l.footprint, screen);
      p.play_note += std::string(names[k]) + ": " + std::to_string(shown) + " gadgets shown" +
                     (want_shown ? std::string(" (") + (plan.layout == GadgetLayout::kFull ? "full" : "compact") +
                                       (plan.crowded ? ", crowded" : "") + ", scale " + std::to_string(plan.u).substr(0, 4) + ")"
                                 : "") +
                     ", " + std::to_string(boxes.size()) + " lines of words";
      for (size_t i = 0; i < wrong.size() && i < 6; ++i) p.play_note += (i ? "; " : ": ") + wrong[i];
      p.play_note += "; ";
    }
    settings_ = keep;
    return true;
  });
  // The marks over play: fast forward and a casual credit, where they cover neither the game nor a gadget.
  S_.push_back([=, this] {
    TallProbe &p = *probe;
    const bool keep_fast = fast_, keep_casual = rec_.casual;
    fast_ = true;
    rec_.casual = true;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const std::vector<InkBox> boxes = measured(rgb, w, h);
    fast_ = keep_fast;
    rec_.casual = keep_casual;
    const ScreenLayout l = layout_screen(settings_, canvas_w_, canvas_h_);
    const GadgetPlan plan = gadgets_.last_plan();
    const MarksPlace m = marks_place(settings_, canvas_w_, canvas_h_, game_ ? gadget_set(game_->id) : 0);
    std::vector<std::string> wrong;
    int marks = 0;
    for (const InkBox &b : boxes) {
      if (b.region != "the marks' strip") continue;
      ++marks;
      if (overlaps(b.ink, l.footprint)) wrong.push_back("the mark \"" + b.text + "\" OVER the game");
      for (const SDL_FRect &g : plan.boxes())
        if (g.w > 0 && overlaps(b.ink, g)) wrong.push_back("the mark \"" + b.text + "\" OVER a gadget");
    }
    for (const SDL_FRect &g : plan.boxes())
      if (g.w > 0 && overlaps(g, m.strip)) wrong.push_back("a gadget " + rect_text(g) + " in the marks' strip");
    for (const std::string &q : ink_problems(boxes, w, h)) wrong.push_back(q);
    if (marks < 2) wrong.push_back("the marks NOT seen in their strip");
    const std::string file = pre + "play-marks.png";
    const bool wrote = !rgb.empty() && write_png(st_->out / file, rgb, w, h);
    p.play_ok = p.play_ok && wrong.empty() && wrote && m.bands;
    p.play_note += "the marks: " + std::to_string(marks) + " lines in their strip " + rect_text(m.strip);
    for (size_t i = 0; i < wrong.size() && i < 6; ++i) p.play_note += (i ? "; " : ": ") + wrong[i];
    p.play_note += "; ";
    return true;
  });
  // A replay's mark (its title, the day and hour it was recorded, how far it has played, the key that speeds it) and
  // play slowed under it, in English and Japanese: every word inside the strip, the screen, clear of game and gadgets.
  S_.push_back([=, this] {
    TallProbe &p = *probe;
    const std::string keep_lang = language();
    const bool keep_fast = fast_, keep_casual = rec_.casual, keep_slow = slow_, keep_step = stepping_;
    fast_ = slow_ = stepping_ = rec_.casual = false;
    marks_held_ = true;  // the gadgets laid out as while the marks drawn by hand below show
    const ScreenLayout l = layout_screen(settings_, canvas_w_, canvas_h_);
    const MarksPlace m = marks_place(settings_, canvas_w_, canvas_h_, game_ ? gadget_set(game_->id) : 0);
    const SDL_FRect screen{0, 0, static_cast<float>(canvas_w_), static_cast<float>(canvas_h_)};
    std::vector<std::string> wrong;
    int marks = 0;
    bool wrote = true;
    for (const char *lang : {"en", "ja"}) {
      set_language(lang);
      render();
      if (screen_.art_pending()) {
        screen_.finish_art(renderer_);
        render();
      }
      InkLog &log = ink_log();
      log.boxes.clear();
      log.regions.clear();
      log.on = true;
      render();
      UiState s = ui_state();
      s.replay = true;
      s.replay_when = shown_time("2026-12-23T11:34:00");
      s.replay_progress = 0.4f;
      s.fast = false;
      s.slow = true;
      ui_->draw_play_marks(s, canvas_w_, canvas_h_, ui_now());
      log.on = false;
      const std::vector<InkBox> boxes = std::move(log.boxes);
      log.boxes.clear();
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      if (!read_canvas(rgb, w, h)) rgb.clear();
      present();
      const GadgetPlan plan = gadgets_.last_plan();
      int here = 0;
      bool date = false;
      for (const InkBox &b : boxes) {
        if (b.region != "the marks' strip") continue;
        ++here;
        date = date || b.text.find(s.replay_when.substr(0, s.replay_when.find("  "))) != std::string::npos;
        if (!inside(b.ink, m.strip) || !inside(b.ink, screen))
          wrong.push_back(std::string(lang) + ": the mark \"" + b.text + "\" " + rect_text(b.ink) + " OUT of the strip");
        if (overlaps(b.ink, l.footprint)) wrong.push_back(std::string(lang) + ": the mark \"" + b.text + "\" OVER the game");
        for (const SDL_FRect &g : plan.boxes())
          if (g.w > 0 && overlaps(b.ink, g)) wrong.push_back(std::string(lang) + ": the mark \"" + b.text + "\" OVER a gadget");
      }
      for (const std::string &q : ink_problems(boxes, w, h)) wrong.push_back(std::string(lang) + ": " + q);
      if (here < 4) wrong.push_back(std::string(lang) + ": the replay's and the slow play's marks NOT all seen");
      if (!date) wrong.push_back(std::string(lang) + ": the day the replay was recorded NOT shown");
      marks += here;
      wrote = wrote && !rgb.empty() &&
              write_png(st_->out / (pre + "play-replay-mark-" + lang + ".png"), rgb, w, h);
    }
    set_language(keep_lang);
    marks_held_ = false;
    fast_ = keep_fast;
    rec_.casual = keep_casual;
    slow_ = keep_slow;
    stepping_ = keep_step;
    p.play_ok = p.play_ok && wrong.empty() && wrote;
    p.play_note += "a replay's mark and slow play's, in English and Japanese: " + std::to_string(marks) +
                   " lines in the strip";
    for (size_t i = 0; i < wrong.size() && i < 6; ++i) p.play_note += (i ? "; " : ": ") + wrong[i];
    p.play_note += "; ";
    return true;
  });
  // The play gadgets this game has, in today's order (GadgetPlan::boxes after the speed meter and the input display).
  const uint32_t kOrder[] = {kRankGadget,  kPowerGadget,  kMedalGadget, kLivesGadget, kItemsGadget,
                             kBombsGadget, kShieldGadget, kBossGadget,  kPaceGadget};
  auto places = [](Settings &s) {
    return std::array<GadgetPlace *, 9>{&s.gadget_rank,  &s.gadget_power,  &s.gadget_medal, &s.gadget_lives, &s.gadget_items,
                                        &s.gadget_bombs, &s.gadget_shield, &s.gadget_boss,  &s.gadget_pace};
  };
  // Full in the bands: the speed meter and the input display above, the game's first two play gadgets below; all
  // shown Full, whole inside their bands, the game's pixels untouched, the silhouettes out of the band below.
  S_.push_back([=, this] {
    TallProbe &p = *probe;
    Settings full = settings_;
    full.gadget_layout = GadgetLayout::kFull;
    full.gadget_speed = full.gadget_inputs = true;
    full.gadget_speed_side = full.gadget_inputs_side = 0;
    const uint32_t has = game_ ? gadget_set(game_->id) : 0;
    int asked = 2, below = 0;
    const auto at = places(full);
    for (size_t i = 0; i < at.size(); ++i) {
      const bool on = (has & kOrder[i]) && below < 2;
      *at[i] = on ? GadgetPlace::kRight : GadgetPlace::kOff;
      below += on ? 1 : 0;
    }
    asked += below;
    const Settings keep = settings_;
    // The same frame without them, to hold this one against.
    settings_ = full;
    settings_.gadget_layout = GadgetLayout::kOff;
    std::vector<uint8_t> off;
    int ow = 0, oh = 0;
    measured(off, ow, oh);
    settings_ = full;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const std::vector<InkBox> boxes = measured(rgb, w, h);
    const GadgetPlan plan = gadgets_.last_plan();
    const bool figures = screen_.figures_shown();
    settings_ = keep;
    const ScreenLayout l = layout_screen(full, canvas_w_, canvas_h_);
    std::vector<std::string> wrong;
    int shown = 0;
    for (const SDL_FRect &b : plan.boxes()) {
      if (b.w <= 0) continue;
      ++shown;
      if (!inside(b, l.band[0]) && !inside(b, l.band[1])) wrong.push_back("a gadget " + rect_text(b) + " NOT inside a band");
      if (overlaps(b, l.footprint)) wrong.push_back("a gadget OVER the game");
    }
    for (const std::string &q : ink_problems(boxes, w, h)) wrong.push_back(q);
    if (plan.layout != GadgetLayout::kFull || plan.fell_back) wrong.push_back("NOT shown Full");
    if (shown != asked) wrong.push_back(std::to_string(shown) + " of " + std::to_string(asked) + " shown");
    if (below > 0 && figures) wrong.push_back("the silhouettes shown BEHIND the gadgets below");
    const bool read = !rgb.empty() && rgb.size() == off.size();
    const size_t game_changed = read ? changed_in(off, rgb, w, h, l.footprint) : 1;
    if (game_changed) wrong.push_back(std::to_string(game_changed) + " of the game's pixels CHANGED by them");
    const bool wrote = read && write_png(st_->out / (pre + "play-full-bands.png"), rgb, w, h);
    p.play_ok = p.play_ok && wrong.empty() && wrote;
    p.play_note += "Full with " + std::to_string(asked) + " (2 above, " + std::to_string(below) + " below): " +
                   std::to_string(shown) + " shown, scale " + std::to_string(plan.u).substr(0, 4);
    for (size_t i = 0; i < wrong.size() && i < 6; ++i) p.play_note += (i ? "; " : ": ") + wrong[i];
    p.play_note += "; ";
    return true;
  });
  // Every gadget this game has, in the band above, on a display whose bands hold one row (1080 x 1800): those that
  // fit, the first in today's order; the plan, and so the Gadgets page, saying the rest are left out.
  S_.push_back([=, this] {
    TallProbe &p = *probe;
    Settings crowd = settings_;
    crowd.gadget_layout = GadgetLayout::kFull;
    crowd.gadget_speed = crowd.gadget_inputs = true;
    crowd.gadget_speed_side = crowd.gadget_inputs_side = 0;
    for (GadgetPlace *g : places(crowd)) *g = GadgetPlace::kLeft;
    const Settings keep = settings_;
    settings_ = crowd;
    test_canvas_ = {1080, 1800};
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const std::vector<InkBox> boxes = measured(rgb, w, h);
    const GadgetPlan plan = gadgets_.last_plan();
    const ScreenLayout l = layout_screen(crowd, canvas_w_, canvas_h_);
    settings_ = keep;
    test_canvas_ = {1080, 1920};
    const uint32_t has = game_ ? gadget_set(game_->id) : 0;
    const auto all = plan.boxes();
    int asked = 0, shown = 0;
    bool in_order = true, gap = false;
    for (size_t i = 0; i < all.size(); ++i) {
      if (i >= 2 && !(has & kOrder[i - 2])) continue;
      ++asked;
      const bool here = all[i].w > 0;
      in_order = in_order && !(here && gap);
      gap = gap || !here;
    }
    std::vector<std::string> wrong;
    for (const SDL_FRect &b : all) {
      if (b.w <= 0) continue;
      ++shown;
      if (!inside(b, l.band[0])) wrong.push_back("a gadget " + rect_text(b) + " NOT inside the band above");
      if (overlaps(b, l.footprint)) wrong.push_back("a gadget OVER the game");
    }
    for (const std::string &q : ink_problems(boxes, w, h)) wrong.push_back(q);
    if (!l.bands) wrong.push_back("NO bands on 1080 x 1800");
    if (shown == 0) wrong.push_back("NONE shown");
    if (shown >= asked) wrong.push_back("all " + std::to_string(asked) + " shown: the band was NOT crowded");
    if (!plan.crowded) wrong.push_back("some left out and the plan does NOT say so");
    if (!in_order) wrong.push_back("those shown are NOT the first in order");
    const bool wrote = !rgb.empty() && write_png(st_->out / (pre + "play-crowded.png"), rgb, w, h);
    p.play_ok = p.play_ok && wrong.empty() && wrote;
    p.play_note += "all " + std::to_string(asked) + " gadgets above on 1080 x 1800: " + std::to_string(shown) +
                   " shown" + (plan.crowded ? ", the first in order, the rest left out and the plan saying so" : "");
    for (size_t i = 0; i < wrong.size() && i < 6; ++i) p.play_note += (i ? "; " : ": ") + wrong[i];
    p.play_note += "; ";
    return true;
  });
  // The silhouettes in the band below while no gadget stands there (all gadgets above).
  S_.push_back([=, this] {
    TallProbe &p = *probe;
    Settings above = settings_;
    above.gadget_speed_side = above.gadget_inputs_side = 0;
    for (GadgetPlace *g : places(above))
      if (*g == GadgetPlace::kRight) *g = GadgetPlace::kLeft;
    const Settings keep = settings_;
    settings_ = above;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    measured(rgb, w, h);
    const GadgetPlan plan = gadgets_.last_plan();
    const bool figures = screen_.figures_shown();
    const SidePanelArt *art = screen_.shown_art();
    settings_ = keep;
    bool below = false;
    for (const SDL_FRect &b : plan.boxes()) below = below || (b.w > 0 && b.y >= layout_.band[1].y);
    const bool can = art && art->figures_k > 0;
    const bool ok = !below && (!can || figures);
    p.play_ok = p.play_ok && ok;
    p.play_note += std::string("every gadget above: ") + (below ? "one still BELOW" : "the band below free") +
                   (can ? (figures ? ", the silhouettes standing in it" : ", the silhouettes NOT shown in it")
                        : ", (no silhouettes in this set's art)");
    if (!rgb.empty()) write_png(st_->out / (pre + "play-figures.png"), rgb, w, h);
    step(pre + "play", p.play_ok, pre + "play-full.png", p.play_note);
    return true;
  });
  // tall-gadget-sizes: the gadgets as the settings have them first (every one the game has, the speed meter and the
  // rank or its stand-in above, the rest below), each at its fullest and a boss up, Full and Compact, on upright
  // displays of three sizes and with whole-number scaling: all shown, inside their bands, clear of the game and of
  // each other, their words inside them; each row centred on the game; the marks' place clear of every gadget and the
  // game; Full as tiles where the room allows, those that matter most in play wider, every word at twice the game's
  // letters at the least; Compact smaller than Full; whole-number scaling, which leaves more room, larger than fit.
  S_.push_back([=, this] {
    const Settings keep = settings_;
    const PlayReading real = gadgets_.play();
    const bool pink = game_ && std::string_view(game_->id) == "pinkswts";
    const uint32_t has = game_ ? gadget_set(game_->id) : 0;
    PlayReading r = real;
    r.in_play = true;
    r.power = 5, r.power_count = 5, r.power_need = 6;
    r.medal_step = 18, r.medal_value = 10000, r.medals_out = 12;
    r.bombs = 4, r.pieces = 39;
    r.lives = 6, r.hits = 0, r.extend_next = pink;
    r.charge = 127, r.ship_speed = 3;
    r.rank_raw = 0x10, r.rank_top = 0xE00000;
    r.drop_place = 24;
    r.next_codes = pink ? std::vector<uint8_t>{6, 1, 3, 0, 3, 0} : std::vector<uint8_t>{3, 13, 4, 0, 3, 0};
    std::vector<BossWatch::Part> parts;
    for (int i = 0; i < 6; ++i) parts.push_back({i, 1, 0x2d, 10000, 25 - 3 * i, 25});
    gadgets_.boss().show_for_test(BossWatch::State::kHere, {20, 1, 0x2d, 100000, 320, 500}, parts, 84 * 60 + 37);
    gadgets_.pace().show_for_test(-1234560, 98765430);
    int asked = 2;
    for (uint32_t b = has; b; b &= b - 1) ++asked;
    // The game's letters' capitals at their own size: every word of a gadget in Full stands at twice it at the least.
    const GameType &gt = art_.type();
    const float cap = gt.ok(Face::kSmall) ? static_cast<float>(gt.baseline(Face::kSmall) - gt.cap_top(Face::kSmall)) : 0;
    struct Size {
      SDL_Point px;
      Scaling scaling;
      const char *tag;
    };
    const Size sizes[] = {{{1080, 1920}, Scaling::kFit, "1080x1920"},
                          {{1440, 2560}, Scaling::kFit, "1440x2560"},
                          {{800, 1280}, Scaling::kFit, "800x1280"},
                          {{1080, 1920}, Scaling::kInteger, "1080x1920-whole"}};
    std::vector<std::string> wrong;
    std::string note;
    float fit_u[2] = {0, 0}, fit_area = 0;
    for (const Size &sz : sizes) {
      float area[2] = {0, 0};
      for (const GadgetLayout lay : {GadgetLayout::kFull, GadgetLayout::kCompact}) {
        const bool full = lay == GadgetLayout::kFull;
        const std::string tag = std::string(sz.tag) + (full ? " Full" : " Compact");
        settings_ = keep;
        settings_.scaling = sz.scaling;
        settings_.gadget_layout = lay;
        test_canvas_ = sz.px;
        gadgets_.show_for_test(r);
        std::vector<uint8_t> rgb;
        int w = 0, h = 0;
        const std::vector<InkBox> boxes = measured(rgb, w, h);
        const GadgetPlan plan = gadgets_.last_plan();
        const ScreenLayout l = layout_screen(settings_, w, h);
        const auto all = plan.boxes();
        int shown = 0;
        for (size_t i = 0; i < all.size(); ++i) {
          const SDL_FRect &b = all[i];
          if (b.w <= 0) continue;
          ++shown;
          area[full ? 0 : 1] += b.w * b.h;
          if (overlaps(b, l.footprint)) wrong.push_back(tag + ": a gadget " + rect_text(b) + " OVER the game");
          if (!inside(b, l.band[0]) && !inside(b, l.band[1])) wrong.push_back(tag + ": a gadget " + rect_text(b) + " NOT inside a band");
          for (size_t j = 0; j < i; ++j)
            if (all[j].w > 0 && overlaps(b, all[j])) wrong.push_back(tag + ": two gadgets overlap at " + rect_text(b));
          // Its row: those beside it at its height. The row's ends as far from the game's middle on either side.
          float x0 = b.x, x1 = b.x + b.w;
          for (const SDL_FRect &o : all)
            if (o.w > 0 && std::abs(o.y - b.y) < 0.5f) x0 = std::min(x0, o.x), x1 = std::max(x1, o.x + o.w);
          const float mid = l.footprint.x + l.footprint.w / 2;
          if (std::abs((x0 + x1) / 2 - mid) > 1.5f)
            wrong.push_back(tag + ": a row " + std::to_string(static_cast<int>(x0)) + " to " + std::to_string(static_cast<int>(x1)) +
                            " NOT centred on the game");
        }
        if (shown != asked || plan.crowded) wrong.push_back(tag + ": " + std::to_string(shown) + " of " + std::to_string(asked) + " shown");
        if (!plan.bands) wrong.push_back(tag + ": NOT laid out above and below");
        // While a mark shows: the same look, every gadget whole, the marks' place clear of all and of the game, no
        // band larger than without it; without one, nothing kept for it (no band smaller than with it).
        const GadgetPlan with = plan_gadgets(settings_, w, h, 1, has, true);
        if (with.marks.w <= 0 || overlaps(with.marks, l.footprint) || (!inside(with.marks, l.band[0]) && !inside(with.marks, l.band[1])))
          wrong.push_back(tag + ": the marks' place " + rect_text(with.marks) + " NOT inside a band");
        if (with.tiles != plan.tiles || with.layout != plan.layout || with.crowded != plan.crowded)
          wrong.push_back(tag + ": a mark CHANGES the gadgets' look");
        int with_shown = 0;
        for (const SDL_FRect &b : with.boxes()) {
          if (b.w <= 0) continue;
          ++with_shown;
          if (overlaps(b, with.marks)) wrong.push_back(tag + ": a gadget " + rect_text(b) + " in the marks' place");
          if (overlaps(b, l.footprint) || (!inside(b, l.band[0]) && !inside(b, l.band[1])))
            wrong.push_back(tag + ": with a mark, a gadget " + rect_text(b) + " NOT inside a band");
        }
        if (with_shown != shown) wrong.push_back(tag + ": with a mark " + std::to_string(with_shown) + " shown");
        for (int side = 0; side < 2; ++side)
          if (with.band_u[side] > plan.band_u[side] + 1e-3f) wrong.push_back(tag + ": a band SMALLER without a mark than with one");
        for (const std::string &q : ink_problems(boxes, w, h)) wrong.push_back(tag + ": " + q);
        // Full where the bands are deep enough for tiles: they are, the wider those that matter most, and their words
        // large; whole-number scaling as large as fit's at the least.
        const bool roomy = sz.px.x >= 1080;
        if (full && roomy) {
          if (!plan.tiles) wrong.push_back(tag + ": NOT as tiles");
          const SDL_FRect *most[] = {&plan.rank, &plan.power, &plan.items, &plan.bombs, &plan.shield, &plan.boss};
          const SDL_FRect *less[] = {&plan.speed, &plan.inputs, &plan.medal, &plan.lives, &plan.pace};
          // In the same band (each band has its own scale: with whole-number scaling the one with room across grows).
          for (const SDL_FRect *a : most)
            for (const SDL_FRect *b : less)
              if (a->w > 0 && b->w > 0 && inside(*a, l.band[0]) == inside(*b, l.band[0]) && a->w <= b->w)
                wrong.push_back(tag + ": a gadget that matters most NOT wider than one looked up beside it");
          int small = 0;
          std::string first;
          for (const InkBox &b : boxes) {
            if (b.region.size() < 7 || b.region.compare(b.region.size() - 7, 7, " gadget") != 0) continue;
            if (std::none_of(b.text.begin(), b.text.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }))
              continue;
            if (cap > 0 && b.ink.h < 2 * cap - 0.5f && !small++) first = "\"" + b.text + "\" in " + b.region;
          }
          if (small) wrong.push_back(tag + ": " + std::to_string(small) + " words smaller than twice the letters, " + first);
          bool larger = false;
          for (int side = 0; side < 2; ++side) {
            if (sz.scaling == Scaling::kFit && sz.px.x == 1080) fit_u[side] = plan.band_u[side];
            if (sz.scaling == Scaling::kInteger && plan.band_u[side] + 1e-3f < fit_u[side])
              wrong.push_back(tag + ": a band SMALLER with whole-number scaling than fitted");
            larger = larger || plan.band_u[side] > fit_u[side] * 1.1f;
          }
          // Its bands a third deeper: the row with room across (the one above, three wide) larger, not only taller.
          if (sz.scaling == Scaling::kInteger && !larger) wrong.push_back(tag + ": NO band larger with whole-number scaling than fitted");
          if (sz.scaling == Scaling::kFit && sz.px.x == 1080) fit_area = area[0];
          if (sz.scaling == Scaling::kInteger && area[0] <= fit_area * 1.05f)
            wrong.push_back(tag + ": the gadgets take NO more room with whole-number scaling than fitted");
        }
        if (!full && area[1] >= area[0]) wrong.push_back(tag + ": NOT smaller than Full");
        char scales[64];
        std::snprintf(scales, sizeof scales, " %.2f above, %.2f below", plan.band_u[0], plan.band_u[1]);
        note += tag + ": " + std::to_string(shown) + (plan.tiles ? " tiles" : full && !plan.fell_back ? " panels" : " compact") + scales +
                ", " + std::to_string(boxes.size()) + " lines; ";
        const std::string file = pre + "gadgets-" + sz.tag + (full ? "-full.png" : "-compact.png");
        if (rgb.empty() || !write_png(st_->out / file, rgb, w, h)) wrong.push_back(tag + ": its picture NOT written");
      }
    }
    // Four above and four below on 1080 x 1920, Full: tiles still, and with a mark too (one row narrower).
    {
      Settings four = keep;
      four.gadget_layout = GadgetLayout::kFull;
      four.scaling = Scaling::kFit;
      four.gadget_speed = four.gadget_inputs = true;
      four.gadget_speed_side = four.gadget_inputs_side = 0;
      const auto at = places(four);
      int above = 2;
      for (size_t i = 0; i < at.size(); ++i) {
        if (!(has & kOrder[i])) continue;
        *at[i] = above < 4 ? GadgetPlace::kLeft : GadgetPlace::kRight;
        ++above;
      }
      for (const bool mark : {false, true}) {
        const GadgetPlan q = plan_gadgets(four, 1080, 1920, 1, has, mark);
        int n = 0;
        for (const SDL_FRect &b : q.boxes()) n += b.w > 0;
        const std::string tag = std::string("four above, four below") + (mark ? ", a mark showing" : "");
        if (!q.tiles || q.fell_back || q.crowded || n != asked) wrong.push_back(tag + ": NOT all as tiles");
        if (mark && q.marks.w <= 0) wrong.push_back(tag + ": the marks given NO place");
        char scales[96];
        std::snprintf(scales, sizeof scales, "%s: %d tiles %.2f above, %.2f below; ", tag.c_str(), n, q.band_u[0], q.band_u[1]);
        note += scales;
      }
    }
    gadgets_.show_for_test(real);
    gadgets_.boss().reset();
    settings_ = keep;
    test_canvas_ = {1080, 1920};
    for (size_t i = 0; i < wrong.size() && i < 8; ++i) note += (i ? "; " : "PROBLEMS: ") + wrong[i];
    step(pre + "gadget-sizes", wrong.empty(), pre + "gadgets-1080x1920-full.png", note);
    return true;
  });

  if (ibara) {
    // tall-rotated: turned a quarter clockwise, the picture across the screen's width.
    S_.push_back([=, this] {
      const Settings keep = settings_;
      settings_.rotation = 90;
      settings_.scaling = Scaling::kFit;
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      const std::vector<InkBox> boxes = measured(rgb, w, h);
      const GadgetPlan plan = gadgets_.last_plan();
      const SDL_FRect f = layout_.footprint;
      settings_ = keep;
      const bool read = !rgb.empty();
      const float e90 = read ? picture_error(rgb, w, f, 90) : 1e9f, e270 = read ? picture_error(rgb, w, f, 270) : 0;
      const bool across = static_cast<int>(f.w) >= w - 2 && f.y >= 0 && f.y + f.h <= static_cast<float>(h);
      const bool ok = read && across && e90 < 6 && e90 * 3 < e270 && plan.off == GadgetPlan::Off::kRotated &&
                      ink_problems(boxes, w, h).empty();
      const bool wrote = read && write_png(st_->out / "tall-rotated.png", rgb, w, h);
      char e[64];
      std::snprintf(e, sizeof e, "%.2f (turned the other way: %.2f)", e90, e270);
      step("tall-rotated", ok && wrote, "tall-rotated.png",
           "rotation 90 on a 1080 x 1920 display: the picture " + rect_text(f) +
               (across ? ", the screen's whole width" : ", NOT across the width") +
               "; it differs from the board's picture turned clockwise by " + e + "; the gadgets " +
               (plan.off == GadgetPlan::Off::kRotated ? "off as turned" : "NOT off"));
      return true;
    });
    // tall-sizes: the main pages and the game at two more upright sizes.
    S_.push_back([=, this] {
      std::string note;
      bool ok = true;
      for (const SDL_Point sz : {SDL_Point{2160, 3840}, SDL_Point{800, 1280}}) {
        test_canvas_ = sz;
        const std::string tag = std::to_string(sz.x) + "x" + std::to_string(sz.y);
        std::vector<uint8_t> rgb;
        int w = 0, h = 0;
        const std::vector<InkBox> boxes = measured(rgb, w, h);
        const GadgetPlan plan = gadgets_.last_plan();
        const ScreenLayout l = layout_screen(settings_, w, h);
        std::vector<std::string> wrong = ink_problems(boxes, w, h);
        int shown = 0;
        for (const SDL_FRect &b : plan.boxes()) {
          if (b.w <= 0) continue;
          ++shown;
          if (overlaps(b, l.footprint)) wrong.push_back("a gadget OVER the game");
          if (!inside(b, l.band[0]) && !inside(b, l.band[1])) wrong.push_back("a gadget NOT inside a band");
        }
        const bool wrote = !rgb.empty() && w == sz.x && write_png(st_->out / ("tall-play-" + tag + ".png"), rgb, w, h);
        std::string pages;
        const bool fits = copy_fits("tall-" + tag + ".png", pages, "tall-" + tag,
                                    {"title", "game-select", "pause", "settings-display", "settings-gadgets", "about"});
        ok = ok && wrong.empty() && wrote && shown > 0 && fits;
        note += tag + ": in play " + std::to_string(shown) + " gadgets shown";
        for (size_t i = 0; i < wrong.size() && i < 4; ++i) note += (i ? "; " : ": ") + wrong[i];
        note += "; " + pages + ". ";
      }
      test_canvas_ = {1080, 1920};
      step("tall-sizes", ok, "tall-800x1280.png", note);
      return true;
    });
    // tall-resize: in play and in a menu, across the square and back.
    S_.push_back([=, this] {
      std::string note;
      bool ok = true;
      const SDL_Point sizes[] = {{1920, 1080}, {1100, 1000}, {1000, 1100}, {1080, 1920}};
      // In play.
      for (const SDL_Point sz : sizes) {
        test_canvas_ = sz;
        std::vector<uint8_t> rgb;
        int w = 0, h = 0;
        const std::vector<InkBox> boxes = measured(rgb, w, h);
        const GadgetPlan plan = gadgets_.last_plan();
        // Above and below where there is more room there than beside the game (always on 1080 x 1920, never on
        // 1920 x 1080); the gadgets where the layout says.
        const SDL_FRect f = layout_.footprint;
        const bool upright = static_cast<float>(sz.y) - f.h > static_cast<float>(sz.x) - f.w;
        bool clear = true;
        for (const SDL_FRect &b : plan.boxes()) clear = clear && (b.w <= 0 || !overlaps(b, f));
        const bool right = layout_.bands == upright && (!plan.shown() || plan.bands == upright) && w == sz.x &&
                           ink_problems(boxes, w, h).empty() && clear &&
                           (plan.shown() || plan.off == GadgetPlan::Off::kNoRoom) &&
                           (sz.x != 1080 || (upright && plan.shown())) && (sz.x != 1920 || (!upright && plan.shown()));
        ok = ok && right;
        note += "play at " + std::to_string(sz.x) + "x" + std::to_string(sz.y) + ": " +
                (layout_.bands ? "room above and below" : "room beside") +
                (plan.shown() ? ", the gadgets there" : ", no room for the gadgets") + (right ? "" : " (WRONG)") + "; ";
      }
      // In Settings > Display, its fourth row selected.
      ui_->open(Page::kPause);
      ui_->push(Page::kSettings);
      ui_->set_tab(0);
      ui_->set_selection(Page::kSettings, 3);
      mode_ = Mode::kMenu;
      auto wide_h = std::make_shared<float>(1e9f);
      for (const SDL_Point sz : {SDL_Point{1920, 1080}, SDL_Point{1080, 1920}, SDL_Point{1920, 1080}}) {
        test_canvas_ = sz;
        for (int settle = 0; settle < 8; ++settle) {
          ui_frames_ += 600;
          render();
        }
        std::vector<uint8_t> rgb;
        int w = 0, h = 0;
        const std::vector<InkBox> boxes = measured(rgb, w, h);
        const std::vector<std::string> wrong = ink_problems(boxes, w, h);
        const bool kept = ui_->page() == Page::kSettings && ui_->tab() == 0 && ui_->selection(Page::kSettings) == 3;
        // Wide, the rows stand in the left half; upright, across the top half, their words at least as large as on
        // the wide display of the same width (1080 / 1920 of its size here).
        bool laid = false;
        const std::string label = selftest::upper(tr(S::kScanlines));
        for (const InkBox &b : boxes) {
          if (selftest::upper(b.text) != label) continue;
          // (Its name stands again over the preview's note: the row's is the one in the list.)
          if (sz.y > sz.x) {
            laid = laid || (b.ink.y < static_cast<float>(h) * 0.45f && b.ink.h >= *wide_h * 1080.0f / 1920.0f - 0.5f);
          } else if (b.ink.x < static_cast<float>(w) * 0.5f) {
            laid = true;
            *wide_h = b.ink.h;
          }
        }
        ok = ok && kept && wrong.empty() && laid;
        note += "Settings at " + std::to_string(sz.x) + "x" + std::to_string(sz.y) + ": " +
                (kept ? "the Display page, its fourth row selected" : "NOT where it was") +
                (laid ? ", laid out for it" : ", NOT laid out for it") +
                (wrong.empty() ? "" : ", " + std::to_string(wrong.size()) + " problems: " + wrong[0]) + "; ";
        if (sz.y > sz.x && !rgb.empty()) write_png(st_->out / "tall-resize.png", rgb, w, h);
      }
      test_canvas_ = {1080, 1920};
      step("tall-resize", ok, "tall-resize.png", note);
      return true;
    });
  }
  S_.push_back(wait(4));
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {
struct TallSteps;
}  // namespace

template <>
void App::group_steps<TallSteps>() {
  add_tall_steps();
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kTallSelftestPhase && p <= kTallPinkSelftestPhase; }, &App::group_steps<TallSteps>);
[[maybe_unused]] const bool kTallGroup = selftest_group("tall", 390, [](SelftestRun &r) {
  tall_selftests(r.log, r.options, r.art, kTallSelftestPhase);
});
[[maybe_unused]] const bool kTallBlkGroup = selftest_group("tall-blk", 400, [](SelftestRun &r) {
  tall_selftests(r.log, r.options, r.art, kTallBlkSelftestPhase);
});
[[maybe_unused]] const bool kTallPinkGroup = selftest_group("tall-pink", 410, [](SelftestRun &r) {
  tall_selftests(r.log, r.options, r.art, kTallPinkSelftestPhase);
});

}  // namespace

}  // namespace rg
