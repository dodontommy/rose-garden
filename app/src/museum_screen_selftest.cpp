// The museum's screen (ui_museum.cpp, app_museum.cpp), the groups `museum-screen` (Ibara), `museum-screen-blk` and
// `museum-screen-pink`: a start of the game on a data folder of its own with its art (Ibara's from the group `base`, the
// others' from `blk` and `pink`), the guide done. Ibara's museum is made on this first visit; the other games' come
// from the cache their museum's group made (`museum-blk`, `museum-pink`). Its steps, named museum-screen-<what> for Ibara, museum-screen-blk-<what> and
// museum-screen-pink-<what> for the others (a game whose set is not at hand: reported skipped). The group
// `museum-screen-play` (Ibara, nothing made) has one step, `museum-screen-play`: the museum opened, its making some way
// in, then Back and Play: under play the making stopped (its thread ended), not begun again nor taken for 120 loops of
// play; back on the title menu (the pause menu's way), the museum opened again begins it again, the sounds read before
// kept, and makes it to the end (how far rising, the catalogue the one kept in the cache). Its steps:
//
//   first-visit  (Ibara) the title menu's Museum entry opens the page while nothing is made: it says it is being made
//                and how far (the share rising through the visit, the bar and the figure drawn), and shows what is
//                ready: the music, read before the pictures, playable at once (the sounds step runs while the pictures
//                are still made); then the pictures; the sounds read early the same, in order, as the catalogue's; the
//                catalogue kept in the game's cache folder. The making panel's pictures, wide and upright, in both
//                languages, every line of words measured.
//   from-cache   (the others) the museum taken from the cache at once: the pictures there within two seconds (or four
//                times the test's own read of the cache just after, on a crowded computer), no making said, the
//                catalogue the cache's.
//   entry        the title menu's entry, drawn and chosen by keys and opened; left with Back to the title, the sound
//                stopped; opened again with the pad, at once (nothing made again).
//   pictures     every picture opened by keys (Right, from the first round to the first again) and by the pad (Left,
//                round back): the one the page says, drawn at a whole-number scale, upright and the size it is, as large
//                as its stage allows up to eight times, its pixels the catalogue's (the frame of its animation shown),
//                wholly on the screen, no words over it, the strip under it; an animated one seen moving, frame after
//                frame as the catalogue has them. A contact sheet of them.
//   zoom-hide    Up and Down zoom by whole numbers (the pixels still the picture's), to 1 and to as far as the screen
//                holds it, no further; the interface goes after a few seconds without input (no words left, the
//                picture still there), comes back with a turn; Confirm puts it away, Back brings it back.
//   sounds       every sound opened, each selected with one of keys and pad and played with the other: the list's
//                entry the one played, and the samples given to the sound device the entry's own (its first 4,800, or
//                all of a shorter one, as a sound chip of its own plays that phrase from power-on).
//   player       loop or once: the shortest sound, looping, goes round past its end; turned to once (Tab) it ends at
//                the end of a pass; played once it ends after its length, every sample its own; keyed on once and
//                turned to loop (the pad's Y) it goes on. The master volume: Left by keys, Right by the pad, the
//                setting and the museum's level on the device with it. A piece of music goes on while the pictures are
//                turned (its note drawn beside the strip): at least three quarters of what the device could have
//                played given, each loop owing its time up to the 0.3 s the queue holds, over at least 2 s owed. It
//                stops when the page is left.
//   layouts      both rooms with a piece playing, at 1920 x 1080, 1080 x 1920 and a handheld's 1280 x 800 (a pad in use),
//                in English and in Japanese: every line of words measured (none off the screen, out of its panel or over
//                another; at 1280 x 800 no capitals under 12 px and no key of the keyboard named), the picture whole on
//                the screen with no words over it. A picture of each.
//   mouse        (Ibara: the page is the same for each game) the rooms' tabs clicked, each room opened; a picture of the
//                strip clicked, shown; with the interface gone by itself, a click on the picture brings it back and
//                another puts it away; a row of the list clicked, its sound played, the keys then saying Stop (Play on
//                another row); Once and Loop clicked, each chosen; the master volume's track clicked at its middle
//                (50%) and back where it was.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <set>

#include "app.h"
#include "data_dir.h"
#include "ink_log.h"
#include "museum.h"
#include "png.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

using selftest::ink_problems;
using selftest::push_key;

constexpr int kMuseumScreenPhase = 80, kMuseumScreenBlkPhase = 81, kMuseumScreenPinkPhase = 82;
// `museum-screen-play` (Ibara, its museum not there): the first visit's making put off when play begins, begun again
// when the museum is opened again, and made then.
constexpr int kMuseumScreenPlayPhase = 83;

const char *game_of(int phase) {
  return phase == kMuseumScreenBlkPhase ? "ibarablk" : phase == kMuseumScreenPinkPhase ? "pinkswts" : "ibara";
}
std::string prefix(int phase) {
  return phase == kMuseumScreenBlkPhase    ? "museum-screen-blk-"
         : phase == kMuseumScreenPinkPhase ? "museum-screen-pink-"
         : phase == kMuseumScreenPlayPhase ? "museum-screen-play-"
                                           : "museum-screen-";
}
std::vector<std::string> step_names(int phase) {
  if (phase == kMuseumScreenPlayPhase) return {"museum-screen-play"};
  const std::string pre = prefix(phase);
  std::vector<std::string> v = {pre + "entry",    pre + (phase == kMuseumScreenPhase ? "first-visit" : "from-cache"),
                                pre + "pictures", pre + "zoom-hide",
                                pre + "sounds",   pre + "player",
                                pre + "layouts"};
  if (phase == kMuseumScreenPhase) v.push_back(pre + "mouse");  // the page is the same for every game
  return v;
}

bool overlaps(const SDL_FRect &a, const SDL_FRect &b) {
  SDL_FRect both{};
  return SDL_GetRectIntersectionFloat(&a, &b, &both) && both.w > 0.5f && both.h > 0.5f;
}

std::string rect_text(const SDL_FRect &r) {
  char b[96];
  std::snprintf(b, sizeof b, "%.0fx%.0f at %.0f,%.0f", r.w, r.h, r.x, r.y);
  return b;
}

void add(std::string &to, const std::string &what) { to += (to.empty() ? "" : "; ") + what; }

// Pictures made small for a contact sheet: each a quarter of its size (the mean of each 4 x 4), laid in rows.
struct Sheet {
  struct Thumb {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
  };
  std::vector<Thumb> thumbs;
  void add(const std::vector<uint8_t> &rgb, int w, int h) {
    if (rgb.size() < static_cast<size_t>(w) * h * 3 || w < 4 || h < 4) return;
    Thumb t;
    t.w = w / 4;
    t.h = h / 4;
    t.rgb.resize(static_cast<size_t>(t.w) * t.h * 3);
    for (int y = 0; y < t.h; ++y)
      for (int x = 0; x < t.w; ++x)
        for (int c = 0; c < 3; ++c) {
          int sum = 0;
          for (int yy = 0; yy < 4; ++yy)
            for (int xx = 0; xx < 4; ++xx) sum += rgb[(static_cast<size_t>(y * 4 + yy) * w + x * 4 + xx) * 3 + c];
          t.rgb[(static_cast<size_t>(y) * t.w + x) * 3 + c] = static_cast<uint8_t>(sum / 16);
        }
    thumbs.push_back(std::move(t));
  }
  bool write(const std::filesystem::path &file) const {
    if (thumbs.empty()) return false;
    constexpr int kWidth = 1940, kGap = 10;
    struct At {
      int x, y;
    };
    std::vector<At> at;
    int x = kGap, y = kGap, row = 0;
    for (const Thumb &t : thumbs) {
      if (x + t.w + kGap > kWidth && x > kGap) {
        x = kGap;
        y += row + kGap;
        row = 0;
      }
      at.push_back({x, y});
      x += t.w + kGap;
      row = std::max(row, t.h);
    }
    const int h = y + row + kGap;
    std::vector<uint32_t> px(static_cast<size_t>(kWidth) * h, 0x181818);
    for (size_t i = 0; i < thumbs.size(); ++i) {
      const Thumb &t = thumbs[i];
      for (int yy = 0; yy < t.h; ++yy)
        for (int xx = 0; xx < t.w && at[i].x + xx < kWidth; ++xx)
        {
          const uint8_t *q = &t.rgb[(static_cast<size_t>(yy) * t.w + xx) * 3];
          px[static_cast<size_t>(at[i].y + yy) * kWidth + at[i].x + xx] =
              static_cast<uint32_t>(q[0]) << 16 | static_cast<uint32_t>(q[1]) << 8 | q[2];
        }
    }
    return ibara::write_png(file, px, kWidth, h);
  }
};

// What a picture on the canvas is: its opaque pixels sampled at the middle of their blocks, at the place and scale the
// page says, against the frame of the catalogue's picture. The share of them in its colour (within 4 a channel).
float picture_match(const std::vector<uint8_t> &rgb, int w, int h, const ArtImage &im, const SDL_FRect &at, int k) {
  int seen = 0, same = 0;
  const size_t n = im.px.size();
  const size_t step = std::max<size_t>(1, n / 4000);
  for (size_t i = 0; i < n; i += step) {
    const uint32_t p = im.px[i];
    if ((p >> 24) != 0xff) continue;
    const int px = static_cast<int>(i % static_cast<size_t>(im.w)), py = static_cast<int>(i / static_cast<size_t>(im.w));
    const int cx = static_cast<int>(at.x) + px * k + k / 2, cy = static_cast<int>(at.y) + py * k + k / 2;
    ++seen;
    if (cx < 0 || cy < 0 || cx >= w || cy >= h) continue;
    const uint8_t *q = &rgb[(static_cast<size_t>(cy) * w + cx) * 3];
    same += std::abs(q[0] - static_cast<int>(p >> 16 & 0xff)) <= 4 && std::abs(q[1] - static_cast<int>(p >> 8 & 0xff)) <= 4 &&
            std::abs(q[2] - static_cast<int>(p & 0xff)) <= 4;
  }
  return seen ? static_cast<float>(same) / static_cast<float>(seen) : 0.0f;
}

// What the starts' steps keep between their stages.
struct MuseumProbe {
  MuseumCatalogue cat;  // the cache's, read by the test itself
  std::vector<const MuseumPicture *> shown;  // its pictures as the page has them (those with a frame)
  bool cat_read = false;
  std::string cat_note;
  // The steps' outcomes.
  std::map<std::string, std::string> wrong, note;
  std::map<std::string, std::string> shot;
  // first-visit / from-cache.
  std::vector<float> progress;
  // How far it is, each change seen while the pictures are made (the first stage and every wait until they are
  // ready): a faster computer makes the music sooner, but the pictures' frames go on for seconds.
  std::vector<float> progress_all;
  bool making_seen = false, sounds_first = false, ready_before_listen = false;
  std::vector<MuseumSound> early;  // the sounds as read before the pictures
  int loops_to_pictures = 0;
  // A run through entries: which, how far into its inputs, loops in this part.
  int i = 0, sub = 0, t = 0;
  int count = 0;
  uint64_t given_mark = 0, given_mark_ns = 0;
  int music = -1;  // the piece played while the pictures are turned
  // While the pictures are turned, loop by loop: the music owed (each loop's time, no more than the queue holds: in a
  // longer loop the device runs dry, and that time can never be given), the loops, those longer than the queue holds,
  // the longest, the least found queued.
  uint64_t tick_ns = 0, longest_ns = 0;
  double owed = 0;
  int loops = 0, dry_loops = 0, least_queued = -1;
  int frames_seen = 0, animated = -1;
  std::set<int> anim_frames;
  Sheet pictures;
  uint64_t t0 = 0;
  int volume0 = 0;
  float gain0 = 0;
};

void museum_screen_selftests(SelftestLog &log, const Options &options, const std::filesystem::path &first, int phase) {
  std::error_code ec;
  const bool ibara = phase == kMuseumScreenPhase || phase == kMuseumScreenPlayPhase;
  const char *id = game_of(phase);
  const std::vector<std::string> steps = step_names(phase);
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
  // A folder of its own: the game's art, and (the other games) the museum its group made; Ibara's museum not there.
  const std::string pre = prefix(phase);
  const std::filesystem::path d = options.data / ("selftest-" + pre.substr(0, pre.size() - 1));
  std::filesystem::remove_all(d, ec);
  const std::filesystem::path cache = game_dir(d, id) / "cache";
  std::filesystem::create_directories(cache, ec);
  const std::filesystem::path from =
      ibara ? first : options.data / (phase == kMuseumScreenBlkPhase ? "selftest-blk" : "selftest-pink");
  for (const auto &f : std::filesystem::directory_iterator(game_dir(from, id) / "cache", ec))
    if (path_to_utf8(f.path().filename()).rfind("museum-", 0) != 0)
      std::filesystem::copy_file(f.path(), cache / f.path().filename(), ec);
  if (!ibara)
    for (const auto &f : std::filesystem::directory_iterator(options.data / "museum-selftest" / id / "cache", ec))
      std::filesystem::copy_file(f.path(), cache / f.path().filename(), ec);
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

struct MuseumScreenSteps;

}  // namespace

template <>
void App::group_steps<MuseumScreenSteps>() {
  auto &S_ = st_->script;
  const int phase = opt_.selftest_phase;
  const bool ibara = phase == kMuseumScreenPhase;
  const std::string pre = prefix(phase);
  const std::vector<std::string> names = step_names(phase);
  const auto name = [&names](size_t i) { return i < names.size() ? names[i] : std::string(); };
  const std::string s_entry = name(0), s_visit = name(1), s_pictures = name(2), s_zoom = name(3), s_sounds = name(4),
                    s_player = name(5), s_layouts = name(6);
  auto probe = std::make_shared<MuseumProbe>();
  auto wait = [this](uint64_t n) { return [this, n] { return st_->stage_frames >= n; }; };
  auto run = [&S_](std::function<void()> f) {
    S_.push_back([f] {
      f();
      return true;
    });
  };
  auto key = [this](SDL_Scancode sc) {
    push_key(window_, sc, true);
    push_key(window_, sc, false);
  };
  auto pad_set = [this](SDL_GamepadButton b, bool down) {
    if (st_->pad) SDL_SetJoystickVirtualButton(st_->pad, b, down);
  };
  // A key, then a loop for it to be read.
  auto key_stage = [&, key](SDL_Scancode sc) {
    run([key, sc] { key(sc); });
    S_.push_back(wait(1));
  };
  // A pad button held three loops (the menus poll the d-pad), let go, a loop to see it let go.
  auto pad_stage = [&, pad_set](SDL_GamepadButton b) {
    S_.push_back([this, b, pad_set] {
      if (st_->stage_frames == 0) pad_set(b, true);
      if (st_->stage_frames < 3) return false;
      pad_set(b, false);
      return true;
    });
    S_.push_back(wait(2));
  };
  auto wrong = [probe](const std::string &step, const std::string &what) { add(probe->wrong[step], what); };
  auto note = [probe](const std::string &step, const std::string &what) { add(probe->note[step], what); };
  auto report = [this, probe](const std::string &step) {
    MuseumProbe &P = *probe;
    const std::string &w = P.wrong[step], &n = P.note[step];
    st_->log->steps.push_back({step, w.empty(), P.shot[step], (w.empty() ? std::string() : "WRONG: " + w + "; ") + n});
  };
  // A loop gone while the music plays on: its time owed, no more than the queue holds (MuseumProbe::owed).
  auto owe = [this, probe] {
    MuseumProbe &P = *probe;
    const uint64_t now = SDL_GetTicksNS();
    const uint64_t dt = now - P.tick_ns;
    constexpr uint64_t kHolds = 1000000000ull * MuseumView::kAhead / MuseumView::kRate;
    P.owed += static_cast<double>(std::min(dt, kHolds)) / 1e9;
    P.loops++;
    P.dry_loops += dt > kHolds;
    P.longest_ns = std::max(P.longest_ns, dt);
    const int q = audio_.museum_queued();
    if (P.least_queued < 0 || q < P.least_queued) P.least_queued = q;
    P.tick_ns = now;
  };
  // A step of the stretch the music is owed over.
  auto owing = [owe](std::function<bool()> f) {
    return [owe, f] {
      owe();
      return f();
    };
  };
  // How far the making is, kept when it changes, until the pictures are ready (a first visit's alone).
  auto track = [this, probe, ibara] {
    MuseumProbe &P = *probe;
    if (!ibara || !museum_job_on_ || museum_view_.pictures_ready) return;
    if (P.progress_all.empty() || museum_view_.progress != P.progress_all.back()) P.progress_all.push_back(museum_view_.progress);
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
  auto drawn = [](const std::vector<InkBox> &boxes, const std::string &text) {
    for (const InkBox &b : boxes)
      if (b.text.find(text) != std::string::npos) return true;
    return false;
  };
  // The catalogue as the cache keeps it, read by the test itself.
  auto read_cat = [this, probe] {
    MuseumProbe &P = *probe;
    P.cat = MuseumCatalogue{};
    P.shown.clear();
    P.cat_read = read_museum_cache(game_dir(opt_.data, game_->id) / "cache", *game_, P.cat);
    for (const MuseumPicture &p : P.cat.pictures)
      if (!p.frames.empty()) P.shown.push_back(&p);
    P.cat_note = P.cat_read ? std::to_string(P.cat.pictures.size()) + " pictures and " +
                                  std::to_string(P.cat.sounds.size()) + " sounds in the cache"
                            : "the cache could NOT be read";
  };
  // The picture the page shows now against the catalogue's: `step`'s words on what is wrong; the canvas kept.
  auto check_picture = [this, probe, measured, wrong](const std::string &step, int want, const std::string &how,
                                                      bool default_zoom, std::vector<uint8_t> &rgb, int &w, int &h) {
    MuseumProbe &P = *probe;
    const std::vector<InkBox> boxes = measured(rgb, w, h);
    const Ui::MuseumShown s = ui_->museum_shown();
    const std::string at = "picture " + std::to_string(want + 1) + " (" + how + ")";
    if (ui_->page() != Page::kMuseum || ui_->museum_room() != 0) {
      wrong(step, at + ": NOT on the pictures room");
      return;
    }
    if (s.picture != want) {
      wrong(step, at + ": the page shows picture " + std::to_string(s.picture + 1));
      return;
    }
    if (want < 0 || want >= static_cast<int>(P.shown.size())) {
      wrong(step, at + ": NOT in the cache's catalogue");
      return;
    }
    const MuseumPicture &p = *P.shown[static_cast<size_t>(want)];
    if (s.frame < 0 || s.frame >= static_cast<int>(p.frames.size())) {
      wrong(step, at + ": frame " + std::to_string(s.frame) + " of " + std::to_string(p.frames.size()));
      return;
    }
    const ArtImage &im = p.frames[static_cast<size_t>(s.frame)];
    const int k = s.zoom;
    if (k < 1 || std::abs(s.rect.w - static_cast<float>(im.w * k)) > 0.5f || std::abs(s.rect.h - static_cast<float>(im.h * k)) > 0.5f)
      wrong(step, at + ": drawn " + rect_text(s.rect) + ", not " + std::to_string(im.w) + " x " + std::to_string(im.h) +
                      " at a whole-number scale (" + std::to_string(k) + ")");
    if (s.rect.x < 0 || s.rect.y < 0 || s.rect.x + s.rect.w > static_cast<float>(w) + 0.5f ||
        s.rect.y + s.rect.h > static_cast<float>(h) + 0.5f)
      wrong(step, at + ": NOT whole on the screen (" + rect_text(s.rect) + ")");
    const float m = picture_match(rgb, w, h, im, s.rect, std::max(1, k));
    if (m < 0.97f) {
      char b[64];
      std::snprintf(b, sizeof b, ": %.1f%% of its pixels", m * 100);
      wrong(step, at + b + " as the catalogue has them");
    }
    if (default_zoom) {
      // As large as its stage holds it, up to eight times; the words and the strip beside it, not over it.
      if (k > 8) wrong(step, at + ": shown at " + std::to_string(k) + " times, more than eight");
      if (k < 8 && static_cast<float>((k + 1) * im.w) <= 0.45f * static_cast<float>(w) &&
          static_cast<float>((k + 1) * im.h) <= 0.6f * static_cast<float>(h))
        wrong(step, at + ": small (" + std::to_string(k) + " times) on a large stage");
      for (const InkBox &b : boxes)
        if (overlaps(b.ink, s.rect)) {
          wrong(step, at + ": the words \"" + b.text + "\" over it");
          break;
        }
      if (s.chrome > 0.99f && (s.strip.w <= 0 || overlaps(s.strip, s.rect)))
        wrong(step, at + (s.strip.w <= 0 ? ": NO strip of the others" : ": the strip over it"));
    }
  };

  // ---- To the title menu, the art there. ----
  S_.push_back([this] {
    const bool done = art_.ok() || (art_job_.done() && !art_job_.running()) ||
                      SDL_GetTicksNS() - st_->started_ns > 150000000000ull;
    if (done) st_->waiting_for_art = false;
    return done;
  });
  S_.push_back([this] { return (machine_ && machine_->frame() >= boot_hold_frame()) || st_->stage_frames > 900; });
  S_.push_back(wait(30));
  run([this, probe] {
    ui_->open(Page::kTitle);
    probe->volume0 = settings_.master_volume;
  });
  S_.push_back(wait(40));

  if (phase == kMuseumScreenPlayPhase) {
    // ---- museum-screen-play: the making put off under play, begun again on the next visit, made then. ----
    const std::string s_play = name(0);
    struct PlayProbe {
      float before = 0;  // how far it was when play began
      bool sounds_before = false;
      size_t sound_count = 0;
      uint64_t t0 = 0, frame0 = 0;
      std::vector<float> again;  // how far, each change seen once begun again
    };
    auto pp = std::make_shared<PlayProbe>();
    run([this] { ui_->set_selection(Page::kTitle, 3); });
    key_stage(SDL_SCANCODE_RETURN);
    run([pp] { pp->t0 = SDL_GetTicksNS(); });
    S_.push_back([this, pp] {
      return (museum_job_on_ && museum_view_.making && museum_view_.progress > 0) || museum_view_.pictures_ready ||
             SDL_GetTicksNS() - pp->t0 > 60000000000ull;
    });
    S_.push_back(wait(30));  // some way into it
    run([this, pp, wrong, s_play] {
      if (ui_->page() != Page::kMuseum) wrong(s_play, "the museum NOT open");
      if (!museum_job_on_ || !museum_view_.making || museum_view_.pictures_ready)
        wrong(s_play, "NOT being made when play began");
      pp->before = museum_view_.progress;
      pp->sounds_before = museum_view_.sounds_ready;
      pp->sound_count = museum_view_.sounds.size();
    });
    key_stage(SDL_SCANCODE_ESCAPE);  // to the title menu
    run([this] { ui_->set_selection(Page::kTitle, 0); });
    key_stage(SDL_SCANCODE_RETURN);  // Play
    S_.push_back(wait(5));
    run([this, pp, wrong, s_play] {
      if (mode_ != Mode::kGame) wrong(s_play, "Play did NOT begin play");
      if (museum_job_on_ || museum_job_.running()) wrong(s_play, "the making went ON under play");
      if (museum_view_.making) wrong(s_play, "still said to be being made under play");
      pp->frame0 = machine_ ? static_cast<uint64_t>(machine_->frame()) : 0;
    });
    S_.push_back(wait(120));  // play goes on: the making does not come back, nothing of it is taken meanwhile
    run([this, pp, wrong, note, s_play] {
      if (museum_job_on_ || museum_job_.running()) wrong(s_play, "the making came BACK under play");
      if (museum_view_.pictures_ready) wrong(s_play, "pictures taken in the middle of play");
      const uint64_t ran = machine_ ? static_cast<uint64_t>(machine_->frame()) - pp->frame0 : 0;
      if (ran < 60) wrong(s_play, "only " + std::to_string(ran) + " frames of play in 120 loops");
      char b[200];
      std::snprintf(b, sizeof b, "the making put off when play began, %.1f%% made (its thread ended); %llu frames of play, "
                    "nothing of it begun again or taken meanwhile", static_cast<double>(pp->before) * 100,
                    static_cast<unsigned long long>(ran));
      note(s_play, b);
      pause();
      ui_->actions.push_back(Action::kQuitToMenu);
    });
    S_.push_back(wait(2));
    S_.push_back([this] { return (machine_ && machine_->frame() >= boot_hold_frame()) || st_->stage_frames > 900; });
    S_.push_back(wait(30));
    run([this, wrong, s_play] {
      if (ui_->page() != Page::kTitle || mode_ != Mode::kMenu) wrong(s_play, "NOT back on the title menu after play");
      ui_->set_selection(Page::kTitle, 3);
    });
    key_stage(SDL_SCANCODE_RETURN);
    S_.push_back(wait(2));
    run([this, pp, wrong, note, s_play] {
      if (ui_->page() != Page::kMuseum) wrong(s_play, "the Collection entry did NOT open the museum again");
      if (!museum_job_on_) wrong(s_play, "opened again, its making NOT begun again");
      if (pp->sounds_before && museum_view_.sounds.size() != pp->sound_count)
        wrong(s_play, "the sounds read before play NOT kept (" + std::to_string(museum_view_.sounds.size()) + " of " +
                          std::to_string(pp->sound_count) + ")");
      else if (pp->sounds_before) note(s_play, "opened again, the " + std::to_string(pp->sound_count) + " sounds read before kept");
      pp->t0 = SDL_GetTicksNS();
    });
    S_.push_back([this, pp] {
      if (museum_job_on_ && (pp->again.empty() || museum_view_.progress != pp->again.back()))
        pp->again.push_back(museum_view_.progress);
      return museum_view_.pictures_ready || !museum_job_on_ || SDL_GetTicksNS() - pp->t0 > 150000000000ull;
    });
    run([this] { ui_->mouse_move(10, 10); });  // the interface, gone meanwhile, back for the picture of the page
    S_.push_back(wait(40));
    run([this, pp, probe, wrong, note, report, read_cat, measured, s_play] {
      MuseumProbe &P = *probe;
      read_cat();
      int rises = 0;
      bool back = false;
      for (size_t i = 1; i < pp->again.size(); ++i) {
        rises += pp->again[i] > pp->again[i - 1];
        back = back || pp->again[i] < pp->again[i - 1];
      }
      if (!museum_view_.pictures_ready) wrong(s_play, "begun again, the pictures NOT made");
      if (museum_from_cache_) wrong(s_play, "begun again, taken from a cache that was not there");
      if (back) wrong(s_play, "begun again, how far it is went BACK");
      if (rises < 3) wrong(s_play, "begun again, how far it is rose only " + std::to_string(rises) + " times");
      if (!P.cat_read || P.shown.empty() || P.shown.size() != museum_view_.pictures.size() ||
          P.cat.sounds.size() != museum_view_.sounds.size())
        wrong(s_play, "begun again, the pictures and sounds shown NOT those it kept in the cache");
      for (size_t i = 0; i < museum_view_.pictures.size() && i < P.shown.size(); ++i)
        if (museum_view_.pictures[i].title != P.shown[i]->title) {
          wrong(s_play, "begun again, picture " + std::to_string(i + 1) + " NOT the cache's");
          break;
        }
      note(s_play, "begun again from the start, how far it is rose " + std::to_string(rises) + " times, then made: " + P.cat_note);
      std::vector<uint8_t> rgb;
      int w = 0, h = 0;
      measured(rgb, w, h);
      if (!rgb.empty() && write_png(st_->out / "museum-screen-play.png", rgb, w, h)) P.shot[s_play] = "museum-screen-play.png";
      report(s_play);
    });
    S_.push_back(wait(2));
    S_.push_back([this] {
      quit_ = true;
      return true;
    });
    return;
  }

  // ---- entry: the title's Collection entry, by keys. ----
  run([this, probe, wrong, note, measured, drawn, s_entry] {
    ui_->set_selection(Page::kTitle, 2);  // Replays, the entry above it
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const std::vector<InkBox> boxes = measured(rgb, w, h);
    if (!drawn(boxes, tr(S::kCollection))) wrong(s_entry, "the title menu has NO \"" + std::string(tr(S::kCollection)) + "\"");
    for (const std::string &q : ink_problems(boxes, w, h)) wrong(s_entry, "the title menu: " + q);
    if (!rgb.empty() && write_png(st_->out / (prefix(opt_.selftest_phase) + "title.png"), rgb, w, h))
      probe->shot[s_entry] = prefix(opt_.selftest_phase) + "title.png";
    (void)note;
  });
  key_stage(SDL_SCANCODE_DOWN);
  run([this, wrong, s_entry] {
    if (ui_->selection(Page::kTitle) != 3) wrong(s_entry, "Down from Replays did NOT reach the Collection entry");
  });
  key_stage(SDL_SCANCODE_RETURN);
  S_.push_back(wait(2));
  run([this, probe, wrong, note, s_entry] {
    if (ui_->page() != Page::kMuseum) wrong(s_entry, "Enter on the entry did NOT open the museum");
    else note(s_entry, "opened by Enter from the title menu");
    probe->t0 = SDL_GetTicksNS();
  });

  if (ibara) {
    // ---- first-visit: made, saying how far, the music first. ----
    S_.push_back([this, probe, wrong, track, s_visit] {
      MuseumProbe &P = *probe;
      if (ui_->page() != Page::kMuseum) {
        wrong(s_visit, "the museum NOT open");
        return true;
      }
      track();
      if (museum_view_.making) P.making_seen = true;
      if (P.progress.empty() || museum_view_.progress != P.progress.back()) P.progress.push_back(museum_view_.progress);
      if (museum_view_.sounds_ready) {
        P.sounds_first = !museum_view_.pictures_ready;
        P.early = museum_sounds_;
        return true;
      }
      if (museum_view_.pictures_ready || SDL_GetTicksNS() - P.t0 > 60000000000ull) {
        wrong(s_visit, museum_view_.pictures_ready ? "the pictures were ready BEFORE the music" : "NO music in a minute");
        return true;
      }
      return false;
    });
    S_.push_back(wait(30));
    // The making panel: wide and upright, both languages, measured.
    run([this, probe, wrong, note, measured, drawn, s_visit] {
      MuseumProbe &P = *probe;
      const std::string keep = language();
      Sheet sheet;
      for (const SDL_Point sz : {SDL_Point{1920, 1080}, SDL_Point{1080, 1920}})
        for (const char *lang : {"en", "ja"}) {
          test_canvas_ = sz;
          set_language(lang);
          std::vector<uint8_t> rgb;
          int w = 0, h = 0;
          const std::vector<InkBox> boxes = measured(rgb, w, h);
          const std::string at = std::string(lang) + " " + std::to_string(sz.x) + "x" + std::to_string(sz.y) + ": ";
          for (const std::string &q : ink_problems(boxes, w, h)) wrong(s_visit, at + q);
          if (museum_view_.pictures_ready) continue;  // made meanwhile: nothing more to see here
          bool pct = false;
          for (const InkBox &b : boxes) pct = pct || (!b.text.empty() && b.text.back() == '%');
          if (!drawn(boxes, tr(S::kMuseumMaking))) wrong(s_visit, at + "NOT said to be being made");
          if (!pct) wrong(s_visit, at + "NOT said how far it is");
          if (!drawn(boxes, tr(S::kMuseumMusicReady))) wrong(s_visit, at + "NOT said that the music is ready");
          sheet.add(rgb, w, h);
          if (lang == std::string("en"))
            write_png(st_->out / (prefix(opt_.selftest_phase) + "making-" + std::to_string(sz.x) + ".png"), rgb, w, h);
        }
      test_canvas_ = {1920, 1080};
      set_language(keep);
      const std::string file = prefix(opt_.selftest_phase) + "making.png";
      if (sheet.write(st_->out / file)) P.shot[s_visit] = file;
      note(s_visit, std::string("the music ready ") + (P.sounds_first ? "before" : "NOT before") + " the pictures");
    });
    // Confirm (the panel's Listen) goes to the music. (On a fast computer the pictures may be ready by now: then the
    // panel is gone, the page shows the pictures, and the music room is opened by its key instead.)
    run([this, probe, key] {
      probe->ready_before_listen = museum_view_.pictures_ready;
      key(probe->ready_before_listen ? SDL_SCANCODE_E : SDL_SCANCODE_RETURN);
    });
    S_.push_back(wait(30));
    run([this, probe, wrong, note, s_visit] {
      MuseumProbe &P = *probe;
      if (P.ready_before_listen) {
        note(s_visit, "the pictures made before the panel's Listen was pressed: the music room opened by its key");
        if (ui_->museum_room() != 1) wrong(s_visit, "E did NOT go to the music");
        return;
      }
      if (ui_->museum_room() != 1) wrong(s_visit, "Enter on the making panel did NOT go to the music");
    });
  } else {
    // ---- from-cache: there at once. ----
    S_.push_back([this, probe] {
      MuseumProbe &P = *probe;
      ++P.loops_to_pictures;
      if (museum_view_.making) P.making_seen = true;
      return museum_view_.pictures_ready || ui_->page() != Page::kMuseum || SDL_GetTicksNS() - P.t0 > 60000000000ull;
    });
    run([this, probe, wrong, note, read_cat, report, s_visit] {
      MuseumProbe &P = *probe;
      const uint64_t t1 = SDL_GetTicksNS();
      read_cat();
      // The test's own read of the same cache, at once, under the same load: the yardstick on a crowded computer.
      const double own = static_cast<double>(SDL_GetTicksNS() - t1) / 1e9;
      const double s = static_cast<double>(t1 - P.t0) / 1e9;
      char b[200];
      std::snprintf(b, sizeof b, "the pictures there in %.2f s (%d loops; the test's own read of the cache %.2f s), %zu pictures and %zu sounds",
                    s, P.loops_to_pictures, own, museum_view_.pictures.size(), museum_view_.sounds.size());
      note(s_visit, b);
      note(s_visit, P.cat_note);
      if (!museum_view_.pictures_ready) wrong(s_visit, "NOT ready in a minute");
      if (s > std::max(0.5 * 4, 4 * own)) wrong(s_visit, "slow from the cache");
      if (P.making_seen) wrong(s_visit, "said to be being MADE though it is in the cache");
      if (!museum_from_cache_) wrong(s_visit, "NOT taken from the cache");
      if (!P.cat_read || P.shown.size() != museum_view_.pictures.size() || P.cat.sounds.size() != museum_view_.sounds.size())
        wrong(s_visit, "the page's pictures and sounds are NOT the cache's");
      for (size_t i = 0; i < museum_view_.sounds.size() && i < P.cat.sounds.size(); ++i)
        if (museum_view_.sounds[i].title != P.cat.sounds[i].title || museum_view_.sounds[i].phrase != P.cat.sounds[i].phrase) {
          wrong(s_visit, "sound " + std::to_string(i + 1) + " is NOT the cache's");
          break;
        }
      for (size_t i = 0; i < museum_view_.pictures.size() && i < P.shown.size(); ++i)
        if (museum_view_.pictures[i].title != P.shown[i]->title) {
          wrong(s_visit, "picture " + std::to_string(i + 1) + " is NOT the cache's");
          break;
        }
      report(s_visit);
    });
    S_.push_back(wait(30));
    key_stage(SDL_SCANCODE_E);  // to the music
    S_.push_back(wait(30));
  }

  // ---- sounds: every one, selected with one of keys and pad, played with the other. ----
  run([this, probe, wrong, s_sounds] {
    MuseumProbe &P = *probe;
    P.i = P.sub = P.t = 0;
    P.count = static_cast<int>(museum_view_.sounds.size());
    if (ui_->museum_room() != 1) wrong(s_sounds, "NOT in the music room");
    if (P.count == 0) wrong(s_sounds, "NO sounds listed");
    P.t0 = SDL_GetTicksNS();
  });
  S_.push_back([this, probe, wrong, key, pad_set, track, s_sounds] {
    MuseumProbe &P = *probe;
    track();
    if (P.i >= P.count) return true;
    const bool keys_select = P.i % 2 == 1;  // odd: Down by keys, Enter... by the pad; even: the other way round
    const int i = P.i;
    switch (P.sub) {
      case 0:  // select
        if (i == 0) {
          P.sub = 3;  // the first is selected already
          return false;
        }
        if (keys_select) {
          key(SDL_SCANCODE_DOWN);
          P.sub = 3;
        } else {
          pad_set(SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
          P.sub = 1;
        }
        return false;
      case 1: P.sub = 2; return false;
      case 2:
        pad_set(SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
        P.sub = 3;
        return false;
      case 3:  // play
        if (ui_->museum_sound() != i) {
          wrong(s_sounds, "sound " + std::to_string(i + 1) + ": the selection is on " + std::to_string(ui_->museum_sound() + 1));
          P.i = P.count;
          return true;
        }
        if (keys_select) {
          pad_set(SDL_GAMEPAD_BUTTON_SOUTH, true);
          P.sub = 4;
        } else {
          key(SDL_SCANCODE_RETURN);
          P.sub = 6;
        }
        return false;
      case 4: P.sub = 5; return false;
      case 5:
        pad_set(SDL_GAMEPAD_BUTTON_SOUTH, false);
        P.sub = 6;
        return false;
      default: {  // what plays
        const std::string at = "sound " + std::to_string(i + 1);
        if (museum_view_.playing != i) {
          if (++P.t < 4) return false;  // the pad's press read a loop later
          wrong(s_sounds, at + ": " + (museum_view_.playing < 0 ? "nothing plays" : "sound " + std::to_string(museum_view_.playing + 1) + " plays"));
        } else {
          const MuseumSound &s = museum_sounds_[static_cast<size_t>(i)];
          if (museum_view_.sounds[static_cast<size_t>(i)].title != s.title ||
              museum_view_.sounds[static_cast<size_t>(i)].phrase != s.phrase)
            wrong(s_sounds, at + ": the list's entry is NOT the sound played");
          const size_t want = std::min<size_t>(4800, s.samples);
          const size_t n = std::min<size_t>(museum_first_.size(), 4800);
          if (n < want) {
            wrong(s_sounds, at + ": only " + std::to_string(museum_first_.size()) + " samples given");
          } else {
            MuseumSound play = s;
            play.loops = museum_view_.loop;
            PhrasePlayer chip(museum_rom_);
            chip.start(play);
            std::vector<int16_t> own;
            chip.render(own, static_cast<uint32_t>(n));
            if (!std::equal(own.begin(), own.end(), museum_first_.begin()))
              wrong(s_sounds, at + " (" + s.title + "): the samples given are NOT its own");
          }
        }
        P.i++;
        P.sub = P.t = 0;
        return P.i >= P.count;
      }
    }
  });
  run([this, probe, note, report, s_sounds, ibara] {
    MuseumProbe &P = *probe;
    int kinds[3] = {0, 0, 0};
    for (const MuseumView::Sound &s : museum_view_.sounds) kinds[std::clamp(s.kind, 0, 2)]++;
    char b[200];
    std::snprintf(b, sizeof b, "%d sounds opened (%d music, %d effects, %d voices) in %.1f s, each selected and played by "
                  "keys and the pad in turn, its first samples its own",
                  P.count, kinds[0], kinds[1], kinds[2], static_cast<double>(SDL_GetTicksNS() - P.t0) / 1e9);
    note(s_sounds, b);
    if (ibara) note(s_sounds, std::string("the pictures still being made meanwhile: ") + (museum_view_.pictures_ready ? "no" : "yes"));
    report(s_sounds);
  });

  // ---- player: loop or once, the master volume. ----
  run([this, probe, wrong, s_player] {
    MuseumProbe &P = *probe;
    // The shortest sound, and one of half a second to two.
    int shortest = -1, middling = -1;
    for (size_t i = 0; i < museum_sounds_.size(); ++i) {
      const uint32_t n = museum_sounds_[i].samples;
      if (n >= 400 && (shortest < 0 || n < museum_sounds_[static_cast<size_t>(shortest)].samples)) shortest = static_cast<int>(i);
      if (middling < 0 && n >= 8000 && n <= 32000) middling = static_cast<int>(i);
    }
    P.i = shortest;
    P.count = middling;
    if (shortest < 0 || middling < 0) wrong(s_player, "NO short sound to try loop and once with");
    if (!museum_view_.loop) wrong(s_player, "NOT looping at first");
    if (shortest >= 0) museum_play(shortest);
    P.t0 = SDL_GetTicksNS();
  });
  S_.push_back([this, probe, track] {
    MuseumProbe &P = *probe;
    track();
    if (P.i < 0) return true;
    const uint64_t len = museum_sounds_[static_cast<size_t>(P.i)].samples;
    return museum_given_ >= 3 * len + 4800 || museum_view_.playing != P.i || SDL_GetTicksNS() - P.t0 > 10000000000ull;
  });
  run([this, probe, wrong, note, s_player] {
    MuseumProbe &P = *probe;
    if (P.i < 0) return;
    const MuseumSound &s = museum_sounds_[static_cast<size_t>(P.i)];
    if (museum_view_.playing != P.i) wrong(s_player, "looping, " + s.title + " ENDED");
    else note(s_player, "looping, " + s.title + " (" + std::to_string(s.samples) + " samples) went round " +
                            std::to_string(museum_given_ / std::max<uint32_t>(1, s.samples)) + " times");
  });
  run([this] { ui_->nav(Nav::kAdd, Device::kKeyboard); });  // once (Shift+Enter)
  S_.push_back(wait(2));
  run([probe] { probe->t0 = SDL_GetTicksNS(); });
  S_.push_back([this, probe, track] {
    track();
    return museum_view_.playing != probe->i || SDL_GetTicksNS() - probe->t0 > 10000000000ull;
  });
  run([this, probe, wrong, note, s_player] {
    MuseumProbe &P = *probe;
    if (P.i < 0) return;
    const MuseumSound &s = museum_sounds_[static_cast<size_t>(P.i)];
    if (museum_view_.loop) wrong(s_player, "Tab did NOT turn it to once");
    if (museum_view_.playing == P.i) wrong(s_player, "turned to once, it did NOT end");
    else if (museum_given_ % s.samples != 0) wrong(s_player, "turned to once, it ended in the middle of a pass");
    else note(s_player, "turned to once (Tab), it ended at the end of pass " + std::to_string(museum_given_ / s.samples));
    // Played once now: its length, every sample its own.
    museum_play(P.i);
    P.t0 = SDL_GetTicksNS();
  });
  S_.push_back([this, probe, track] {
    track();
    return museum_view_.playing != probe->i || SDL_GetTicksNS() - probe->t0 > 10000000000ull;
  });
  run([this, probe, wrong, note, s_player] {
    MuseumProbe &P = *probe;
    if (P.i < 0) return;
    const MuseumSound &s = museum_sounds_[static_cast<size_t>(P.i)];
    MuseumSound once = s;
    once.loops = false;
    PhrasePlayer chip(museum_rom_);
    chip.start(once);
    std::vector<int16_t> own;
    chip.render(own, static_cast<uint32_t>(std::min<uint64_t>(museum_first_.size(), uint64_t{s.samples} + 1)));
    if (museum_view_.playing == P.i) wrong(s_player, "played once, it did NOT end");
    else if (museum_given_ != uint64_t{s.samples} + 1)
      wrong(s_player, "played once, " + std::to_string(museum_given_) + " samples given, not its " + std::to_string(s.samples));
    else if (!std::equal(own.begin(), own.end(), museum_first_.begin()))
      wrong(s_player, "played once, its samples are NOT its own");
    else note(s_player, "played once, it ended after its " + std::to_string(s.samples) + " samples, each its own");
    // Keyed on once, then turned to loop.
    if (P.count >= 0) museum_play(P.count);
    P.t0 = SDL_GetTicksNS();
  });
  S_.push_back(wait(2));
  pad_stage(SDL_GAMEPAD_BUTTON_WEST);  // loop
  S_.push_back([this, probe, track] {
    MuseumProbe &P = *probe;
    track();
    if (P.count < 0) return true;
    return museum_given_ > 2 * (uint64_t{museum_sounds_[static_cast<size_t>(P.count)].samples} + 1) + 4800 ||
           museum_view_.playing != P.count || SDL_GetTicksNS() - P.t0 > 10000000000ull;
  });
  run([this, probe, wrong, note, s_player] {
    MuseumProbe &P = *probe;
    if (P.count < 0) return;
    const MuseumSound &s = museum_sounds_[static_cast<size_t>(P.count)];
    if (!museum_view_.loop) wrong(s_player, "the pad's Y did NOT turn it to loop");
    if (museum_view_.playing != P.count) wrong(s_player, "keyed on once and turned to loop, " + s.title + " ENDED");
    else note(s_player, "keyed on once and turned to loop (Y), " + s.title + " went on past its end");
    P.gain0 = audio_.museum_gain();
  });
  // The master volume: Left by keys, Right by the pad.
  key_stage(SDL_SCANCODE_LEFT);
  S_.push_back(wait(2));
  run([this, probe, wrong, note, s_player] {
    MuseumProbe &P = *probe;
    const int v0 = P.volume0, v1 = settings_.master_volume;
    const float g1 = audio_.museum_gain();
    if (v1 != std::max(0, v0 - 5)) wrong(s_player, "Left: the master volume " + std::to_string(v1) + ", not " + std::to_string(v0 - 5));
    const float want = P.gain0 * static_cast<float>(v1 * v1) / static_cast<float>(std::max(1, v0 * v0));
    if (P.gain0 >= 0 && std::abs(g1 - want) > 0.02f * std::max(want, 0.01f))
      wrong(s_player, "Left: the museum's level " + std::to_string(g1) + ", not " + std::to_string(want));
    else note(s_player, "the master volume " + std::to_string(v0) + "% to " + std::to_string(v1) + "% by Left, its level with it");
    P.gain0 = g1;
  });
  pad_stage(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  run([this, probe, wrong, note, s_player] {
    MuseumProbe &P = *probe;
    if (settings_.master_volume != P.volume0) wrong(s_player, "the pad's Right: the master volume " + std::to_string(settings_.master_volume));
    else note(s_player, "back to " + std::to_string(P.volume0) + "% by the pad's Right");
    std::string warn;
    if (load_settings(opt_.data, warn).master_volume != P.volume0) wrong(s_player, "the master volume NOT kept in settings.toml");
  });

  if (ibara) {
    // ---- first-visit, its end: the pictures made, the catalogue kept. ----
    S_.push_back([this, probe, track] {
      track();
      return museum_view_.pictures_ready || !museum_job_on_ || SDL_GetTicksNS() - probe->t0 > 150000000000ull;
    });
    run([this, probe, wrong, note, read_cat, report, s_visit] {
      MuseumProbe &P = *probe;
      read_cat();
      note(s_visit, P.cat_note);
      if (!museum_view_.pictures_ready) wrong(s_visit, "the pictures NOT made");
      if (!P.making_seen) wrong(s_visit, "NOT said to be being made");
      if (museum_from_cache_) wrong(s_visit, "taken from a cache on a first visit");
      if (!P.sounds_first) wrong(s_visit, "the music NOT playable before the pictures");
      int rises = 0, rises_early = 0;
      for (size_t i = 1; i < P.progress.size(); ++i) rises_early += P.progress[i] > P.progress[i - 1];
      for (size_t i = 1; i < P.progress_all.size(); ++i) rises += P.progress_all[i] > P.progress_all[i - 1];
      for (size_t i = 1; i < P.progress_all.size(); ++i)
        if (P.progress_all[i] < P.progress_all[i - 1]) {
          wrong(s_visit, "how far it is went BACK");
          break;
        }
      if (rises < 3) wrong(s_visit, "how far it is rose only " + std::to_string(rises) + " times while the pictures were made");
      note(s_visit, "how far it is rose " + std::to_string(rises) + " times while the pictures were made (" +
                        std::to_string(rises_early) + " by the music's coming), to " +
                        std::to_string(static_cast<int>((P.progress_all.empty() ? 0 : P.progress_all.back()) * 100)) + "%");
      // The sounds read early, as the catalogue has them.
      bool same = P.cat_read && P.cat.sounds.size() == P.early.size() && P.early.size() == museum_view_.sounds.size();
      for (size_t i = 0; same && i < P.cat.sounds.size(); ++i)
        same = P.cat.sounds[i].title == P.early[i].title && P.cat.sounds[i].phrase == P.early[i].phrase &&
               P.cat.sounds[i].samples == P.early[i].samples && P.cat.sounds[i].crc == P.early[i].crc &&
               museum_view_.sounds[i].title == P.early[i].title;
      if (!same) wrong(s_visit, "the sounds read early are NOT the catalogue's");
      if (P.shown.size() != museum_view_.pictures.size()) wrong(s_visit, "the page's pictures are NOT the catalogue's");
      for (size_t i = 0; i < museum_view_.pictures.size() && i < P.shown.size(); ++i)
        if (museum_view_.pictures[i].title != P.shown[i]->title) wrong(s_visit, "picture " + std::to_string(i + 1) + " is NOT the cache's");
      report(s_visit);
    });
  }

  // ---- pictures: with a piece of music going on, to the pictures by the pad's LB. ----
  run([this, probe] {
    MuseumProbe &P = *probe;
    P.music = -1;
    for (size_t i = 0; i < museum_sounds_.size() && P.music < 0; ++i)
      if (museum_sounds_[i].kind == SoundKind::kMusic && museum_sounds_[i].samples > 16000 * 8) P.music = static_cast<int>(i);
    if (P.music >= 0) museum_play(P.music);
  });
  pad_stage(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
  S_.push_back(wait(40));
  run([this, probe, wrong, note, s_player, s_pictures] {
    MuseumProbe &P = *probe;
    if (ui_->museum_room() != 0) wrong(s_pictures, "the pad's LB did NOT go to the pictures");
    if (P.music < 0) wrong(s_player, "NO piece of music of eight seconds or more");
    P.given_mark = museum_given_;
    P.given_mark_ns = P.tick_ns = SDL_GetTicksNS();
    P.owed = 0;
    P.loops = P.dry_loops = 0;
    P.longest_ns = 0;
    P.least_queued = -1;
    P.i = 0;
    P.sub = P.t = 0;
    P.count = static_cast<int>(museum_view_.pictures.size());
    if (P.count == 0) wrong(s_pictures, "NO pictures");
    note(s_pictures, std::to_string(P.count) + " pictures");
  });
  // Each by keys (Right), from the first round to the first again; then by the pad (Left), round back.
  S_.push_back(owing([probe, wrong, key, pad_set, check_picture, s_pictures] {
    MuseumProbe &P = *probe;
    const int n = P.count;
    if (n == 0) return true;
    // Step k of 2n + 1: 0 the first as opened; 1..n by keys; n+1..2n by the pad.
    const int k = P.i;
    if (k > 2 * n) return true;
    const bool by_pad = k > n;
    const int want = k == 0 ? 0 : !by_pad ? k % n : (n - (k - n)) % n;
    if (P.sub == 0) {
      if (k > 0) {
        if (by_pad) pad_set(SDL_GAMEPAD_BUTTON_DPAD_LEFT, true);
        else key(SDL_SCANCODE_RIGHT);
      }
      P.sub = 1;
      P.t = 0;
      return false;
    }
    ++P.t;
    if (P.t == 3 && by_pad) pad_set(SDL_GAMEPAD_BUTTON_DPAD_LEFT, false);
    if (P.t < 24) return false;  // the turn's slide over
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    check_picture(s_pictures, want, k == 0 ? "as opened" : by_pad ? "by the pad" : "by keys", true, rgb, w, h);
    if (k >= 1 && k <= n) P.pictures.add(rgb, w, h);
    P.i++;
    P.sub = 0;
    return P.i > 2 * n;
  }));
  // An animated one, seen moving.
  S_.push_back(owing([this, probe] {
    MuseumProbe &P = *probe;
    P.animated = -1;
    for (size_t i = 0; i < museum_view_.pictures.size() && P.animated < 0; ++i)
      if (museum_view_.pictures[i].frames.size() > 1) P.animated = static_cast<int>(i);
    if (P.animated >= 0) ui_->set_selection(Page::kMuseum, P.animated);
    P.anim_frames.clear();
    P.t = 0;
    return true;
  }));
  S_.push_back(owing(wait(30)));
  S_.push_back(owing([this, probe, wrong, check_picture, s_pictures] {
    MuseumProbe &P = *probe;
    if (P.animated < 0) return true;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    if (P.t % 5 == 0) {
      const size_t before = P.wrong[s_pictures].size();
      check_picture(s_pictures, P.animated, "moving", true, rgb, w, h);
      P.anim_frames.insert(ui_->museum_shown().frame);
      if (P.wrong[s_pictures].size() != before) return true;
    }
    return ++P.t >= 150;
  }));
  // The music on, on the pictures, until 2 s are owed: over a shorter stretch (an idle computer turns them all in under
  // a second) the queue's 0.3 s would hide music fed slower than its pace.
  S_.push_back(owing([probe] { return probe->music < 0 || probe->owed >= 2.0; }));
  run([this, probe, owe, wrong, note, report, s_pictures, s_player] {
    MuseumProbe &P = *probe;
    owe();
    if (P.animated < 0) {
      note(s_pictures, "none animated");
    } else {
      const size_t frames = museum_view_.pictures[static_cast<size_t>(P.animated)].frames.size();
      if (P.anim_frames.size() < std::min<size_t>(2, frames)) wrong(s_pictures, "the animated picture did NOT move");
      note(s_pictures, "\"" + museum_view_.pictures[static_cast<size_t>(P.animated)].title + "\" moving: " +
                           std::to_string(P.anim_frames.size()) + " of its " + std::to_string(frames) + " frames seen, each the catalogue's");
    }
    note(s_pictures, "every one opened by keys and by the pad, at a whole-number scale, upright, its pixels the catalogue's");
    const std::string file = prefix(opt_.selftest_phase) + "pictures.png";
    if (P.pictures.write(st_->out / file)) P.shot[s_pictures] = file;
    report(s_pictures);
    // The music went on meanwhile.
    // The device plays in real time (the dummy one too), the loop goes as fast as it can: what was given since is
    // measured against what could have been, each loop's time up to what the queue holds (a loop of this stretch reads
    // and compares whole pictures; on a crowded computer one can outlast the queue, and the device runs dry for a time
    // nobody can give it back), at least three quarters of it given (39.4 of 39.5 s owed in a stretch of 79 s here,
    // loops of up to 9 s among them; the music fed at 0.6 times its pace fails). What was given is short of what was
    // played by no more than the queue's fall from the stretch's start to its end (0.3 s at most): with at least 2 s
    // owed that is inside the quarter's slack, 0.1 s more for the rest. Music fed at 0.6 times its pace gives 1.2 of
    // 2 s, short of the 1.4 asked.
    if (P.music >= 0) {
      const double secs = static_cast<double>(SDL_GetTicksNS() - P.given_mark_ns) / 1e9;
      const double heard = static_cast<double>(museum_given_ - P.given_mark) / MuseumView::kRate;
      char b[260];
      std::snprintf(b, sizeof b,
                    " (%.1f s of it given in %.1f s, %.1f s owed: %d of %d loops longer than the %.1f s the queue holds, "
                    "the longest %.2f s; at least %d samples queued at a loop's start)",
                    heard, secs, P.owed, P.dry_loops, P.loops, static_cast<double>(MuseumView::kAhead) / MuseumView::kRate,
                    static_cast<double>(P.longest_ns) / 1e9, P.least_queued);
      if (museum_view_.playing != P.music) wrong(s_player, "the music did NOT go on while the pictures were turned");
      else if (museum_given_ <= P.given_mark || heard < 0.75 * P.owed - 0.1)
        wrong(s_player, std::string("the music did NOT move on while the pictures were turned") + b);
      else note(s_player, "\"" + museum_sounds_[static_cast<size_t>(P.music)].title + "\" went on while the pictures were turned" + b);
    }
    ui_->set_selection(Page::kMuseum, 0);
    ui_->mouse_move(10, 10);  // the interface, gone in the wait without input, back for the piece's note
  });
  S_.push_back(wait(30));
  run([this, wrong, measured, drawn, s_player] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const std::vector<InkBox> boxes = measured(rgb, w, h);
    bool note_seen = false;
    for (const InkBox &b : boxes) note_seen = note_seen || b.region == "the piece playing";
    if (museum_view_.playing >= 0 && !note_seen) wrong(s_player, "the piece playing NOT said over the pictures");
    (void)drawn;
  });

  // ---- zoom-hide ----
  run([this, probe] {
    probe->t = ui_->museum_shown().zoom;
    probe->i = ui_->museum_shown().zoom_max;
  });
  key_stage(SDL_SCANCODE_UP);
  S_.push_back(wait(110));  // larger than its stage, the interface goes from over it after a second
  run([this, probe, wrong, note, check_picture, s_zoom] {
    MuseumProbe &P = *probe;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    check_picture(s_zoom, 0, "zoomed in", false, rgb, w, h);
    const int z = ui_->museum_shown().zoom;
    if (P.t < P.i && z != P.t + 1) wrong(s_zoom, "Up: " + std::to_string(z) + " times, not " + std::to_string(P.t + 1));
    if (P.t >= P.i && z != P.t) wrong(s_zoom, "Up past the most: " + std::to_string(z) + " times");
    note(s_zoom, "Up: " + std::to_string(P.t) + " to " + std::to_string(z) + " times (the most " + std::to_string(P.i) + ")");
  });
  pad_stage(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
  S_.push_back(wait(2));
  run([this, probe, wrong, note, s_zoom] {
    MuseumProbe &P = *probe;
    const int z = ui_->museum_shown().zoom;
    if (z != P.t) wrong(s_zoom, "the pad's Down: " + std::to_string(z) + " times, not " + std::to_string(P.t));
    else note(s_zoom, "the pad's Down back to " + std::to_string(z));
  });
  // Down to 1 and once more; up to the most and once more.
  for (int r = 0; r < 10; ++r) key_stage(SDL_SCANCODE_DOWN);
  S_.push_back(wait(4));
  run([this, wrong, check_picture, s_zoom] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    check_picture(s_zoom, 0, "at the least", false, rgb, w, h);
    if (ui_->museum_shown().zoom != 1) wrong(s_zoom, "Down to the least: " + std::to_string(ui_->museum_shown().zoom) + " times");
  });
  for (int r = 0; r < 16; ++r) key_stage(SDL_SCANCODE_UP);
  S_.push_back(wait(110));
  run([this, probe, wrong, note, check_picture, s_zoom] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    check_picture(s_zoom, 0, "at the most", false, rgb, w, h);
    const Ui::MuseumShown s = ui_->museum_shown();
    if (s.zoom != std::min(s.zoom_max, 17)) wrong(s_zoom, "Up to the most: " + std::to_string(s.zoom) + " times of " + std::to_string(s.zoom_max));
    if (s.zoom_max < probe->t) wrong(s_zoom, "the most less than the scale it opened at");
    if (s.chrome > 0.001f && (s.rect.w > static_cast<float>(w) * 0.6f || s.rect.h > static_cast<float>(h) * 0.7f))
      wrong(s_zoom, "zoomed past its stage, the interface still over it after two seconds");
    note(s_zoom, "1 to " + std::to_string(s.zoom) + " times, no further, the pixels the picture's at each (the interface "
                 "gone from over it within two seconds)");
    const std::string file = prefix(opt_.selftest_phase) + "zoom.png";
    if (!rgb.empty() && write_png(st_->out / file, rgb, w, h)) probe->shot[s_zoom] = file;
  });
  // A turn: the scale its own again. Then nothing for five seconds: the interface goes.
  key_stage(SDL_SCANCODE_RIGHT);
  S_.push_back(wait(5 * 60));
  run([this, probe, wrong, note, measured, s_zoom] {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    const std::vector<InkBox> boxes = measured(rgb, w, h);
    const Ui::MuseumShown s = ui_->museum_shown();
    const int n = static_cast<int>(probe->shown.size());
    if (s.chrome > 0.001f) wrong(s_zoom, "the interface did NOT go after five seconds");
    if (!boxes.empty()) wrong(s_zoom, std::to_string(boxes.size()) + " lines of words left, \"" + boxes[0].text + "\" first");
    if (n > 1 && s.picture != 1) wrong(s_zoom, "the turn did NOT turn");
    if (n > 1 && s.picture >= 0 && s.picture < n) {
      const MuseumPicture &p = *probe->shown[static_cast<size_t>(s.picture)];
      const ArtImage &im = p.frames[static_cast<size_t>(std::clamp(s.frame, 0, static_cast<int>(p.frames.size()) - 1))];
      if (picture_match(rgb, w, h, im, s.rect, std::max(1, s.zoom)) < 0.97f) wrong(s_zoom, "the picture NOT there alone");
    }
    note(s_zoom, "after five seconds without input the interface gone, the picture alone");
    write_png(st_->out / (prefix(opt_.selftest_phase) + "alone.png"), rgb, w, h);
  });
  pad_stage(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  run([this, probe, wrong, note, s_zoom] {
    const Ui::MuseumShown s = ui_->museum_shown();
    if (s.chrome < 0.99f) wrong(s_zoom, "the interface did NOT come back with a turn");
    if (probe->shown.size() > 2 && s.picture != 2) wrong(s_zoom, "the pad's Right did NOT turn");
    else note(s_zoom, "back with a turn of the pad");
  });
  key_stage(SDL_SCANCODE_RETURN);
  S_.push_back(wait(50));
  run([this, wrong, note, s_zoom] {
    if (ui_->museum_shown().chrome > 0.001f) wrong(s_zoom, "Enter did NOT put the interface away");
    else note(s_zoom, "put away by Enter");
  });
  key_stage(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(2));
  run([this, wrong, note, report, s_zoom] {
    if (ui_->page() != Page::kMuseum) wrong(s_zoom, "Esc with the interface away LEFT the page");
    else if (ui_->museum_shown().chrome < 0.99f) wrong(s_zoom, "Esc did NOT bring the interface back");
    else note(s_zoom, "back by Esc, on the page");
    report(s_zoom);
  });

  // ---- layouts: both rooms, wide and upright, both languages, a piece playing. ----
  run([this, probe] {
    MuseumProbe &P = *probe;
    if (P.music >= 0 && museum_view_.playing != P.music) museum_play(P.music);
    ui_->set_selection(Page::kMuseum, 0);
  });
  for (int room = 0; room < 2; ++room) {
    run([this, room] { ui_->set_museum_room(room); });
    S_.push_back(wait(50));
    run([this, probe, wrong, measured, room, s_layouts] {
      MuseumProbe &P = *probe;
      const std::string keep = language();
      const bool pad_before = ui_->pad_in_use();
      // And a handheld's 1280 x 800 with a pad in use: no capitals under kLeastCap, no key of the keyboard named.
      for (const SDL_Point sz : {SDL_Point{1920, 1080}, SDL_Point{1080, 1920}, SDL_Point{1280, 800}})
        for (const char *lang : {"en", "ja"}) {
          const bool handheld = sz.x == 1280;
          test_canvas_ = sz;
          set_language(lang);
          ui_->set_device(handheld || pad_before ? Device::kPad : Device::kKeyboard);
          std::vector<uint8_t> rgb;
          int w = 0, h = 0;
          measured(rgb, w, h);  // laid out at this size first (the strip and the list glide to their places)
          const std::vector<InkBox> boxes = measured(rgb, w, h);
          const std::string at = std::string(room ? "music " : "pictures ") + lang + " " + std::to_string(sz.x) + "x" +
                                 std::to_string(sz.y) + ": ";
          for (const std::string &q : ink_problems(boxes, w, h)) wrong(s_layouts, at + q);
          if (handheld)
            for (const InkBox &b : boxes) {
              if (b.cap > 0 && b.cap < kLeastCap - 0.25f)
                wrong(s_layouts, at + "\"" + b.text + "\" its capitals " + std::to_string(b.cap) + " px high");
              if (const std::string k = selftest::key_named(b.text); !k.empty())
                wrong(s_layouts, at + "\"" + b.text + "\" names the key " + k + " with a pad in use");
            }
          if (w != sz.x || h != sz.y) wrong(s_layouts, at + "the canvas " + std::to_string(w) + " x " + std::to_string(h));
          if (room == 0) {
            const Ui::MuseumShown s = ui_->museum_shown();
            if (s.picture < 0) wrong(s_layouts, at + "NO picture");
            else if (s.rect.x < 0 || s.rect.y < 0 || s.rect.x + s.rect.w > static_cast<float>(w) || s.rect.y + s.rect.h > static_cast<float>(h))
              wrong(s_layouts, at + "the picture NOT whole on the screen");
            for (const InkBox &b : boxes)
              if (s.picture >= 0 && overlaps(b.ink, s.rect)) {
                wrong(s_layouts, at + "\"" + b.text + "\" over the picture");
                break;
              }
            if (s.picture >= 0 && s.picture < static_cast<int>(P.shown.size())) {
              const MuseumPicture &p = *P.shown[static_cast<size_t>(s.picture)];
              const ArtImage &im = p.frames[static_cast<size_t>(std::clamp(s.frame, 0, static_cast<int>(p.frames.size()) - 1))];
              if (picture_match(rgb, w, h, im, s.rect, std::max(1, s.zoom)) < 0.97f) wrong(s_layouts, at + "the picture NOT as the catalogue has it");
            }
          } else {
            bool title = false;
            if (museum_view_.playing >= 0)
              for (const InkBox &b : boxes) title = title || b.text.find(museum_view_.sounds[static_cast<size_t>(museum_view_.playing)].title.substr(0, 6)) != std::string::npos;
            if (museum_view_.playing >= 0 && !title) wrong(s_layouts, at + "the piece playing NOT named");
          }
          const std::string file = prefix(opt_.selftest_phase) + "layout-" + (room ? "music-" : "pictures-") +
                                   std::to_string(sz.x) + "-" + lang + ".png";
          if (!rgb.empty()) write_png(st_->out / file, rgb, w, h);
          if (room == 0 && sz.x == 1920 && lang == std::string("en")) P.shot["layouts"] = file;
        }
      test_canvas_ = {1920, 1080};
      set_language(keep);
      ui_->set_device(pad_before ? Device::kPad : Device::kKeyboard);
    });
  }
  run([probe, note, report, s_layouts] {
    MuseumProbe &P = *probe;
    P.shot[s_layouts] = P.shot["layouts"];
    note(s_layouts, "both rooms at 1920 x 1080, 1080 x 1920 and 1280 x 800 (a pad in use: capitals at least 12 px, no key of the "
                    "keyboard named), in English and Japanese, every line of words measured");
    report(s_layouts);
  });

  // ---- mouse (Ibara): the rooms' tabs, a picture of the strip, a sound's row, loop and once, the volume's track. ----
  if (ibara) {
    const std::string s_mouse = names[7];
    // Where the last draw put a target; clicked at its middle (or `at` of its width), after a draw of the page.
    auto click = [this, wrong, s_mouse](int kind, int index, float at, const std::string &what) {
      render();
      SDL_FRect r{};
      if (!ui_->hit_rect(kind, index, r)) {
        wrong(s_mouse, what + " NOT drawn");
        return false;
      }
      ui_->mouse_down(r.x + r.w * at, r.y + r.h / 2, SDL_BUTTON_LEFT);
      return true;
    };
    run([click] { click(MuseumView::kHitTab, 0, 0.5f, "the Pictures tab"); });
    S_.push_back(wait(40));
    run([this, probe, click, wrong, s_mouse] {
      if (ui_->museum_room() != 0) wrong(s_mouse, "a click on the Pictures tab did NOT open the pictures");
      const int to = std::min(3, static_cast<int>(probe->shown.size()) - 1);
      probe->i = to;
      if (to > 0) click(MuseumView::kHitThumb, to, 0.5f, "picture " + std::to_string(to + 1) + " in the strip");
    });
    S_.push_back(wait(30));
    run([this, probe, click, wrong, note, s_mouse] {
      if (probe->i > 0 && ui_->museum_shown().picture != probe->i)
        wrong(s_mouse, "a click on picture " + std::to_string(probe->i + 1) + " in the strip showed picture " +
                           std::to_string(ui_->museum_shown().picture + 1));
      else note(s_mouse, "a click in the strip turned to picture " + std::to_string(probe->i + 1));
    });
    // A click on the picture is Confirm: with the interface gone by itself it brings it back, then puts it away.
    S_.push_back([this] { return ui_->museum_shown().chrome <= 0.001f || st_->stage_frames > 900; });
    run([this, click, wrong, s_mouse] {
      if (ui_->museum_shown().chrome > 0.001f) wrong(s_mouse, "the interface did NOT go by itself before the picture was clicked");
      click(MuseumView::kHitStage, 0, 0.5f, "the picture");
    });
    S_.push_back(wait(2));
    run([this, click, wrong, s_mouse] {
      if (ui_->museum_shown().chrome < 0.99f) wrong(s_mouse, "a click on the picture did NOT bring the interface back");
      click(MuseumView::kHitStage, 0, 0.5f, "the picture");
    });
    S_.push_back(wait(45));  // the fade (0.6 s) over, but not the wait before it goes by itself (3.5 s)
    run([this, click, wrong, note, s_mouse] {
      if (ui_->museum_shown().chrome > 0.001f) wrong(s_mouse, "a second click on the picture did NOT put the interface away");
      else note(s_mouse, "the interface gone by itself, a click on the picture brought it back, another put it away");
      ui_->mouse_move(10, 10);  // the pointer moved: the interface back, its tabs there to click
    });
    S_.push_back(wait(40));
    run([click] { click(MuseumView::kHitTab, 1, 0.5f, "the Music tab"); });
    S_.push_back(wait(40));
    run([this, probe, click, wrong, note, s_mouse] {
      if (ui_->museum_room() != 1) wrong(s_mouse, "a click on the Music tab did NOT open the music");
      else note(s_mouse, "the tabs clicked, each room opened");
      // A row on the list that is not playing.
      render();
      probe->count = -1;
      SDL_FRect r{};
      for (int i = 0; i < static_cast<int>(museum_view_.sounds.size()) && probe->count < 0; ++i)
        if (i != museum_view_.playing && ui_->hit_rect(MuseumView::kHitRow, i, r)) probe->count = i;
      if (probe->count < 0) wrong(s_mouse, "NO row of the list drawn");
      else click(MuseumView::kHitRow, probe->count, 0.5f, "a row");
    });
    S_.push_back(wait(2));
    run([this, probe, click, wrong, note, measured, s_mouse] {
      if (probe->count >= 0 && (museum_view_.playing != probe->count || ui_->museum_sound() != probe->count))
        wrong(s_mouse, "a click on sound " + std::to_string(probe->count + 1) + "'s row did NOT play it");
      else if (probe->count >= 0) note(s_mouse, "a click on a row played its sound");
      // On the piece playing, Confirm stops it: the keys along the foot say so (and Play on another row).
      // The word drawn beside Confirm's key, as the strings have it (the letters' case aside).
      const auto confirm_word = [this, measured] {
        const auto same = [](const std::string &a, const std::string &b) {
          return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                   return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
                 });
        };
        std::vector<uint8_t> rgb;
        int w = 0, h = 0;
        std::string word;
        for (const InkBox &b : measured(rgb, w, h))
          for (const S s : {S::kMuseumStop, S::kMuseumPlay})
            if (same(b.text, tr(s))) word = tr(s);
        return word;
      };
      const std::string on_it = confirm_word();
      if (on_it != tr(S::kMuseumStop)) wrong(s_mouse, "on the piece playing the keys say \"" + on_it + "\", NOT \"" + tr(S::kMuseumStop) + "\"");
      const int keep = ui_->museum_sound();
      const int other = keep + 1 < static_cast<int>(museum_view_.sounds.size()) ? keep + 1 : keep - 1;
      ui_->set_museum_sound(other);
      const std::string off_it = confirm_word();
      ui_->set_museum_sound(keep);
      if (off_it != tr(S::kMuseumPlay)) wrong(s_mouse, "on another row the keys say \"" + off_it + "\", NOT \"" + tr(S::kMuseumPlay) + "\"");
      else if (on_it == tr(S::kMuseumStop)) note(s_mouse, "the keys say Stop on the piece playing, Play on another");
      click(MuseumView::kHitMode, 1, 0.5f, "Once");
    });
    S_.push_back(wait(2));
    run([this, click, wrong, s_mouse] {
      if (museum_view_.loop) wrong(s_mouse, "a click on Once did NOT choose once");
      click(MuseumView::kHitMode, 0, 0.5f, "Loop");
    });
    S_.push_back(wait(2));
    run([this, click, wrong, note, s_mouse] {
      if (!museum_view_.loop) wrong(s_mouse, "a click on Loop did NOT choose loop");
      else note(s_mouse, "Once and Loop clicked, each chosen");
      click(MuseumView::kHitVolume, 0, 0.5f, "the master volume's track");
    });
    S_.push_back(wait(2));
    run([this, probe, click, wrong, s_mouse] {
      probe->t = settings_.master_volume;
      click(MuseumView::kHitVolume, 0, static_cast<float>(probe->volume0) / 100.0f, "the master volume's track");
    });
    S_.push_back(wait(2));
    run([this, probe, wrong, note, report, s_mouse] {
      if (probe->t != 50) wrong(s_mouse, "a click at the middle of the volume's track set " + std::to_string(probe->t) + "%");
      if (settings_.master_volume != probe->volume0)
        wrong(s_mouse, "a click at " + std::to_string(probe->volume0) + "% of the track set " + std::to_string(settings_.master_volume) + "%");
      else note(s_mouse, "the volume's track clicked: 50%, then " + std::to_string(probe->volume0) + "% again");
      report(s_mouse);
    });
  }

  // ---- entry, its end: Back to the title (the sound stopped), then the pad opens it again. ----
  run([this] { ui_->set_museum_room(0); });
  S_.push_back(wait(4));
  key_stage(SDL_SCANCODE_ESCAPE);
  S_.push_back(wait(3));
  run([this, wrong, note, s_entry, s_player] {
    if (ui_->page() != Page::kTitle) wrong(s_entry, "Esc did NOT go back to the title menu");
    if (museum_view_.playing >= 0 || museum_player_ || audio_.museum_queued() > 0)
      wrong(s_player, "the sound did NOT stop when the page was left");
    else note(s_player, "stopped when the page was left");
    if (ui_->selection(Page::kTitle) != 3) wrong(s_entry, "back on the title menu, NOT on the Collection entry");
    else note(s_entry, "left by Esc to the title menu, on its entry");
  });
  pad_stage(SDL_GAMEPAD_BUTTON_SOUTH);
  S_.push_back(wait(4));
  run([this, wrong, note, report, s_entry, s_player] {
    if (ui_->page() != Page::kMuseum) wrong(s_entry, "the pad's A did NOT open the museum");
    else if (!museum_view_.pictures_ready || museum_job_on_) wrong(s_entry, "opened again, NOT there at once");
    else note(s_entry, "opened again by the pad's A, there at once");
    report(s_player);
  });
  pad_stage(SDL_GAMEPAD_BUTTON_EAST);
  S_.push_back(wait(3));
  run([this, wrong, note, report, s_entry] {
    if (ui_->page() != Page::kTitle) wrong(s_entry, "the pad's B did NOT go back to the title menu");
    else note(s_entry, "left by the pad's B");
    report(s_entry);
  });
  S_.push_back(wait(2));
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

namespace {

[[maybe_unused]] const bool kGroupSteps = selftest_steps(
    [](int p) { return p >= kMuseumScreenPhase && p <= kMuseumScreenPlayPhase; }, &App::group_steps<MuseumScreenSteps>);
// A game a group, side by side (three starts in one would take some two minutes and more).
[[maybe_unused]] const bool kMuseumScreenGroup = selftest_group("museum-screen", 450, [](SelftestRun &r) {
  museum_screen_selftests(r.log, r.options, r.art, kMuseumScreenPhase);
});
[[maybe_unused]] const bool kMuseumScreenBlkGroup = selftest_group("museum-screen-blk", 460, [](SelftestRun &r) {
  museum_screen_selftests(r.log, r.options, r.art, kMuseumScreenBlkPhase);
});
[[maybe_unused]] const bool kMuseumScreenPinkGroup = selftest_group("museum-screen-pink", 470, [](SelftestRun &r) {
  museum_screen_selftests(r.log, r.options, r.art, kMuseumScreenPinkPhase);
});
[[maybe_unused]] const bool kMuseumScreenPlayGroup = selftest_group("museum-screen-play", 480, [](SelftestRun &r) {
  museum_screen_selftests(r.log, r.options, r.art, kMuseumScreenPlayPhase);
});

}  // namespace

}  // namespace rg
