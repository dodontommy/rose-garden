#include "gadgets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "art.h"
#include "draw.h"
#include "ink_log.h"
#include "machine.h"
#include "text.h"

namespace rg {

using namespace palette;

namespace {

// Each game's main loop adds one to a long word each time it finishes a frame; the board's frames in which it does not
// (slowdown) repeat the picture before (Ibara's in the same board frame, the other two's in the next). Found and
// verified in docs/notes/findings.md, "The game's frame counter"; the rest under the headings gadgets.h names.
constexpr GadgetMemory kMemory[] = {
    {.game = "ibara",
     .shows = kIbaraGadgets,
     .frame_counter = 0x0C286298,
     .rank = 0x0C27DFF8,
     .rank_ceiling = 0x0C21F5E4,
     .rank_tops = 0x0C161AE0,
     .difficulty = 0x0C21F5E0,
     .player = 0x0C283794,
     .player_size = 0x280,
     .lives = 0x253,
     .score = 0x270,
     .bombs = 0x256,
     .pieces = 0x257,
     .medal_step = 0x0C392D78,
     .item_scores = 0x0C177790,
     .item_pool = 0x0C38C064,
     .drop_order = 0x0C177840,
     .drop_place = 0x0C275DC8,
     .drop_index = 0x0C21CA15,
     .kills = 0x0C27DFF4,
     .kills_every = 5,
     .enemies = 0x0C26CD40,
     .stage_counter = 0x0C392B08},
    // No rank gadget: the game draws a gauge of its own.
    {.game = "ibarablk",
     .shows = kPowerGadget | kMedalGadget | kItemsGadget | kBombsGadget | kBossGadget | kPaceGadget,
     .frame_counter = 0x0C2B039C,
     .player = 0x0C29D1D8,
     .player_size = 0x2A0,
     .lives = 0x25A,
     .score = 0x290,
     .bombs = 0x25D,
     .pieces = 0x25E,
     .power = 0x25B,
     .power_count = 0x25C,
     .power_needs = 0x0C189BEC,
     .medal_step = 0x0C3C53E0,
     .item_scores = 0x0C189B20,
     .item_pool = 0x0C3BC7CC,
     .item_size = 0x60,
     .drop_order = 0x0C189BD0,
     .drop_place = 0x0C28F608,
     .drop_index = 0x0C22E015,
     .kills = 0x0C297A38,
     .kills_every = 5,
     .every_kill = 0x0C297498,
     .enemies = 0x0C286578,
     .stage_counter = 0x0C3C4170},
    // No medal gadget: medals here keep no chain as Ibara's (findings.md).
    {.game = "pinkswts",
     .shows = kRankGadget | kLivesGadget | kItemsGadget | kShieldGadget | kBossGadget | kPaceGadget,
     .frame_counter = 0x0C4AE8B4,
     .rank = 0x0C453AB0,
     .rank_ceiling = 0x0C3B0B08,
     .rank_tops = 0x0C106C10,
     .rank_top_step = 12,
     .difficulty = 0x0C3B0AF8,
     .player = 0x0C49C5DC,
     .player_size = 0x2B8,
     .state_on = 0xCE,
     .lives = 0x27B,
     .score = 0x298,
     .charge = 0x286,
     .ship_speed = 0x288,
     .hits = 0x0C4A3AB6,
     .hits_less = 0x0C3AE102,
     .item_pool = 0x0C5B68EC,
     .item_slots = 0x160,
     .item_size = 0x6C,
     .item_mask = 0xC0800000,
     .item_live = 0xC0800000,
     .drop_order = 0x0C108E36,
     .drop_pairs = true,
     .drop_place = 0x0C4240A4,
     .drop_index = 0x0C3AE11C,
     .kills = 0x0C453AAC,
     .kills_every = 10,
     .kills_off = 0x0C3B298C,
     .extend_mode = 0x0C4535F6,
     .enemies = 0x0C416968,
     .enemy = {.size = 0xCC,
               .up = 0x2C,
               .across = 0x30,
               .health = 0x44,
               .score = 0x48,
               .generation = 0x96,
               .open = 0x00A00000,
               .shut = 0x20000000,
               .big = 0},
     .scene = 0x0C4535F7,
     .stage = 0x0C5C00CA},
};

// Sizes in 1080p pixels, scaled with the screen. On the left they start below the play marks' plates, two at most
// (Ui::draw_play_marks): a replay's (36 to 124, with its hint and progress bar) or fast-forward's (36 to 110), and
// under it, 12 lower, frame advance's or slow motion's (74 high): down to 210 at the most. Nothing stands at the right.
// The left column as it is by default (speed, rank, bombs) ends above the casual mark at the foot (from 1008).
constexpr float kMargin = 30, kFullGap = 20, kCompactGap = 26, kTop[2] = {222, 30};
constexpr float kFullW = 400, kCompactW = 280;
constexpr float kFullHeader = 46, kCompactHeader = 42;
constexpr float kFullSpeedH = 306, kCompactSpeedH = 186;
constexpr float kFullRow = 84, kCompactRow = 70;
// The play gadgets, in the order they stack on their side. As they are by default, each game's right column (Pink
// Sweets', with the input display of two players, is the tallest) ends inside the screen.
struct PlayPanel {
  PlayGadget gadget;
  GadgetPlace Settings::*place;
  SDL_FRect GadgetPlan::*box;
  float full_h, compact_h;
};
constexpr PlayPanel kPlayPanels[] = {
    {kRankGadget, &Settings::gadget_rank, &GadgetPlan::rank, 218, 152},
    {kPowerGadget, &Settings::gadget_power, &GadgetPlan::power, 158, 122},
    {kMedalGadget, &Settings::gadget_medal, &GadgetPlan::medal, 168, 126},
    {kLivesGadget, &Settings::gadget_lives, &GadgetPlan::lives, 172, 130},
    {kItemsGadget, &Settings::gadget_items, &GadgetPlan::items, 180, 146},
    {kBombsGadget, &Settings::gadget_bombs, &GadgetPlan::bombs, 150, 120},
    {kShieldGadget, &Settings::gadget_shield, &GadgetPlan::shield, 172, 134},
    {kBossGadget, &Settings::gadget_boss, &GadgetPlan::boss, 172, 126},
    {kPaceGadget, &Settings::gadget_pace, &GadgetPlan::pace, 190, 130},
};

float inputs_h(bool full, int rows) {
  return full ? kFullHeader + 16 + kFullRow * static_cast<float>(rows) : kCompactHeader + 12 + kCompactRow * static_cast<float>(rows);
}

// A thin square frame inside `rect`.
void frame(SDL_Renderer *r, const SDL_FRect &rect, float w, SDL_FColor c) {
  fill_rect(r, {rect.x, rect.y, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + rect.h - w, rect.w, w}, c);
  fill_rect(r, {rect.x, rect.y + w, w, rect.h - 2 * w}, c);
  fill_rect(r, {rect.x + rect.w - w, rect.y + w, w, rect.h - 2 * w}, c);
}

}  // namespace

const GadgetMemory *gadget_memory(std::string_view game_id) {
  for (const GadgetMemory &m : kMemory)
    if (game_id == m.game) return &m;
  return nullptr;
}

bool gadget_play_known(std::string_view game_id) {
  const GadgetMemory *m = gadget_memory(game_id);
  return m && m->plays();
}

uint32_t gadget_set(std::string_view game_id) {
  const GadgetMemory *m = gadget_memory(game_id);
  return m ? m->shows : 0;
}

uint32_t read_frame_counter(const ibara::Machine &m, const GadgetMemory *mem) {
  if (!mem) return 0;
  const std::vector<uint8_t> &ram = m.work_ram();
  const size_t at = mem->frame_counter - ibara::Machine::kWorkRamBase;
  if (at + 4 > ram.size()) return 0;
  return (static_cast<uint32_t>(ram[at]) << 24) | (static_cast<uint32_t>(ram[at + 1]) << 16) |
         (static_cast<uint32_t>(ram[at + 2]) << 8) | ram[at + 3];
}

// ---------------------------------------------------------------------------------------------------------------
// The speed meter

void SpeedMeter::reset() { *this = SpeedMeter{}; }

void SpeedMeter::frame(uint32_t counter, uint64_t now_ns) {
  // The counter goes back to a smaller number when the game starts it again (power-on); any change is a frame done.
  const bool advanced = have_last_ && counter != last_;
  if (have_last_) {
    advanced_.push_back(advanced ? 1 : 0);
    if (static_cast<int>(advanced_.size()) > kWindow) advanced_.pop_front();
    if (++since_sample_ >= kSampleEvery) {
      since_sample_ = 0;
      history_.push_back(static_cast<uint8_t>(percent()));
      if (static_cast<int>(history_.size()) > kHistory) history_.pop_front();
    }
  }
  last_ = counter;
  have_last_ = true;
  clock(now_ns);
}

void SpeedMeter::clock(uint64_t now_ns) {
  // The clock: a pause of more than a quarter second (a menu, a dragged window) starts the measure again.
  if (!times_.empty() && now_ns - times_.back() > 250'000'000ull) times_.clear();
  times_.push_back(now_ns);
  while (!times_.empty() && now_ns - times_.front() > 2'000'000'000ull) times_.pop_front();
}

int SpeedMeter::advances() const {
  int n = 0;
  for (const uint8_t a : advanced_) n += a;
  return n;
}

int SpeedMeter::percent() const {
  if (advanced_.empty()) return 100;
  return static_cast<int>(std::lround(100.0 * advances() / static_cast<double>(advanced_.size())));
}

double SpeedMeter::pace(uint64_t now_ns) const {
  if (times_.size() < 2 || now_ns - times_.back() > 250'000'000ull) return -1;
  const double span = static_cast<double>(times_.back() - times_.front()) / 1e9;
  if (span < 0.5) return -1;
  return static_cast<double>(times_.size() - 1) / span;
}

// ---------------------------------------------------------------------------------------------------------------
// Where they go

MarksPlace marks_place(const Settings &s, int w, int h) {
  MarksPlace m;
  const ScreenLayout l = layout_screen(s, w, h);
  m.u = static_cast<float>(h) / 1080.0f;
  if (!l.bands) return m;
  m.bands = true;
  // As large as the band holds two plates one under another (a replay's, 88 high, and slow motion's), between the
  // size words have on a wide screen of this width and a third more.
  const float W = static_cast<float>(w), band = l.band[0].h;
  m.u = std::clamp((band - 24) / 200.0f, W / 1920.0f, W / 1440.0f);
  const float sw = std::round(340 * m.u), pad = std::round(16 * m.u);
  m.strip = {W - pad - sw, l.band[0].y + std::min(pad, std::max(0.0f, (band - 200 * m.u) / 2)), sw,
             std::max(0.0f, band - 2 * std::min(pad, std::max(0.0f, (band - 200 * m.u) / 2)))};
  return m;
}

GadgetPlan plan_gadgets(const Settings &s, int w, int h, int inputs_rows, uint32_t has) {
  GadgetPlan p;
  const ScreenLayout l = layout_screen(s, w, h);
  const float u = static_cast<float>(h) / 1080.0f, rule = std::max(1.0f, std::round(3 * u));
  p.column[0] = {0, 0, std::max(0.0f, l.footprint.x - rule), static_cast<float>(h)};
  const float x1 = l.footprint.x + l.footprint.w + rule;
  p.column[1] = {x1, 0, std::max(0.0f, static_cast<float>(w) - x1), static_cast<float>(h)};
  if (s.gadget_layout == GadgetLayout::kOff) {
    p.off = GadgetPlan::Off::kLayout;
    return p;
  }
  // The panels asked for, in the order they stack on their side.
  struct Want {
    SDL_FRect GadgetPlan::*box;
    int side;
    float full_h, compact_h;  // for the input display: its height per player row is added
    bool inputs;
  };
  std::vector<Want> want;
  if (s.gadget_speed) want.push_back({&GadgetPlan::speed, s.gadget_speed_side ? 1 : 0, kFullSpeedH, kCompactSpeedH, false});
  if (s.gadget_inputs) want.push_back({&GadgetPlan::inputs, s.gadget_inputs_side ? 1 : 0, 0, 0, true});
  for (const PlayPanel &g : kPlayPanels)
    if ((has & g.gadget) && s.*(g.place) != GadgetPlace::kOff)
      want.push_back({g.box, s.*(g.place) == GadgetPlace::kRight ? 1 : 0, g.full_h, g.compact_h, false});
  if (want.empty()) {
    p.off = GadgetPlan::Off::kAllOff;
    return p;
  }
  // A turned screen: the picture lies across the screen (or upside down for a cabinet's monitor) and the sides are
  // not beside the game as the player sees it.
  if (s.rotation != 0) {
    p.off = GadgetPlan::Off::kRotated;
    return p;
  }
  auto height = [&](const Want &g, bool full, int rows) {
    return g.inputs ? inputs_h(full, rows) : full ? g.full_h : g.compact_h;
  };
  if (l.bands) {
    // Above and below the game, in rows: the left column's in the band above, left of the marks' strip; the right
    // column's in the band below. One scale for both bands, the largest that holds every panel asked for (Full, else
    // Compact), between the size words have on a wide screen of this width and a third more; else Compact at the
    // smallest, those that fit in order (the page says the rest wait for room).
    p.bands = true;
    p.column[0] = l.band[0];
    p.column[1] = l.band[1];
    const float W = static_cast<float>(w);
    const float least = W / 1920.0f, most = W / 1440.0f;
    const MarksPlace marks = marks_place(s, w, h);
    auto place = [&](GadgetLayout lay, float uu, GadgetPlan &out) {
      const bool full = lay == GadgetLayout::kFull;
      const float gw = std::round((full ? kFullW : kCompactW) * uu), gap = std::round((full ? kFullGap : kCompactGap) * uu);
      const float m = std::round(kMargin * uu);
      bool all = true;
      for (int side = 0; side < 2; ++side) {
        const SDL_FRect &band = l.band[side];
        const float room = side == 0 ? marks.strip.x - band.x : band.w;
        struct Placed {
          SDL_FRect GadgetPlan::*box;
          float x, y, h;
          int row;
        };
        std::vector<Placed> placed;
        std::vector<float> row_w, row_h;
        float x = m, y = m;
        for (const Want &g : want) {
          if (g.side != side) continue;
          const float fit = std::round(height(g, full, 2) * uu), bh = std::round(height(g, full, inputs_rows) * uu);
          if (x > m && x + gw > room - m) {  // the row is full: the next under it
            y += row_h.back() + gap;
            x = m;
          }
          if (x == m) {
            row_w.push_back(0);
            row_h.push_back(0);
          }
          if (x + gw > room - m || y + fit > band.h - m) {
            // No room for it: it and all after it are left out, so those shown are the first in order.
            all = false;
            if (x == m) {
              row_w.pop_back();
              row_h.pop_back();
            }
            break;
          }
          placed.push_back({g.box, x, y, bh, static_cast<int>(row_w.size()) - 1});
          row_w.back() = x + gw - m;
          row_h.back() = std::max(row_h.back(), fit);
          x += gw + gap;
        }
        // Each row in the middle of the room across, the rows together in the middle of the band.
        float block = 0;
        for (size_t i = 0; i < row_h.size(); ++i) block += row_h[i] + (i ? gap : 0);
        const float top = std::round(band.y + (band.h - block) / 2);
        for (const Placed &q : placed) {
          const float shift = std::round((room - 2 * m - row_w[static_cast<size_t>(q.row)]) / 2);
          out.*(q.box) = {band.x + q.x + shift, top + q.y - m, gw, q.h};
        }
      }
      return all;
    };
    std::vector<GadgetLayout> lays;
    if (s.gadget_layout == GadgetLayout::kFull) lays.push_back(GadgetLayout::kFull);
    lays.push_back(GadgetLayout::kCompact);
    for (const GadgetLayout lay : lays)
      for (float uu = most;; uu = std::max(least, uu * 0.95f)) {
        GadgetPlan q = p;
        if (place(lay, uu, q)) {
          q.layout = lay;
          q.fell_back = lay != s.gadget_layout;
          q.u = uu;
          return q;
        }
        if (uu <= least) break;
      }
    // Not all of them have room even so: those that fit, in order, compact at the smallest.
    GadgetPlan q = p;
    place(GadgetLayout::kCompact, least, q);
    q.layout = GadgetLayout::kCompact;
    q.fell_back = s.gadget_layout == GadgetLayout::kFull;
    q.u = least;
    if (!q.shown()) {
      p.off = GadgetPlan::Off::kNoRoom;
      return p;
    }
    q.crowded = true;
    return q;
  }
  // Beside the game, each needs its width; stacked on one side, they need the screen's height too (the input display
  // as for two players).
  auto wide = [&](GadgetLayout lay) {
    const float need = ((lay == GadgetLayout::kFull ? kFullW : kCompactW) + 2 * kMargin) * u;
    for (const Want &g : want)
      if (p.column[g.side].w < need) return false;
    return true;
  };
  auto tall = [&](GadgetLayout lay) {
    const bool full = lay == GadgetLayout::kFull;
    float hh[2] = {kTop[0], kTop[1]};
    for (const Want &g : want) hh[g.side] += height(g, full, 2) + (full ? kFullGap : kCompactGap);
    return hh[0] * u <= static_cast<float>(h) && hh[1] * u <= static_cast<float>(h);
  };
  GadgetLayout lay = s.gadget_layout;
  if (lay == GadgetLayout::kFull && !(wide(lay) && tall(lay)) && wide(GadgetLayout::kCompact)) {
    lay = GadgetLayout::kCompact;
    p.fell_back = true;
  }
  if (!wide(lay)) {
    p.off = GadgetPlan::Off::kNoRoom;
    return p;
  }
  p.layout = lay;
  const bool full = lay == GadgetLayout::kFull;
  const float gw = std::round((full ? kFullW : kCompactW) * u);
  float y[2] = {std::round(kTop[0] * u), std::round(kTop[1] * u)};
  // Too many on one side even compact: those that fit are placed in order, the rest wait for room (the page says so).
  for (const Want &g : want) {
    const float bh = std::round(height(g, full, tall(lay) ? inputs_rows : 2) * u);
    if (y[g.side] + bh > static_cast<float>(h)) {
      p.crowded = true;
      continue;
    }
    const SDL_FRect &c = p.column[g.side];
    p.*(g.box) = {std::round(c.x + (c.w - gw) / 2), y[g.side], gw, bh};
    y[g.side] += bh + std::round((full ? kFullGap : kCompactGap) * u);
  }
  return p;
}

// ---------------------------------------------------------------------------------------------------------------
// Reading the board

void Gadgets::reset(std::string_view game_id, const std::filesystem::path &data, std::string_view mark) {
  mem_ = gadget_memory(game_id);
  speed_.reset();
  counter_ = 0;
  ports_ = {0xff, 0xff, 0xff};
  two_ = false;
  play_ = PlayReading{};
  history_.reset();
  was_in_play_ = false;
  const std::string id(game_id);
  boss_.reset();
  pace_.reset(reads_play() ? pace_file(data, id) : std::filesystem::path{}, id);
  // The mark: "stage <its first frame>", or "over" once the credit's run is, then "boss " and the watch's own.
  if (!reads_play()) return;
  if (const size_t at = mark.find("stage "); at != std::string_view::npos) {
    uint32_t from = 0;
    if (std::istringstream in{std::string(mark.substr(at + 6))}; in >> from) pace_.resume(from);
  } else if (mark.substr(0, 4) == "over") {
    pace_.resume_over();
  }
  if (const size_t at = mark.find("boss "); at != std::string_view::npos) boss_.resume(mark.substr(at + 5));
}

std::string Gadgets::mark() const {
  if (!reads_play()) return {};
  std::string out;
  if (pace_.stage_known()) out = "stage " + std::to_string(pace_.stage_from());
  if (pace_.state() == ScorePace::State::kOver) out = "over";
  if (const std::string boss = boss_.mark(); !boss.empty()) out += (out.empty() ? "boss " : " boss ") + boss;
  return out;
}

void Gadgets::after_frame(const ibara::Machine &m, uint64_t now_ns, bool plain) {
  ports_ = m.input_ports();
  // Player 2 plays once they press anything, or their Start.
  if (ports_[2] != 0xff || !(ports_[0] & 0x20)) two_ = true;
  if (!mem_) {  // a game whose counter is not known: the pace by the clock alone
    speed_.clock(now_ns);
    return;
  }
  counter_ = read_frame_counter(m, mem_);
  speed_.frame(counter_, now_ns);
  if (!mem_->plays()) return;
  const PlayReading before = std::move(play_);
  play_ = read_play(m, mem_);
  // A credit begins where player 1 comes into play with no score yet (the block holds what it held before the
  // game set it up); the graph starts again there. A life lost is a frame where the lives go down in play.
  if (play_.in_play && !was_in_play_ && play_.score == 0) history_.reset();
  if (play_.in_play) history_.add(play_.rank, before.in_play && play_.lives < before.lives);
  was_in_play_ = play_.in_play;
  // The boss, in a credit only (the title's demonstration has stages too). A game over empties the slots a while before
  // the stage counter goes back: a boss that went so did not escape, and goes from the panel with the game.
  const EnemySlots enemies = read_enemies(m, mem_);
  const bool emptied = !play_.in_play && !play_.p2_in_play &&
                       std::none_of(enemies.begin(), enemies.end(), [](const EnemySlot &e) { return e.live(); });
  if (play_.stage_counter >= 2 && play_.stage_counter < 0x80 && !emptied)
    boss_.frame(enemies, counter_);
  else
    boss_.reset();
  ScorePace::Reading r;
  r.stage_counter = play_.stage_counter;
  r.game_frame = counter_;
  r.score = play_.score;
  r.playing = play_.in_play;
  r.out = play_.out;
  r.p2_playing = play_.p2_in_play;
  r.plain = plain;
  pace_.frame(r);
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing

int Gadgets::face_for(int face) const {
  constexpr int kLarge = static_cast<int>(Face::kLarge), kNumerals = static_cast<int>(Face::kNumerals);
  return face == kNumerals && art_ && !art_->type().ok(Face::kNumerals) && art_->type().ok(Face::kLarge) ? kLarge : face;
}

float Gadgets::type_h(int face, int k) const {
  const Face f = static_cast<Face>(face_for(face));
  const int kk = std::max(1, static_cast<int>(std::lround(static_cast<float>(k) * u_)));
  if (art_ && art_->type().ok(f)) return static_cast<float>(art_->type().cell_height(f) * kk);
  return std::round((face == 0 ? 8.0f : 16.0f) * static_cast<float>(k) * u_);
}

float Gadgets::type_w(std::string_view s, int face, int k) const {
  const Face f = static_cast<Face>(face_for(face));
  const int kk = std::max(1, static_cast<int>(std::lround(static_cast<float>(k) * u_)));
  if (art_ && art_->type().covers(f, s)) return art_->type().width(s, f, kk);
  return text_->width(s, Weight::kBold, type_h(face, k) * 0.9f);
}

float Gadgets::type(std::string_view s, float x, float top, int face, int k, SDL_FColor c) {
  const Face f = static_cast<Face>(face_for(face));
  // The numerals bring their own gold; letters in their place take it.
  if (f != static_cast<Face>(face) && c.r >= 1 && c.g >= 1 && c.b >= 1) c = rgb(kGold, c.a);
  const int kk = std::max(1, static_cast<int>(std::lround(static_cast<float>(k) * u_)));
  if (art_ && art_->type().covers(f, s)) return art_->type().draw(s, std::round(x), std::round(top), f, kk, c);
  // Before the game's lettering is there: the shipped face, its capitals where the game's would stand.
  const float px = type_h(face, k) * 0.9f;
  if (face == 2) c = rgb(kGold, c.a);
  return text_->draw(s, x, top + text_->ascent(Weight::kBold, px) * 0.92f, Weight::kBold, px, c);
}

void Gadgets::header(const SDL_FRect &box, std::string_view title, float h) {
  // The poster's grey-teal band carries the title, with a crimson mark at its start.
  const float hh = std::round(h * u_);
  fill_gradient_v(r_, {box.x, box.y, box.w, hh}, rgb(kTealLight, 0.95f), rgb(kTealDark, 0.95f));
  fill_rect(r_, {box.x, box.y, std::round(5 * u_), hh}, rgb(kCrimson));
  fill_rect(r_, {box.x, box.y + hh - std::max(1.0f, std::round(2 * u_)), box.w, std::max(1.0f, std::round(2 * u_))},
            rgb(kCrimson, 0.85f));
  const int k = 3;
  const float x = box.x + std::round(22 * u_), room = box.x + box.w - x;
  // The letters scale by whole steps: where a step up makes a long title wider than the band (a panel set small, above
  // or below the game on a narrow upright screen), it is set a step down.
  const int kk = std::max(1, static_cast<int>(std::lround(static_cast<float>(k) * u_)));
  if (kk > 1 && type_w(title, 0, k) > room) {
    const float keep = u_;
    u_ = static_cast<float>(kk - 1) / static_cast<float>(k);
    type(title, x, box.y + std::round((hh - type_h(0, k)) / 2), 0, k, rgb(0xffffff));
    u_ = keep;
    return;
  }
  type(title, x, box.y + std::round((hh - type_h(0, k)) / 2), 0, k, rgb(0xffffff));
}

void Gadgets::draw_speed(const SDL_FRect &box, bool full, uint64_t now_ns) {
  const float u = u_;
  header(box, "SPEED", full ? kFullHeader : kCompactHeader);
  // A game whose frame counter is not known (no row in kMemory) shows the pace alone, its speed as "--".
  const bool known = mem_ != nullptr;
  const int pct = std::clamp(speed_.percent(), 0, 100);
  const bool slow = known && pct < 100;
  const double pace = speed_.pace(now_ns);
  char pace_text[16];
  if (pace > 0)
    std::snprintf(pace_text, sizeof pace_text, "%.2f", pace);
  else
    std::snprintf(pace_text, sizeof pace_text, "--.--");
  const std::string num = known ? std::to_string(pct) : "--";
  const float left = box.x + std::round(24 * u), right = box.x + box.w - std::round(24 * u);
  const SDL_FColor gold = rgb(0xffffff), dim = rgb(kCream, 0.62f), warn = rgb(0xff8a9a);
  auto graph = [&](const SDL_FRect &g) {
    fill_rect(r_, g, rgb(0x000000, 0.38f));
    const float line = std::max(1.0f, std::round(u));
    fill_rect(r_, {g.x, g.y, g.w, line}, rgb(kCream, 0.28f));                            // 100%
    fill_rect(r_, {g.x, std::round(g.y + g.h / 2), g.w, line}, rgb(kCream, 0.10f));     // 50%
    const auto &hist = speed_.history();
    const float bw = g.w / static_cast<float>(SpeedMeter::kHistory);
    // Newest at the right; the oldest slide off the left.
    for (size_t i = 0; i < hist.size(); ++i) {
      const float v = static_cast<float>(hist[i]) / 100.0f;
      const float bx = g.x + g.w - bw * static_cast<float>(hist.size() - i);
      const float bh = std::max(line, std::round(g.h * v));
      const SDL_FColor c = hist[i] >= 100 ? rgb(kPaleRose, 0.85f) : hist[i] >= 75 ? rgb(kGold, 0.95f) : rgb(kCrimson, 1);
      fill_rect(r_, {std::round(bx + bw * 0.15f), g.y + g.h - bh, std::max(1.0f, std::round(bw * 0.7f)), bh}, c);
    }
  };
  if (full) {
    // What it means, at the right of the title band, on the title's line.
    const float hh = std::round(kFullHeader * u);
    const std::string state = !known ? "" : slow ? "SLOWDOWN" : "FULL SPEED";
    const float ty = box.y + std::round((hh - type_h(0, 3)) / 2) + type_h(0, 3) - type_h(0, 2);
    type(state, right - type_w(state, 0, 2), ty, 0, 2, slow ? warn : rgb(kCream, 0.9f));
    const float y0 = box.y + std::round((kFullHeader + 18) * u);
    // The speed in the game's gold numerals, its % in the play screen's letters.
    const float nh = type_h(2, 4);
    float x = type(num, left, y0, 2, 4, gold);
    type("%", x + std::round(6 * u), y0 + nh - type_h(0, 4), 0, 4, slow ? warn : rgb(kGold));
    // The count it comes from at the right: the game's frames done of the board's last 60.
    const std::string count =
        known ? std::to_string(speed_.advances()) + "/" + std::to_string(speed_.frames()) : std::string("--/--");
    const float line2 = y0 + nh - type_h(0, 2) - std::round(4 * u);
    const float line1 = line2 - type_h(0, 2) - std::round(8 * u);
    type(count, right - type_w(count, 0, 2), line1, 0, 2, rgb(0xffffff, 0.9f));
    type("FRAMES", right - type_w("FRAMES", 0, 2), line2, 0, 2, dim);
    const SDL_FRect g{left, y0 + nh + std::round(20 * u), right - left, std::round(64 * u)};
    graph(g);
    // The program's pace by the clock, and the board's own rate under it.
    const float vx = left + type_w("BOARD", 0, 2) + std::round(16 * u);
    auto rate = [&](const char *label, const char *value, float y, SDL_FColor c) {
      const float base = y + type_h(0, 3) - type_h(0, 2);
      type(label, left, base, 0, 2, dim);
      const float e = type(value, vx, y, 0, 3, c);
      type("FPS", e + std::round(10 * u), base, 0, 2, dim);
    };
    const float py = g.y + g.h + std::round(18 * u);
    rate("PACE", pace_text, py, rgb(0xffffff));
    rate("BOARD", "60.02", py + type_h(0, 3) + std::round(8 * u), rgb(kCream, 0.55f));
  } else {
    const float y0 = box.y + std::round((kCompactHeader + 14) * u);
    const float nh = type_h(2, 3);
    const float x = type(num, left, y0, 2, 3, gold);
    type("%", x + std::round(5 * u), y0 + nh - type_h(0, 3), 0, 3, slow ? warn : rgb(kGold));
    const SDL_FRect g{left, y0 + nh + std::round(12 * u), right - left, std::round(28 * u)};
    graph(g);
    // The pace by the clock under the graph.
    const float py = g.y + g.h + std::round(12 * u);
    const float e = type("PACE", left, py, 0, 2, dim);
    const float e2 = type(pace_text, e + std::round(12 * u), py, 0, 2, rgb(0xffffff));
    type("FPS", e2 + std::round(8 * u), py, 0, 2, dim);
  }
}

bool Gadgets::button_at(int p, int b, float &x, float &y, float &radius) const {
  const SDL_FRect &box = last_.inputs;
  if (box.w <= 0 || p < 0 || p > (two_ ? 1 : 0) || b < 0 || b > 3) return false;
  const bool full = last_.layout == GadgetLayout::kFull;
  const float u = u_;
  const float row_h = std::round((full ? kFullRow : kCompactRow) * u);
  const float top = box.y + std::round(((full ? kFullHeader : kCompactHeader) + (full ? 8 : 6)) * u);
  y = std::round(top + row_h * (static_cast<float>(p) + 0.5f));
  x = box.x + std::round((full ? 212 : 136) * u) + std::round((full ? 46 : 36) * u) * static_cast<float>(b);
  radius = std::round((full ? 19 : 13) * u);
  return true;
}

void Gadgets::draw_inputs(const SDL_FRect &box, bool full) {
  const float u = u_;
  header(box, "INPUT", full ? kFullHeader : kCompactHeader);
  const int rows = two_ ? 2 : 1;
  const float row_h = std::round((full ? kFullRow : kCompactRow) * u);
  const float top = box.y + std::round(((full ? kFullHeader : kCompactHeader) + (full ? 8 : 6)) * u);
  struct Btn {
    const char *l;
    uint32_t c;
  };
  // The panel's buttons in the colours the pad drawing gives its face buttons.
  const Btn btns[4] = {{"A", kCrimson}, {"B", 0xc08a2e}, {"C", kTealDark}, {"D", kViolet}};
  for (int p = 0; p < rows; ++p) {
    const uint8_t port = ports_[p == 0 ? 1 : 2];
    auto down = [&](int bit) { return !(port & (1u << bit)); };
    const float cy = std::round(top + row_h * (static_cast<float>(p) + 0.5f));
    if (p) fill_rect(r_, {box.x + std::round(20 * u), top + row_h, box.w - std::round(40 * u), 1}, rgb(kCream, 0.10f));
    const std::string who = p == 0 ? "1P" : "2P";
    const int lk = full ? 3 : 2;
    type(who, box.x + std::round((full ? 24 : 18) * u), cy - type_h(0, lk) / 2, 0, lk, rgb(kCream, 0.9f));
    // The stick: a gate, and the knob leaning where it is pushed.
    const float sr = std::round((full ? 34 : 24) * u), scx = box.x + std::round((full ? 128 : 84) * u);
    fill_circle(r_, scx, cy, sr, rgb(0x000000, 0.45f));
    stroke_arc(r_, scx, cy, sr, std::max(1.5f, 2 * u), 0, 6.2832f, rgb(kCream, 0.30f));
    const int dx = (down(3) ? 1 : 0) - (down(2) ? 1 : 0), dy = (down(1) ? 1 : 0) - (down(0) ? 1 : 0);
    const bool moved = dx || dy;
    const float reach = sr * 0.58f * (dx && dy ? 0.7071f : 1.0f);
    const float kx = scx + static_cast<float>(dx) * reach, ky = cy + static_cast<float>(dy) * reach;
    if (moved) thick_line(r_, scx, cy, kx, ky, std::max(2.0f, 5 * u), rgb(kGold, 0.7f));
    fill_circle(r_, kx, ky, sr * 0.38f, moved ? rgb(kGold) : rgb(kCream, 0.35f));
    // Buttons 1 to 4.
    const float br = std::round((full ? 19 : 13) * u), bx0 = box.x + std::round((full ? 212 : 136) * u),
                step = std::round((full ? 46 : 36) * u);
    for (int b = 0; b < 4; ++b) {
      const bool on = down(4 + b);
      const float bx = bx0 + step * static_cast<float>(b);
      fill_circle(r_, bx, cy, br, rgb(btns[b].c, on ? 1.0f : 0.20f));
      if (!on) stroke_arc(r_, bx, cy, br, std::max(1.0f, 1.5f * u), 0, 6.2832f, rgb(btns[b].c, 0.75f));
      const int bk = 2;
      type(btns[b].l, bx - type_w(btns[b].l, 0, bk) / 2 + std::round(u), cy - type_h(0, bk) / 2, 0, bk,
           on ? rgb(0xffffff) : rgb(kCream, 0.45f));
    }
  }
}

GadgetPlan Gadgets::plan(const Settings &s, int w, int h) const {
  return plan_gadgets(s, w, h, two_ ? 2 : 1, mem_ ? mem_->shows : 0);
}

GadgetPlan Gadgets::draw(SDL_Renderer *r, Text &text, ArtTextures &art, const Settings &s, int w, int h,
                         uint64_t now_ns) {
  const GadgetPlan p = plan(s, w, h);
  last_ = p;
  if (!p.shown()) return p;
  r_ = r;
  text_ = &text;
  art_ = &art;
  u_ = p.u > 0 ? p.u : static_cast<float>(h) / 1080.0f;
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  // The side art dims further behind them, its column a little and the panels' ground more.
  for (int side = 0; side < 2; ++side) {
    bool used = false;
    for (const SDL_FRect &b : p.boxes())
      used = used || (b.w > 0 && (p.bands ? b.y >= p.column[side].y && b.y < p.column[side].y + p.column[side].h
                                          : b.x >= p.column[side].x && b.x < p.column[side].x + p.column[side].w));
    if (used) fill_rect(r, p.column[side], rgb(0x000000, 0.30f));
  }
  const bool full = p.layout == GadgetLayout::kFull;
  for (const SDL_FRect &b : p.boxes()) {
    if (b.w <= 0) continue;
    fill_rect(r, {b.x + std::round(8 * u_), b.y + std::round(14 * u_), b.w, b.h}, rgb(0x000000, 0.35f));
    fill_rect(r, b, rgb(kDeepNavy, 0.86f));
    frame(r, b, std::max(1.0f, std::round(u_)), rgb(kCream, 0.16f));
  }
  const InkLog::Region region_speed(ink_log(), "the speed gadget", p.speed);
  if (p.speed.w > 0) draw_speed(p.speed, full, now_ns);
  {
    const InkLog::Region region_inputs(ink_log(), "the input gadget", p.inputs);
    if (p.inputs.w > 0) draw_inputs(p.inputs, full);
  }
  if (p.rank.w > 0) {
    const InkLog::Region region(ink_log(), "the rank gadget", p.rank);
    draw_rank(p.rank, full);
  }
  if (p.power.w > 0) {
    const InkLog::Region region(ink_log(), "the shot power gadget", p.power);
    draw_power(p.power, full);
  }
  if (p.medal.w > 0) {
    const InkLog::Region region(ink_log(), "the medal gadget", p.medal);
    draw_medal(p.medal, full);
  }
  if (p.lives.w > 0) {
    const InkLog::Region region(ink_log(), "the ships gadget", p.lives);
    draw_lives(p.lives, full);
  }
  if (p.items.w > 0) {
    const InkLog::Region region(ink_log(), "the item gadget", p.items);
    draw_items(p.items, full);
  }
  if (p.bombs.w > 0) {
    const InkLog::Region region(ink_log(), "the bomb gadget", p.bombs);
    draw_bombs(p.bombs, full);
  }
  if (p.shield.w > 0) {
    const InkLog::Region region(ink_log(), "the shield gadget", p.shield);
    draw_shield(p.shield, full);
  }
  if (p.boss.w > 0) {
    const InkLog::Region region(ink_log(), "the boss gadget", p.boss);
    draw_boss(p.boss, full);
  }
  if (p.pace.w > 0) {
    const InkLog::Region region(ink_log(), "the score pace gadget", p.pace);
    draw_pace(p.pace, full);
  }
  return p;
}

}  // namespace rg
