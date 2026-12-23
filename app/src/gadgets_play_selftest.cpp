// The self-test's start for the play gadgets (app_selftest.cpp, kPlayGadgetSelftestPhase): from a fresh data folder
// with a factory-fresh EEPROM, a credit of Ibara is played with scenarios/long-play.toml's presses from its coin
// (CPU timing on), except for a quiet stretch where nothing is pressed but the stick left, so that a medal falls
// past the ship. Frame by frame, what the gadgets read is held against what the game then does:
//   gadget-rank-moves   the rank rises each frame in play, more on the frames the shot is held than on those it is
//                       not (frames with an item's or a life's jump left out), and falls at the very frame a life
//                       is lost; the graph marks each loss;
//   gadget-medal-chain  a medal taken moves the chain to the next step, the next medal's value to the next score
//                       (the medal's own step +1, and the score rises by at least what it was worth); a medal let
//                       fall with no other in the air sets it back to the first step;
//   gadget-item-order   each time the drop order moves on, the item that comes into the air that frame is what the
//                       gadget showed as next the frame before; three drops at least;
//   gadget-bombs        the bomb pieces and the whole bomb the gadget reads are what the game's own display shows,
//                       counted from the board's picture in every frame of the credit, over a pickup and a use.
#include <array>
#include <deque>

#include "app.h"
#include "ink_log.h"
#include "selftest_groups.h"
#include "selftest_state.h"

namespace rg {

namespace {

constexpr uint64_t kCoinAfter = 10;  // the coin, frames after Play
// The quiet stretch, frames after the coin: nothing pressed, but the stick left for its first 150 frames (a medal
// comes down at its start and falls past the ship).
constexpr uint64_t kQuietFrom = 1430, kQuietTo = 1630, kLeftTo = 1580;
constexpr uint64_t kGiveUp = 2600;  // frames after the coin: the credit is over by then (long-play's ends ~2045)

// The game's display of bombs (findings.md, "Rank, medals, items and bombs"), in the upright picture (240 x 320):
// the pieces' first row, 20 places 4 pixels apart from x 32, its cell's top at y 308; a whole bomb's icon at the left.
constexpr int kPieceX = 32, kPieceStep = 4, kPieceY = 308, kPieceRow = 20;
constexpr std::array<std::pair<int, int>, 20> kPieceMask = {{{1, 0}, {2, 0}, {1, 1}, {2, 1}, {1, 2}, {2, 2}, {1, 3},
                                                             {2, 3}, {1, 4}, {2, 4}, {0, 5}, {1, 5}, {2, 5}, {3, 5},
                                                             {0, 6}, {1, 6}, {2, 6}, {3, 6}, {1, 7}, {2, 7}}};
constexpr int kIconX0 = 2, kIconX1 = 5, kIconY0 = 304, kIconY1 = 314;  // inclusive

// A pixel of the board's picture as the player sees it upright (the board's own is turned 270 degrees).
uint32_t upright(const std::vector<uint32_t> &s, int ux, int uy) {
  const int bx = ibara::Machine::kScreenWidth - 1 - uy, by = ux;
  return s[static_cast<size_t>(by) * ibara::Machine::kScreenWidth + static_cast<size_t>(bx)] & 0xFFFFFFu;
}

bool near(uint32_t a, uint32_t b) {
  for (int sh = 0; sh <= 16; sh += 8)
    if (std::abs(static_cast<int>((a >> sh) & 0xff) - static_cast<int>((b >> sh) & 0xff)) > 24) return false;
  return true;
}

}  // namespace

struct PlayGadgetProbe {
  uint64_t play_from = 0;
  bool have_prev = false, done = false;
  PlayReading prev, prev2;
  uint64_t over_at = 0;  // the frame the credit ended (player 1 out of play with no lives left)
  // gadget-rank-moves
  int64_t rise_held = 0, rise_free = 0;
  int frames_held = 0, frames_free = 0, jumps = 0, falls_in_play = 0;
  int lives_lost = 0, lives_dropped = 0;
  std::string lives_note;
  // gadget-medal-chain
  int takes = 0, takes_ok = 0, lets = 0, lets_ok = 0;
  std::string medal_note;
  // gadget-item-order
  int drops = 0, drops_ok = 0;
  std::string drops_note;
  // gadget-bombs
  bool piece_learned = false, icon_learned = false;
  int steady = 0;  // frames the bombs and pieces have stayed as they are
  std::array<uint32_t, 2 * kPieceMask.size()> piece{};  // the even and odd places' colours
  std::vector<uint32_t> icon;
  std::vector<std::vector<uint32_t>> no_bomb;  // the icon's place in frames with no whole bomb, kept until learned
  int checked = 0, mismatched = 0, uses = 0, pickups = 0, icon_checked = 0, icon_wrong = 0, icon_shown = 0;
  int no_bomb_checked = 0, no_bomb_wrong = 0, most_pieces_seen = 0;
  std::string first_mismatch, events;
  // Pictures: the frame each is due, and whether it was written.
  uint64_t due[4] = {0, 0, 0, 0};
  bool shot[4] = {false, false, false, false};
};

void App::play_gadget_tick() {
  if (!st_->play_probe) return;
  PlayGadgetProbe &g = *st_->play_probe;
  if (!machine_ || mode_ != Mode::kGame || player_ || g.done) return;
  if (g.play_from == 0) g.play_from = machine_->frame();
  const uint64_t f = machine_->frame() + 1, coin = g.play_from + kCoinAfter;
  using B = ibara::Button;
  constexpr B kUsed[] = {B::coin1, B::start1, B::p1_b1, B::p1_b2, B::p1_up, B::p1_down, B::p1_left, B::p1_right};
  for (const B b : kUsed) {
    const uint64_t t = f >= coin ? f - coin : 0;
    bool down = f >= coin && long_play_held(b, t);
    if (t >= kQuietFrom && t < kQuietTo) down = b == B::p1_left && t < kLeftTo;
    input_.press(b, down);
  }
}

void App::play_gadget_after_frame(uint64_t frame) {
  if (!st_->play_probe) return;
  PlayGadgetProbe &g = *st_->play_probe;
  if (g.done || player_ || g.play_from == 0) return;
  const PlayReading &now = gadgets_.play();
  const std::vector<uint32_t> &screen = machine_->screen();
  const bool fire = !(gadgets_.ports()[1] & 0x10);
  auto pic = [&](int k, const char *name) {
    if (g.shot[k] || g.due[k] == 0 || frame < g.due[k]) return;
    std::string unused;
    g.shot[k] = shoot(name, unused);
  };
  if (g.have_prev && gadgets_.reads_play() && g.prev.in_play && now.in_play) {
    const PlayReading &p = g.prev;
    // --- Rank: the value the game holds falls as the rank rises.
    const int64_t rise = static_cast<int64_t>(p.rank_raw) - static_cast<int64_t>(now.rank_raw);
    if (now.lives < p.lives) {
      ++g.lives_lost;
      const bool dropped = rise < 0 && now.rank < p.rank;
      const auto &pts = gadgets_.rank_history().points();
      const bool marked = !pts.empty() && pts.back().life_lost;
      g.lives_dropped += dropped && marked;
      g.lives_note += "frame " + std::to_string(frame) + ": lives " + std::to_string(p.lives) + " to " +
                      std::to_string(now.lives) + ", rank " + std::to_string(p.rank) + " to " +
                      std::to_string(now.rank) + (dropped ? " (fell" : " (DID NOT FALL") +
                      (marked ? ", marked on the graph)" : ", NOT marked on the graph)") + "; ";
      if (!g.due[0] && g.lives_lost >= 2) g.due[0] = frame + 120;
    } else if (rise < 0 || rise > 100) {
      ++g.jumps;  // an item taken (the rank rises by a step) or the cap
      g.falls_in_play += rise < 0;
    } else if (fire) {
      g.rise_held += rise;
      ++g.frames_held;
    } else {
      g.rise_free += rise;
      ++g.frames_free;
    }
    // --- Medals: a medal that left the air this frame, and its step.
    int left_kind3 = -1;
    for (size_t i = 0; i < now.items_out.size(); ++i)
      if (p.items_out[i] == 3 && (now.items_out[i] != 3 || now.items_sub[i] != p.items_sub[i])) left_kind3 = p.items_sub[i];
    if (now.medal_step != p.medal_step) {
      const std::string at = "frame " + std::to_string(frame) + ": step " + std::to_string(p.medal_step + 1) + " (" +
                             std::to_string(p.medal_value) + ") to " + std::to_string(now.medal_step + 1) + " (" +
                             std::to_string(now.medal_value) + ")";
      if (now.medal_step > p.medal_step) {
        ++g.takes;
        const bool ok = left_kind3 == p.medal_step && now.medal_step == p.medal_step + 1 &&
                        now.medal_value > p.medal_value && now.score >= p.score + p.medal_value;
        g.takes_ok += ok;
        g.medal_note += at + (ok ? ", a medal of that step taken" : ", NOT as a medal taken") + "; ";
        if (ok && !g.due[1]) g.due[1] = frame + 20;
      } else {
        ++g.lets;
        const bool ok = now.medal_step == 0 && left_kind3 >= 0 && now.medals_out == 0 && p.medal_step > 0 &&
                        now.medal_value < p.medal_value;
        g.lets_ok += ok;
        g.medal_note += at + (ok ? ", the last medal in the air gone untaken" : ", NOT as a medal let fall") + "; ";
      }
    }
    // --- Items: the drop order moved on; what came into the air is what the gadget showed next.
    if (now.drop_place != p.drop_place && !p.next_codes.empty()) {
      ++g.drops;
      const GadgetDrop want = gadget_drop(p.next_codes[0], p.medal_step);
      std::string got;
      bool ok = false;
      for (size_t i = 0; i < now.items_out.size(); ++i) {
        if (p.items_out[i] >= 0 || now.items_out[i] < 0) continue;
        got += std::string(got.empty() ? "" : ", ") + gadget_item_name(now.items_out[i]) +
               (now.items_out[i] == 1 || now.items_out[i] == 3 ? " " + std::to_string(now.items_sub[i]) : "");
        ok = ok || (now.items_out[i] == want.kind && (!want.sub_known || now.items_sub[i] == want.sub));
      }
      g.drops_ok += ok;
      g.drops_note += "frame " + std::to_string(frame) + ": shown next " + gadget_item_name(want.kind) +
                      (want.sub_known && (want.kind == 1 || want.kind == 3) ? " " + std::to_string(want.sub) : "") +
                      ", came " + (got.empty() ? "NOTHING" : got) + (ok ? "" : " (WRONG)") + "; ";
      if (g.drops_ok >= 3 && !g.due[2]) g.due[2] = frame + 10;
    }
    // --- Bombs: the game's display, counted from its picture.
    if (now.pieces == p.pieces + 1) {
      ++g.pickups;
      g.events += "frame " + std::to_string(frame) + ": piece taken (" + std::to_string(now.pieces) + "); ";
      if (g.uses && !g.due[3]) g.due[3] = frame + 20;
    }
    if (now.bombs < p.bombs || (now.pieces < p.pieces && now.bombs <= p.bombs && now.lives == p.lives)) {
      ++g.uses;
      g.events += "frame " + std::to_string(frame) + ": bomb used (" + std::to_string(p.bombs) + "+" +
                  std::to_string(p.pieces) + " to " + std::to_string(now.bombs) + "+" + std::to_string(now.pieces) +
                  "); ";
    }
    // Learned from the display once it has stood a second with the same values (it is drawn a little after a
    // credit's start, and moves while they change).
    g.steady = now.pieces == p.pieces && now.bombs == p.bombs ? g.steady + 1 : 0;
    const bool steady = g.steady >= 60;
    if (!g.piece_learned && steady && now.pieces >= 2) {
      for (size_t k = 0; k < kPieceMask.size(); ++k)
        for (int slot = 0; slot < 2; ++slot)
          g.piece[slot * kPieceMask.size() + k] =
              upright(screen, kPieceX + kPieceStep * slot + kPieceMask[k].first, kPieceY + kPieceMask[k].second);
      g.piece_learned = true;
    }
    std::vector<uint32_t> icon_now;
    for (int y = kIconY0; y <= kIconY1; ++y)
      for (int x = kIconX0; x <= kIconX1; ++x) icon_now.push_back(upright(screen, x, y));
    auto icon_matches = [&](const std::vector<uint32_t> &v) {
      size_t n = 0;
      for (size_t i = 0; i < v.size(); ++i) n += near(v[i], g.icon[i]);
      return n * 10 >= v.size() * 9;
    };
    if (!g.icon_learned && steady && now.bombs >= 1) {
      g.icon = icon_now;
      g.icon_learned = true;
      for (const auto &v : g.no_bomb) {
        ++g.no_bomb_checked;
        g.no_bomb_wrong += icon_matches(v);
      }
      g.no_bomb.clear();
    }
    if (!g.icon_learned && now.bombs == 0 && p.bombs == 0 && frame % 50 == 0 && g.no_bomb.size() < 40)
      g.no_bomb.push_back(icon_now);
    if (g.piece_learned) {
      int count = 0;
      for (int slot = 0; slot < kPieceRow; ++slot) {
        size_t n = 0;
        for (size_t k = 0; k < kPieceMask.size(); ++k)
          n += near(upright(screen, kPieceX + kPieceStep * slot + kPieceMask[k].first, kPieceY + kPieceMask[k].second),
                    g.piece[(slot % 2) * kPieceMask.size() + k]);
        count += n * 10 >= kPieceMask.size() * 9;
      }
      // The display is drawn from the frame's values or the one's before (it lags by up to two frames).
      auto row = [](int pieces) { return std::min(pieces, kPieceRow); };
      const bool ok = count == row(now.pieces) || count == row(p.pieces) || count == row(g.prev2.pieces);
      ++g.checked;
      g.most_pieces_seen = std::max(g.most_pieces_seen, count);
      if (!ok) {
        if (!g.mismatched)
          g.first_mismatch = "frame " + std::to_string(frame) + ": the display shows " + std::to_string(count) +
                             " pieces, the game holds " + std::to_string(now.pieces);
        ++g.mismatched;
      }
    }
    if (g.icon_learned && now.bombs == p.bombs && p.bombs == g.prev2.bombs) {
      const bool shown = icon_matches(icon_now);
      ++g.icon_checked;
      g.icon_shown += shown;
      g.icon_wrong += shown != (now.bombs >= 1);
    }
  }
  if (g.have_prev && g.prev.in_play && !now.in_play && now.lives == 0 && !g.over_at) g.over_at = frame;
  g.prev2 = std::move(g.prev);
  g.prev = now;
  g.have_prev = true;
  pic(0, "gadget-rank-moves.png");
  pic(1, "gadget-medal-chain.png");
  pic(2, "gadget-item-order.png");
  pic(3, "gadget-bombs.png");

  const uint64_t coin = g.play_from + kCoinAfter;
  if (!(g.over_at && frame >= g.over_at + 30) && frame < coin + kGiveUp) return;
  // The credit is over: the steps. A picture whose moment never came is taken now.
  const char *names[4] = {"gadget-rank-moves.png", "gadget-medal-chain.png", "gadget-item-order.png",
                          "gadget-bombs.png"};
  for (int k = 0; k < 4; ++k)
    if (!g.shot[k]) {
      std::string unused;
      g.shot[k] = shoot(names[k], unused);
    }
  // The panels at their widest (the chain's top step with medals in the air, five-figure rank, a medal next), Full
  // and Compact: every word inside its panel and clear of every other.
  std::string fit_note;
  bool fit_ok = true;
  {
    const PlayReading real = now;  // `now` is the gadgets' own reading, which the test values replace
    PlayReading worst = real;
    worst.in_play = true;
    worst.medal_step = 18;
    worst.medal_value = 10000;
    worst.medals_out = 2;
    worst.rank = 65536;
    worst.rank_raw = 0;
    worst.bombs = 4;
    worst.pieces = 39;
    worst.drop_place = 24;
    worst.next_codes = {3, 13, 4, 0, 3, 0};
    const Settings keep = settings_;
    for (const GadgetLayout lay : {GadgetLayout::kFull, GadgetLayout::kCompact}) {
      settings_.gadget_layout = lay;
      gadgets_.show_for_test(worst);
      InkLog &log = ink_log();
      log.boxes.clear();
      log.regions.clear();
      log.on = true;
      render();
      log.on = false;
      std::vector<InkBox> boxes = std::move(log.boxes);
      log.boxes.clear();
      present();
      const GadgetPlan plan = gadgets_.last_plan();
      std::string unused;  // looked at, not steps of their own
      shoot(lay == GadgetLayout::kFull ? "gadgets-widest-full.png" : "gadgets-widest-compact.png", unused);
      int words = 0, outside = 0, overlaps = 0;
      std::string first;
      auto ours = [](const InkBox &b) {
        return b.region == "the rank gadget" || b.region == "the medal gadget" || b.region == "the item gadget" ||
               b.region == "the bomb gadget";
      };
      for (size_t i = 0; i < boxes.size(); ++i) {
        const InkBox &a = boxes[i];
        if (!ours(a)) continue;
        ++words;
        const SDL_FRect &r = a.region_rect;
        if (a.ink.x < r.x - 1 || a.ink.y < r.y - 1 || a.ink.x + a.ink.w > r.x + r.w + 1 || a.ink.y + a.ink.h > r.y + r.h + 1) {
          ++outside;
          if (first.empty()) first = "\"" + a.text + "\" outside " + a.region;
        }
        for (size_t j = i + 1; j < boxes.size(); ++j) {
          const InkBox &b = boxes[j];
          if (b.region != a.region) continue;
          const float ox = std::min(a.ink.x + a.ink.w, b.ink.x + b.ink.w) - std::max(a.ink.x, b.ink.x);
          const float oy = std::min(a.ink.y + a.ink.h, b.ink.y + b.ink.h) - std::max(a.ink.y, b.ink.y);
          if (ox > 0.5f && oy > 0.5f) {
            ++overlaps;
            if (first.empty()) first = "\"" + a.text + "\" over \"" + b.text + "\" in " + a.region;
          }
        }
      }
      const bool all4 = plan.rank.w > 0 && plan.medal.w > 0 && plan.items.w > 0 && plan.bombs.w > 0;
      const bool ok = plan.layout == lay && all4 && words >= 12 && outside == 0 && overlaps == 0;
      fit_ok = fit_ok && ok;
      fit_note += std::string(lay == GadgetLayout::kFull ? "Full" : "Compact") + ": " + std::to_string(words) +
                  " words in the four panels, " + std::to_string(outside) + " outside their panel, " +
                  std::to_string(overlaps) + " overlapping" + (first.empty() ? "" : " (" + first + ")") +
                  (all4 ? "" : ", NOT all four placed") + "; ";
    }
    settings_ = keep;
    gadgets_.show_for_test(real);
  }
  g.done = true;
  auto step = [this](const std::string &name, bool ok, const std::string &shot, const std::string &note) {
    st_->log->steps.push_back({name, ok, shot, note});
  };
  const std::string credit = "a credit of Ibara, frames " + std::to_string(g.play_from) + " to " +
                             std::to_string(frame) + (g.over_at ? " (game over at " + std::to_string(g.over_at) + ")" : " (NOT over)");
  {
    const double held = g.frames_held ? static_cast<double>(g.rise_held) / g.frames_held : 0;
    const double free = g.frames_free ? static_cast<double>(g.rise_free) / g.frames_free : 0;
    char rates[160];
    std::snprintf(rates, sizeof rates, "%.2f a frame over %d frames with the shot held, %.2f over %d without", held,
                  g.frames_held, free, g.frames_free);
    const bool ok = g.frames_held > 100 && g.frames_free > 100 && free > 0 && held > free && g.lives_lost >= 1 &&
                    g.lives_dropped == g.lives_lost && g.falls_in_play == 0 && g.shot[0];
    step("gadget-rank-moves", ok, "gadget-rank-moves.png",
         credit + ": the rank (work RAM 0x0C27DFF8, lower is harder) rose " + rates + " (" + std::to_string(g.jumps) +
             " frames of an item's step left out, " + std::to_string(g.falls_in_play) +
             " of them a fall with no life lost); " + std::to_string(g.lives_lost) + " lives lost: " +
             (g.lives_note.empty() ? "NONE; " : g.lives_note) + "the graph holds " +
             std::to_string(gadgets_.rank_history().frames()) + " frames in " +
             std::to_string(gadgets_.rank_history().points().size()) + " points");
  }
  {
    const bool ok = g.takes >= 1 && g.takes_ok == g.takes && g.lets >= 1 && g.lets_ok == g.lets && g.shot[1] && fit_ok;
    step("gadget-medal-chain", ok, "gadget-medal-chain.png",
         credit + ": the chain's step (work RAM 0x0C392D78) moved " + std::to_string(g.takes + g.lets) + " times: " +
             (g.medal_note.empty() ? "NEVER" : g.medal_note) + std::to_string(g.takes_ok) + " of " +
             std::to_string(g.takes) + " takes and " + std::to_string(g.lets_ok) + " of " + std::to_string(g.lets) +
             " falls as the gadget says; the panels at their widest (10000 at step 19/19 with 2 in the air, rank 65536): " +
             fit_note);
  }
  {
    const bool ok = g.drops >= 3 && g.drops_ok == g.drops && g.shot[2];
    step("gadget-item-order", ok, "gadget-item-order.png",
         credit + ": the drop order (0x0C177840, its place for the stage at 0x0C275DC8) moved on " +
             std::to_string(g.drops) + " times, the gadget right " + std::to_string(g.drops_ok) + " times: " +
             g.drops_note);
  }
  {
    const bool ok = g.piece_learned && g.icon_learned && g.checked > 500 && g.mismatched == 0 && g.uses >= 1 &&
                    g.pickups >= 1 && g.icon_checked > 100 && g.icon_wrong == 0 && g.icon_shown > 0 &&
                    g.no_bomb_checked > 0 && g.no_bomb_wrong == 0 && g.shot[3];
    step("gadget-bombs", ok, "gadget-bombs.png",
         credit + ": bombs (+0x256) and pieces (+0x257 of player 1's block at 0x0C283794) against the game's display: " +
             g.events + "the pieces' row counted in " + std::to_string(g.checked) + " frames (up to " +
             std::to_string(g.most_pieces_seen) + " shown), " +
             (g.mismatched ? std::to_string(g.mismatched) + " DISAGREE, the first " + g.first_mismatch
                           : std::string("all agree")) +
             "; the whole bomb's icon checked in " + std::to_string(g.icon_checked) + " frames (shown in " +
             std::to_string(g.icon_shown) + "), " + std::to_string(g.icon_wrong) + " wrong, and absent in " +
             std::to_string(g.no_bomb_checked - g.no_bomb_wrong) + " of " + std::to_string(g.no_bomb_checked) +
             " frames with none" + (g.piece_learned ? "" : "; the pieces' look NEVER learned") +
             (g.icon_learned ? "" : "; the icon NEVER learned"));
  }
}

void App::add_play_gadget_steps() {
  st_->play_probe = std::make_shared<PlayGadgetProbe>();
  auto &S_ = st_->script;
  auto key = [this](SDL_Scancode sc) {
    return [this, sc] {
      for (const bool down : {true, false}) {
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.timestamp = SDL_GetTicksNS();
        e.key.windowID = SDL_GetWindowID(window_);
        e.key.scancode = sc;
        e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
        e.key.down = down;
        SDL_PushEvent(&e);
      }
      return true;
    };
  };
  // The board behind the menus boots to where it takes a coin and waits there: Play from there (the title menu's
  // first entry).
  S_.push_back([this] { return machine_ && machine_->frame() >= boot_hold_frame(); });
  S_.push_back([this, key] {
    const int at = ui_->selection(ui_->page());
    if (at == 0) return true;
    if (st_->stage_frames % 3 == 0) key(SDL_SCANCODE_UP)();
    return false;
  });
  S_.push_back(key(SDL_SCANCODE_RETURN));
  S_.push_back([this] { return mode_ == Mode::kGame; });
  // The steps report from play_gadget_after_frame as the credit ends.
  S_.push_back([this] { return st_->play_probe->done; });
  S_.push_back([this] {
    quit_ = true;
    return true;
  });
}

// Its groups and its starts' steps, registered for run_selftest (selftest_groups.h).
namespace {

[[maybe_unused]] const bool kPlayGadgetsGroup = selftest_group("play-gadgets", 40, [](SelftestRun &r) {
  r.guided_start(kPlayGadgetSelftestPhase, "selftest-play-gadgets");
});

}  // namespace

}  // namespace rg
