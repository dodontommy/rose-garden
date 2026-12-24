// The Enemy bullets row's picture (app.h, bullet_view.h): the game's own bullets as each look marks them, taken in play
// now and then, from the picture paused on, or two frames on from it; kept in the game's cache folder.
#include "app.h"
#include "run_log.h"

namespace rg {

void App::take_still(const std::vector<uint32_t> &board, const std::vector<BulletMark> &marks, bool save) {
  if (!machine_) return;
  std::vector<uint8_t> scratch;
  BulletStill s;
  if (!make_bullet_still(board, machine_->video_ram(), marks, s, scratch)) return;
  s.frame = machine_->frame();
  still_ = std::move(s);
  ++still_serial_;
  still_unsaved_ = true;
  if (save) save_still();
}

void App::save_still() {
  if (!still_unsaved_ || !game_ || !still_.ok || still_.sample) return;
  still_unsaved_ = false;
  const std::filesystem::path file = game_dir(opt_.data, game_id()) / "cache" / "bullet-still.bin";
  if (!save_bullet_still(file, still_))
    runlog::line("cannot keep the enemy bullets' picture in " + runlog::shown(file));
}

bool App::draw_paused_ahead() {
  // Under the pause menu with no bullets known for the frame paused on (the marks off in play): into marked_board_, the
  // picture two frames on, which look_ahead found the bullets of, marked. Play goes on from the frame paused on, as
  // with run-ahead; upright_ stays the board's own.
  if (mode_ != Mode::kMenu || !machine_ || machine_->frame() != paused_ahead_frame_ || paused_ahead_marks_.empty() ||
      settings_.enemy_bullets == EnemyBullets::kOff)
    return false;
  marked_board_ = paused_ahead_picture_;
  std::vector<uint8_t> scratch;
  draw_bullet_marks(marked_board_, machine_->video_ram(), paused_ahead_marks_, bullet_look(settings_.enemy_bullets),
                    scratch);
  return true;
}

void App::update_still_texture() {
  // Under the pause menu, the picture paused on: the bullets it shows marked, or, when the marks were off in play
  // (none known), those of two frames on (BulletView::look_ahead; the board is the same after).
  const bool frozen = machine_ && mode_ == Mode::kMenu && ui_->covers_game() && game_drawn_;
  if (frozen && !still_looked_ahead_ && bullets_.offered()) {
    still_looked_ahead_ = true;
    const int ahead = ahead_shown_ ? ahead_.frames() : 0;
    const std::vector<BulletMark> now = bullets_.marks(ahead);
    if (!now.empty()) {
      take_still(ahead_shown_ ? ahead_.screen() : machine_->screen(), now, true);
    } else {
      std::vector<uint32_t> picture;
      std::vector<BulletMark> marks;
      if (bullets_.look_ahead(*machine_, picture, marks)) {
        take_still(picture, marks, true);
        paused_ahead_picture_ = std::move(picture);
        paused_ahead_marks_ = std::move(marks);
        paused_ahead_frame_ = machine_->frame();
        if (bullet_marks_on()) update_picture();  // marked already: shown so at once
      }
    }
  }
  if (!still_.ok && !sample_still_.ok) sample_still_ = sample_bullet_still();
  const BulletStill &s = still_.ok ? still_ : sample_still_;
  const int look = static_cast<int>(settings_.enemy_bullets);
  const uint64_t serial = still_.ok ? still_serial_ : ~uint64_t{1};
  if (still_tex_ && still_tex_look_ == look && still_tex_serial_ == serial && still_tex_of_ == &s) return;
  if (!still_tex_) {
    still_tex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, BulletStill::kW,
                                   BulletStill::kH);
    if (!still_tex_) return;
    SDL_SetTextureScaleMode(still_tex_, SDL_SCALEMODE_NEAREST);
  }
  SDL_UpdateTexture(still_tex_, nullptr, s.looks[look].data(), BulletStill::kW * 4);
  still_tex_look_ = look;
  still_tex_serial_ = serial;
  still_tex_of_ = &s;
}

}  // namespace rg
