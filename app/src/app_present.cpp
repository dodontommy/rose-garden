// The picture (app.h): what the menus are told, the canvas drawn and put on the window, the Display page's preview,
// and screenshots.
#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app_parts.h"
#include "ink_log.h"
#include "log_info.h"
#include "machine_engine.h"
#include "power_on_clock.h"
#include "run_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"
#include "utf8.h"

namespace rg {

using namespace app_parts;

bool App::ensure_canvas() {
  // Called with the window as the render target. The self-test pictures what a 1920 x 1080 display shows (or the
  // upright display its start sets).
  int w = test_canvas_.x, h = test_canvas_.y;
  if (selftest_mode() && st_ && st_->canvas_follows_screen && settings_.fullscreen()) {
    // The start of the guide's screen page: full screen on the made-up screen the window was asked onto, as a player's
    // window would be, so the menus lay themselves out for it.
    const int i = screen_index(window_display());
    if (i >= 0) {
      w = screens_[static_cast<size_t>(i)].pixel_w();
      h = screens_[static_cast<size_t>(i)].pixel_h();
    }
  }
  if (!selftest_mode() && !SDL_GetCurrentRenderOutputSize(renderer_, &w, &h)) return false;
  if (w <= 0 || h <= 0) return false;
  if (!canvas_ || w != canvas_w_ || h != canvas_h_) {
    if (canvas_) SDL_DestroyTexture(canvas_);
    canvas_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    canvas_w_ = w;
    canvas_h_ = h;
    if (!canvas_) return false;
    SDL_SetTextureScaleMode(canvas_, SDL_SCALEMODE_NEAREST);
  }
  return true;
}

UiState App::ui_state() const {
  UiState s;
  s.game = game_;
  s.set_path = set_shown_;
  if (game_)
    if (const auto it = set_inner_.find(game_->id); it != set_inner_.end()) s.set_inner = it->second;
  if (game_) {
    const auto given = opt_.roms.find(game_->id);
    s.set_given = (given != opt_.roms.end() && shown_path(given->second) == set_shown_) ||
                  (opt_.game && shown_path(*opt_.game) == set_shown_);
  }
  s.machine_running = machine_ != nullptr;
  s.cpu_engine = machine_ ? engine_use_ : CpuEngineUse::kNone;
  s.run_ahead_most = run_ahead_most();
  s.machine_frame = machine_ ? machine_->frame() : 0;
  s.game_tex = game_tex_;
  s.game_drawn = game_drawn_;
  s.game_rect = game_rect_;
  s.footprint = layout_.footprint;
  s.screen_preview = ui_->wants_screen_preview() ? preview_half_ : nullptr;
  s.screen_full = ui_->wants_screen_preview() ? preview_ : nullptr;
  s.screen_w = canvas_w_;
  s.screen_h = canvas_h_;
  s.bullet_still = still_tex_;
  s.bullet_still_sample = !still_.ok;
  if (still_.ok && machine_ && still_.frame <= machine_->frame() + 2 && still_.frame + 2 >= machine_->frame() &&
      game_rect_.w > 0) {
    // Its middle on the upright picture, on the canvas where the game is drawn, turned as the game is.
    const float px = game_rect_.x + static_cast<float>(still_.cx) * game_rect_.w / kGameWidth;
    const float py = game_rect_.y + static_cast<float>(still_.cy) * game_rect_.h / kGameHeight;
    const float mx = game_rect_.x + game_rect_.w / 2, my = game_rect_.y + game_rect_.h / 2;
    const float a = static_cast<float>(settings_.rotation) * 3.14159265f / 180.0f;
    s.bullet_focus = true;
    s.bullet_focus_x = mx + (px - mx) * std::cos(a) - (py - my) * std::sin(a);
    s.bullet_focus_y = my + (px - mx) * std::sin(a) + (py - my) * std::cos(a);
  }
  s.screens = screens_;
  s.screen_on = window_display();
  s.screen_ask_left = keep_.on ? std::max(0.0f, keep_.until - ui_now()) : -1.0f;
  if (gadget_on_) {
    const SDL_Point g = gadget_screen_size();
    s.gadget_screen = screen_index(gadget_on_) + 1;
    s.gadget_w = g.x;
    s.gadget_h = g.y;
    s.gadget_preview = ui_->wants_screen_preview() ? gadget_preview_ : nullptr;
  }
  s.art_progress = art_job_.running() ? art_job_.progress() : -1.0f;
  s.restart_progress = restart_.on && machine_ ? static_cast<float>(machine_->frame()) /
                                                     static_cast<float>(std::max<uint64_t>(1, restart_.show_at))
                                               : 0.0f;
  if (seek_.on && machine_)
    s.restart_progress = static_cast<float>(machine_->frame()) / static_cast<float>(std::max<uint64_t>(1, seek_.to));
  s.seeking = seek_.on;
  if (ui_->page() == Page::kRankStory) {
    s.rank_views = rank_.views;
    s.rank_reading = rank_.job.valid();
    s.rank_progress = rank_.progress ? rank_.progress->load() : 0.0f;
    s.rank_problem = rank_.problem;
    s.rank_when = rank_.when;
    s.rank_live = rank_.live;
    s.rank_watchable = rank_.live ? rec_.credit && !player_ : !rank_.replay.empty();
  }
  s.rank_note = mode_ == Mode::kGame && rank_note_on();
  if (s.rank_note) {
    // The key: the keyboard's first, and with a pad connected the pad's beside it.
    const Binding &b = settings_.controls.bind[static_cast<size_t>(bind_index(Sys::kRankStory))];
    if (!b.keys.empty()) s.rank_key = key_label(b.keys.front());
    if (input_.pad(0) && !b.pad.empty()) s.rank_key += (s.rank_key.empty() ? "" : " / ") + pad_label(b.pad.front());
  }
  s.pad_name = input_.pad_name();
  for (int p = 0; p < 2; ++p) {
    s.pads[static_cast<size_t>(p)] = input_.pad(p) ? input_.pad_name(p) : std::string();
    if (input_.pad(p) && s.pads[static_cast<size_t>(p)].empty()) s.pads[static_cast<size_t>(p)] = tr(S::kGamepad);
    s.pad_types[static_cast<size_t>(p)] = input_.pad_type(p);
  }
  s.pads_waiting = input_.waiting_pads();
  s.stage = hud_.stage;
  s.score = hud_.found ? hud_.score1 : -1;
  s.top = hud_.found ? hud_.top : -1;
  s.data_dir = path_to_utf8(opt_.data);
  s.card_art = cards_.textures(renderer_, opt_.data, machine_ ? game_ : nullptr, settings_.rom_set);
  if (ui_->page() == Page::kRecords) s.records = ach_.view(ui_->shelf_game() ? ui_->shelf_game()->id : game_id());
  s.museum = &museum_view_;
  // Save states and replays.
  if (mode_ == Mode::kMenu) {
    s.slots.resize(kStateSlots);
    for (int i = 0; i < kStateSlots; ++i) {
      const StateHead &h = slot_heads_[static_cast<size_t>(i)];
      SlotView &v = s.slots[static_cast<size_t>(i)];
      v.used = h.used;
      v.saved = shown_time(h.saved);
      v.saved_date = shown_date(h.saved);
      v.saved_clock = shown_clock(h.saved);
      v.stage = h.stage;
      v.score = h.score;
      v.casual = h.casual;
      v.problem = h.problem;
      v.picture = h.used ? slot_tex_[static_cast<size_t>(i)] : nullptr;
    }
    s.replays.reserve(replays_.size());
    for (const ReplayEntry &e : replays_) {
      ReplayView v;
      v.recorded = shown_time(e.head.recorded);
      v.recorded_date = shown_date(e.head.recorded);
      v.recorded_clock = shown_clock(e.head.recorded);
      v.length = shown_length(e.head.seconds());
      v.stage = e.head.stage;
      v.score = e.head.score;
      v.frames = e.head.frames;
      v.casual = e.head.casual;
      v.problem = e.problem;
      board_replay_view(e, v);  // shared, or kept from the board, or why it would not be ranked
      s.replays.push_back(std::move(v));
    }
    s.replay_picture = replay_tex_for_ >= 0 ? replay_tex_ : nullptr;
    s.replay_marks = sel_marks_;
    s.replay_marks_known = sel_marks_known_;
    s.replay_marks_for = sel_marks_for_;
  }
  s.saving = save_job_.valid();
  s.casual = rec_.casual && !player_;
  s.replay = player_.has_value();
  s.clip_mark_in = player_ ? mark_in_ : -1;
  s.clip_mark_out = player_ ? mark_out_ : -1;
  s.replay_from_board = player_.has_value() && board_watching_;
  if (mode_ == Mode::kMenu) s.board = board_view_;
  s.replay_exact = replay_exact_;
  if (player_) {
    s.replay_when = shown_time(playing_.recorded);
    s.replay_progress = machine_ ? std::clamp(static_cast<float>(machine_->frame()) /
                                                  static_cast<float>(std::max<uint64_t>(1, player_->frames())),
                                              0.0f, 1.0f)
                                 : 0.0f;
  }
  s.practice = practice_view();
  s.challenge = challenge_view();
  s.slow = slow_;
  s.stepping = stepping_;
  s.fast = fast_;
  auto first_key = [&](Sys k) {
    const Binding &b = settings_.controls.bind[static_cast<size_t>(bind_index(k))];
    // The pad's button while a pad is the last pressed (a handheld's), else the keyboard's key; none (no hint) for
    // a pad when only a key is bound to it.
    if (ui_->pad_in_use()) return b.pad.empty() ? std::string() : pad_label(b.pad.front());
    return b.keys.empty() ? std::string() : key_label(b.keys.front());
  };
  s.step_key = first_key(Sys::kFrameAdvance);
  s.fast_key = first_key(Sys::kFastForward);
  if (mode_ == Mode::kMenu && (ui_->page() == Page::kGameData || ui_->page() == Page::kGameSelect))
    s.data = game_data_view();
  s.refused_sets.resize(games().size());
  for (size_t i = 0; i < games().size(); ++i)
    if (const auto it = refused_sets_.find(games()[i].id); it != refused_sets_.end())
      s.refused_sets[i] = path_to_utf8(path_from_utf8(shown_path(it->second.path)).filename());
  if (offered_) s.update = {offered_->version, program_version(), offered_->file};
  s.updates_by_launcher = launcher_;
  s.update_checking = update_manual_ && update_.running();
  ghost_ui_state(s);  // Settings > Game's ghost, the line over play, a ghost being made
  return s;
}

bool App::marks_shown() const {
  const bool note = !note_.empty() && SDL_GetTicksNS() - note_ns_ < static_cast<uint64_t>(note_for_ * 1e9);
  // Racing a ghost, the marks' strip is kept for the whole of play, not only for the five seconds of each line: the
  // gadgets (planned round it upright) stay where they are at every stage and boss.
  return player_ || fast_ || slow_ || stepping_ || rec_.casual || practising() || note || marks_held_ ||
         rank_note_on() ||
         ghost_on() || ghost_line_shown();
}

// Upright, the sisters' silhouettes stand in the band below only while no gadget does.
static void place_band_figures(GameScreen &screen, const Gadgets &gadgets, const Settings &s, int w, int h) {
  const ScreenLayout l = layout_screen(s, w, h);
  if (!l.bands) return;
  bool below = false;
  for (const SDL_FRect &b : gadgets.plan(s, w, h).boxes()) below = below || (b.w > 0 && b.y >= l.band[1].y);
  screen.set_band_figures(!below);
}

void App::make_screen_preview() {
  auto make = [&](SDL_Texture *&tex, int w, int h) {
    float tw = 0, th = 0;
    if (tex && SDL_GetTextureSize(tex, &tw, &th) && static_cast<int>(tw) == w && static_cast<int>(th) == h) return tex;
    if (tex) SDL_DestroyTexture(tex);
    tex = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    return tex;
  };
  if (!make(preview_, canvas_w_, canvas_h_) || !make(preview_half_, canvas_w_ / 2, canvas_h_ / 2)) return;
  SDL_SetRenderTarget(renderer_, preview_);
  gadgets_.set_marks(false);  // the preview shows play as it is without a mark
  place_band_figures(screen_, gadgets_, settings_, canvas_w_, canvas_h_);
  screen_.draw(renderer_, game_tex_, settings_, canvas_w_, canvas_h_);
  {
    const InkLog::Mute picture(ink_log());  // their words are part of the picture here, not the page's
    gadgets_.draw(renderer_, text_, art_, settings_, canvas_w_, canvas_h_, SDL_GetTicksNS());
  }
  // Halved exactly (each pixel the mean of four), so the filter's lines average out rather than shimmer when the
  // menu draws it smaller still.
  SDL_SetRenderTarget(renderer_, preview_half_);
  SDL_SetTextureScaleMode(preview_, SDL_SCALEMODE_LINEAR);
  SDL_SetTextureBlendMode(preview_, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(renderer_, preview_, nullptr, nullptr);
  SDL_SetTextureScaleMode(preview_, SDL_SCALEMODE_NEAREST);
  SDL_SetTextureScaleMode(preview_half_, SDL_SCALEMODE_LINEAR);
  // With the gadgets on a screen of their own, the Gadgets page shows that screen: the dashboard, in play as it is
  // there, drawn at half its size.
  const SDL_Point g = gadget_screen_size();
  if (gadget_on_ && g.x > 1 && g.y > 1 && make(gadget_preview_, g.x / 2, g.y / 2)) {
    SDL_SetRenderTarget(renderer_, gadget_preview_);
    const InkLog::Mute picture(ink_log());
    use_palette(palette_of(game_));
    draw_dashboard_ground(renderer_, art_, g.x / 2, g.y / 2, DashScene::kGadgets);
    gadgets_.draw_dashboard(renderer_, text_, art_, settings_, g.x / 2, g.y / 2, SDL_GetTicksNS());
    SDL_SetTextureScaleMode(gadget_preview_, SDL_SCALEMODE_LINEAR);
  }
}

void App::render() {
  SDL_SetRenderTarget(renderer_, nullptr);
  if (!ensure_canvas()) return;
  // The menus, panels and screens in the colours of the game being shown (palette.h).
  use_palette(palette_of(game_));
  // Where the game goes: as the display settings say (screen.h), centred, turned by the rotation setting.
  layout_ = layout_screen(settings_, canvas_w_, canvas_h_);
  game_rect_ = layout_.view;
  if (mode_ == Mode::kGame) {
    SDL_SetRenderTarget(renderer_, canvas_);
    gadgets_.set_marks(marks_shown());
    place_band_figures(screen_, gadgets_, settings_, canvas_w_, canvas_h_);
    // What the ground is made of besides the screen and the gadgets: the game's colours and its art.
    const uint64_t outer = reinterpret_cast<uintptr_t>(&palette_of(game_)) * 31 +
                           static_cast<uint64_t>(art_.ok()) + static_cast<uint64_t>(art_.appeared_at * 1000.0f) * 7;
    {
      const auto c = cost_.part(LoopCost::kScreen);
      const uint64_t now = test_now_ ? test_now_ : SDL_GetTicksNS();
      if (plain_play_ || !play_canvas_.draw(renderer_, canvas_, screen_, gadgets_, text_, art_, settings_, game_tex_,
                                            canvas_w_, canvas_h_, now, outer)) {
        screen_.draw(renderer_, game_tex_, settings_, canvas_w_, canvas_h_);
        // The gadgets beside the playfield, over the screen as shown (never into the board's own picture).
        gadgets_.draw(renderer_, text_, art_, settings_, canvas_w_, canvas_h_, now);
      }
    }
    // Small marks over play: a replay and how far it is, the play speed, a casual credit.
    // And after a game over, the quiet note that the rank's story is a key away.
    // And racing a ghost, its line at each stage and boss.
    if (player_ || fast_ || slow_ || stepping_ || rec_.casual || practising() || rank_note_on() ||
        ghost_line_shown()) {
      const auto c = cost_.part(LoopCost::kMarks);
      ui_->draw_play_marks(ui_state(), canvas_w_, canvas_h_, ui_now());
    }
    // A replay's bar along the foot, while a key was touched lately (nothing of it while it is away).
    if (player_) {
      const auto c = cost_.part(LoopCost::kMarks);
      const ReplayBarView bar = replay_bar_view();
      if (bar.alpha > 0) ui_->draw_replay_bar(bar, canvas_w_, canvas_h_, ui_now());
      if (bar_.has_target) bar_.shown_once = true;  // the place asked for is on screen: the jump may come
    }
  } else if (mode_ == Mode::kMenu) {
    const auto c = cost_.part(LoopCost::kMenus);
    update_replay_picture();
    update_replay_marks();
    if (ui_->wants_screen_preview()) make_screen_preview();
    if (ui_->page() == Page::kSettings && ui_->tab() == 0) update_still_texture();
    SDL_SetRenderTarget(renderer_, canvas_);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    const UiState st = ui_state();
    ui_->draw(st, canvas_w_, canvas_h_, ui_now());
  } else {
    SDL_SetRenderTarget(renderer_, canvas_);
    message_fit_ = draw_message(renderer_, text_, canvas_w_, canvas_h_, message_, pick_ != nullptr);
  }
}

void App::present() {
  SDL_SetRenderTarget(renderer_, nullptr);
  if (canvas_) {
    int w = 0, h = 0;
    SDL_GetCurrentRenderOutputSize(renderer_, &w, &h);
    if (w == canvas_w_ && h == canvas_h_) {
      SDL_RenderTexture(renderer_, canvas_, nullptr, nullptr);
    } else {
      // The self-test's canvas is 1920 x 1080 whatever the hidden window is: show it fitted.
      const float s = std::min(static_cast<float>(w) / canvas_w_, static_cast<float>(h) / canvas_h_);
      const SDL_FRect dst{(w - canvas_w_ * s) / 2, (h - canvas_h_ * s) / 2, canvas_w_ * s, canvas_h_ * s};
      SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
      SDL_RenderClear(renderer_);
      SDL_RenderTexture(renderer_, canvas_, nullptr, &dst);
    }
  }
  int w = 0, h = 0;
  SDL_GetCurrentRenderOutputSize(renderer_, &w, &h);
  draw_note(w, h);
  SDL_RenderPresent(renderer_);
}

void App::draw_note(int w, int h) {
  // A note (a screenshot taken, a pad come or gone, a clip) for a moment over the window, never in a picture taken: at
  // the foot of the screen in play, at the top right over the menus (whose keys are at the foot); over as many lines as
  // it needs.
  const float age = static_cast<float>(static_cast<double>(SDL_GetTicksNS() - note_ns_) / 1e9);
  if (note_.empty() || age >= note_for_) return;
  if (mode_ == Mode::kMessage) {
    draw_board_note(renderer_, text_, w, h, message_, pick_ != nullptr, note_);  // before a ROM set: in that screen's own type
    return;
  }
  if (!text_.ok()) return;
  using namespace palette;
  const bool play = mode_ == Mode::kGame;
  const MarksPlace place = marks_place(settings_, w, h, game_ ? gadget_set(game_->id) : 0);
  const bool band = play && place.bands;
  const float a = std::clamp(age / 0.12f, 0.0f, 1.0f) * std::clamp((note_for_ - age) / 0.5f, 0.0f, 1.0f);
  // An upright screen in play: at the foot of the marks' strip above the game, clear of the game and the gadgets. Over
  // the menus on an upright screen, at the scale the menus have there.
  const float u = band ? place.u
                : h > w ? std::min(static_cast<float>(w) / 1080.0f, static_cast<float>(h) / 1920.0f)
                        : static_cast<float>(h) / 1080.0f;
  float room = band ? place.strip.w : std::min(static_cast<float>(w) - 72 * u, 1100 * u);
  // In play beside the game: within the room left of it (the canvas fitted into the window as present() shows it), the
  // words over more lines rather than over the playfield, where the ship is. Only where that room takes a few words a
  // line; a narrower one (a 4:3 window, the picture on its side) keeps the note at the foot as wide as it needs.
  if (play && !band && canvas_w_ > 0 && canvas_h_ > 0) {
    const float s = std::min(static_cast<float>(w) / static_cast<float>(canvas_w_),
                             static_cast<float>(h) / static_cast<float>(canvas_h_));
    const float left = (static_cast<float>(w) - static_cast<float>(canvas_w_) * s) / 2 + layout_.footprint.x * s;
    const float beside = left - 36 * u - 16 * u;  // the plate's margin at the screen's edge, a gap before the game
    if (beside >= 300 * u) room = std::min(room, beside);
  }
  const float px = 22 * u, lh = std::round(30 * u);
  // A clip being made: a small crimson dot before the words, as a recording's, and a line along the foot for how far.
  const float dot = note_clip_ ? 22 * u : 0;
  const std::vector<std::string> lines = text_.wrap(note_, Weight::kRegular, px, room - 72 * u - dot);
  float tw = 0;
  for (const std::string &l : lines) tw = std::max(tw, text_.width(l, Weight::kRegular, px));
  const float pw = std::round(std::min(room, tw + 72 * u + dot));
  const float ph = std::round(26 * u + lh * static_cast<float>(lines.size()));
  SDL_FRect plate{std::round(static_cast<float>(w) - pw - 36 * u), std::round(36 * u), pw, ph};
  if (band)
    plate = {std::round(place.strip.x + place.strip.w - pw), std::round(place.strip.y + place.strip.h - ph), pw, ph};
  else if (play)
    plate = {std::round(36 * u), std::round(static_cast<float>(h) - 36 * u - ph), pw, ph};
  if (play && !band) plate.y = note_clear_of_gadgets(plate, w, h, u);
  note_plate_ = plate;
  SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
  fill_rect(renderer_, plate, rgb(kDeepNavy, 0.9f * a));
  fill_rect(renderer_, {plate.x, plate.y, std::round(4 * u), plate.h}, rgb(kGold, a));
  if (note_clip_) {
    const bool making = clip_job_.running() || clip_prep_.valid();
    const float pulse = making ? 0.65f + 0.35f * std::cos(age * 6.0f) : 1.0f;
    fill_circle(renderer_, plate.x + 36 * u + 6 * u, plate.y + 13 * u + lh / 2, 6 * u, rgb(kCrimson, pulse * a));
    const float done = clip_job_.running() ? clip_job_.progress() : making ? 0.0f : 1.0f;
    const float lw = plate.w - std::round(4 * u), ly = plate.y + plate.h - std::round(3 * u);
    fill_rect(renderer_, {plate.x + std::round(4 * u), ly, lw, std::round(3 * u)}, rgb(kCream, 0.12f * a));
    fill_rect(renderer_, {plate.x + std::round(4 * u), ly, std::round(lw * done), std::round(3 * u)}, rgb(kGold, a));
  }
  float y = plate.y + 13 * u + lh / 2 + 8 * u;
  for (const std::string &l : lines) {
    text_.draw(l, plate.x + 36 * u + dot, y, Weight::kRegular, px, rgb(kCream, a));
    y += lh;
  }
}

void App::take_screenshot() {
  if (!machine_ || !game_) return;
  const std::filesystem::path dir = game_dir(opt_.data, game_id()) / "screenshots";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  // Named by the local time it was taken; a second one in the same second gets a number.
  SDL_Time now = 0;
  SDL_DateTime t{};
  SDL_GetCurrentTime(&now);
  SDL_TimeToDateTime(now, &t, true);
  char stamp[64];
  std::snprintf(stamp, sizeof stamp, "%s-%04d%02d%02d-%02d%02d%02d", game_id().c_str(), t.year, t.month, t.day, t.hour,
                t.minute, t.second);
  std::string base = stamp;
  for (int n = 2; shot_names_.count(base) || std::filesystem::exists(dir / (base + ".png"), ec) ||
                  std::filesystem::exists(dir / (base + "-shown.png"), ec);
       ++n)
    base = std::string(stamp) + "-" + std::to_string(n);
  shot_names_.insert(base);
  // The board's own picture, upright, one pixel for each of its pixels.
  std::vector<uint8_t> native(upright_.size() * 3);
  for (size_t i = 0; i < upright_.size(); ++i) {
    native[i * 3 + 0] = static_cast<uint8_t>(upright_[i] >> 16);
    native[i * 3 + 1] = static_cast<uint8_t>(upright_[i] >> 8);
    native[i * 3 + 2] = static_cast<uint8_t>(upright_[i]);
  }
  // The screen as shown: the canvas render() just drew. Reading it back is all the loop waits for; the PNGs are
  // made and written on a worker thread (collect_screenshots says when).
  std::vector<uint8_t> shown;
  int w = 0, h = 0;
  const bool read = read_canvas(shown, w, h);
  if (st_) st_->shot_upright = upright_;
  shot_jobs_.push_back(std::async(std::launch::async, [dir, base, native = std::move(native),
                                                       shown = std::move(shown), w, h, read] {
    ShotDone d;
    d.dir = dir;
    d.base = base;
    const bool n = write_png(dir / (base + ".png"), native, kGameWidth, kGameHeight);
    const bool s = read && write_png(dir / (base + "-shown.png"), shown, w, h);
    if (n) d.native = dir / (base + ".png");
    if (s) d.shown = dir / (base + "-shown.png");
    d.ok = n && s;
    return d;
  }));
  // The board's time goes on from here: the moment spent reading the picture back is not caught up in a rush.
  last_tick_ns_ = SDL_GetTicksNS();
}

void App::collect_screenshots() {
  while (!shot_jobs_.empty() && shot_jobs_.front().wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    const ShotDone d = shot_jobs_.front().get();
    shot_jobs_.pop_front();
    if (d.ok) {
      show_note(fmt_one(tr(S::kShotSaved), d.base + ".png"));
      audio_.ui(UiSound::kConfirm, 1.35f);
    } else {
      show_note(fmt_one(tr(S::kShotFailed), path_to_utf8(d.dir)));
      warn("cannot write a screenshot into " + path_to_utf8(d.dir));
    }
    if (st_) {
      st_->shot_native = d.native;
      st_->shot_shown = d.shown;
    }
  }
}

}  // namespace rg
