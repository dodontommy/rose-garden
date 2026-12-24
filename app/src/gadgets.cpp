#include "gadgets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <sstream>
#include <utility>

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

// Above and below the game (an upright screen): the band's edges and the room between two panels, and the tiles' size
// (gadgets_tile.cpp), those that matter most in play wider. In 1080p pixels, scaled with the band.
constexpr float kBandEdge = 16, kBandGap = 18;
constexpr float kTileH = 200, kTileMainW = 230, kTileLookW = 200;
// The marks' strip (Ui::draw_play_marks): its least width and the most it takes, at their scale; and its room from
// the gadgets beside it and from the screen's edge.
constexpr float kMarksW = 280, kMarksMostW = 340, kMarksPad = 16;

bool matters_most(SDL_FRect GadgetPlan::*box) {
  return box == &GadgetPlan::rank || box == &GadgetPlan::power || box == &GadgetPlan::items || box == &GadgetPlan::bombs ||
         box == &GadgetPlan::shield || box == &GadgetPlan::boss;
}

// A panel to lay in a band, at scale 1: its width, the height it is drawn at, and the height its row keeps for it
// (the input display's for two players, so the row stands still when player 2 comes in).
struct BandPanel {
  SDL_FRect GadgetPlan::*box;
  float w, h, keep;
  float taller = 1;  // in one row, it may stand up to so many times its height where the band is deeper (a tile)
};
struct BandFit {
  bool ok = false;
  float u = 0;
  std::vector<SDL_FRect> at;  // each panel's place
};

// Lays `panels` in one row across `band`, or two (split where it gives the larger scale), each row centred on the
// band's middle and the rows together in the middle of its height, `keep` left free at each end: at the largest scale
// up to `most`, not below `least`.
BandFit fit_band(const std::vector<BandPanel> &panels, const SDL_FRect &band, float keep, float least, float most) {
  BandFit best;
  const size_t n = panels.size();
  if (n == 0) {
    best.ok = true;
    best.u = most;
    return best;
  }
  const float room = band.w - 2 * keep;
  for (size_t split = n; split >= 1; --split) {  // the second row begins at `split` (n: one row)
    const size_t rows = split == n ? 1 : 2;
    float widest = 0, tall = 0;
    for (size_t r = 0; r < rows; ++r) {
      const size_t a = r == 0 ? 0 : split, b = r == 0 ? split : n;
      float rw = 0, rh = 0;
      for (size_t i = a; i < b; ++i) {
        rw += panels[i].w + (i > a ? kBandGap : 0);
        rh = std::max(rh, panels[i].keep);
      }
      widest = std::max(widest, rw);
      tall += rh + (r ? kBandGap : 0);
    }
    float u = std::min({most, room / (widest + 2 * kBandEdge), band.h / (tall + 2 * kBandEdge)});
    if (u < least || u <= best.u + 1e-4f) continue;
    // Whole pixels: a step smaller until every panel lies whole inside.
    for (int tries = 0; tries < 24 && u >= least; ++tries, u *= 0.99f) {
      const float gap = std::round(kBandGap * u), edge = std::round(kBandEdge * u);
      // A tile alone in its row's height takes what the band has to spare (whole-number scaling leaves more), up to
      // its own limit: its graphs and bars the taller.
      auto tall_of = [&](const BandPanel &q, float h) {
        return rows == 1 && q.taller > 1 ? std::max(std::round(h * u), std::min(std::round(h * u * q.taller), band.h - 2 * edge))
                                         : std::round(h * u);
      };
      std::vector<float> row_w(rows, 0), row_h(rows, 0);
      for (size_t i = 0; i < n; ++i) {
        const size_t r = i < split ? 0 : 1;
        row_w[r] += std::round(panels[i].w * u) + (i == 0 || i == split ? 0 : gap);
        row_h[r] = std::max(row_h[r], tall_of(panels[i], panels[i].keep));
      }
      float block = 0;
      for (size_t r = 0; r < rows; ++r) block += row_h[r] + (r ? gap : 0);
      bool whole = block <= band.h - 2 * edge;
      std::vector<SDL_FRect> at(n);
      float y = band.y + std::round((band.h - block) / 2), x = 0;
      for (size_t i = 0; i < n && whole; ++i) {
        const size_t r = i < split ? 0 : 1;
        if (i == 0 || i == split) {
          if (i == split) y += row_h[0] + gap;
          x = band.x + std::round((band.w - row_w[r]) / 2);
        }
        at[i] = {x, y, std::round(panels[i].w * u), tall_of(panels[i], panels[i].h)};
        whole = x >= band.x + keep + edge - 0.5f && x + at[i].w <= band.x + band.w - keep - edge + 0.5f;
        x += at[i].w + gap;
      }
      if (whole) {
        best = {true, u, std::move(at)};
        break;
      }
    }
  }
  return best;
}

// The room for the marks beside the panels laid in `band` (all of it when there are none), at their right.
SDL_FRect marks_room(const SDL_FRect &band, const std::vector<SDL_FRect> &at, float pad) {
  float right = -1;
  for (const SDL_FRect &b : at) right = std::max(right, b.x + b.w);
  const float x = right < 0 ? band.x + pad : right + pad;
  return {x, band.y + pad, std::max(0.0f, band.x + band.w - pad - x), std::max(0.0f, band.h - 2 * pad)};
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

namespace {

// The marks' scale on an upright screen: at most as large as the band holds two plates one under another (a replay's,
// 88 high, and slow motion's), between the size words have on a wide screen of this width and a third more; at the
// least where their titles keep the game's letters at twice their size (0.75), or the wide screen's size if larger.
struct MarksScale {
  float most, least;
};
MarksScale marks_scale(const ScreenLayout &l, int w) {
  const float W = static_cast<float>(w);
  const float most = std::clamp((l.band[0].h - 24) / 200.0f, W / 1920.0f, W / 1440.0f);
  return {most, std::min(most, std::max(W / 1920.0f, 0.75f))};
}

// The marks' strip in `room` (marks_room), at their right end, or false when it is too narrow for them.
bool marks_in(const SDL_FRect &room, const SDL_FRect &band, const MarksScale &ms, GadgetPlan &p) {
  if (room.w + 0.5f < std::round(kMarksW * ms.least)) return false;
  const float u = std::clamp(room.w / kMarksW, ms.least, ms.most);
  const float sw = std::min(room.w, std::round(kMarksMostW * u));
  const float pad = std::min(std::round(kMarksPad * u), std::max(0.0f, std::round((band.h - 200 * u) / 2)));
  p.marks = {room.x + room.w - sw, band.y + pad, sw, std::max(0.0f, band.h - 2 * pad)};
  p.marks_u = u;
  return true;
}

}  // namespace

MarksPlace marks_place(const Settings &s, int w, int h, uint32_t has) {
  MarksPlace m;
  const ScreenLayout l = layout_screen(s, w, h);
  m.u = static_cast<float>(h) / 1080.0f;
  if (!l.bands) return m;
  m.bands = true;
  const GadgetPlan p = plan_gadgets(s, w, h, 1, has, true);
  if (p.marks.w > 0) {
    m.strip = p.marks;
    m.u = p.marks_u;
    return m;
  }
  // No gadget above or below: the band above's right end.
  GadgetPlan free;
  const MarksScale ms = marks_scale(l, w);
  const float pad = std::round(kMarksPad * ms.most);
  marks_in(marks_room(l.band[0], {}, pad), l.band[0], {ms.most, ms.most}, free);
  m.strip = free.marks;
  m.u = free.marks_u;
  return m;
}

GadgetPlan plan_gadgets(const Settings &s, int w, int h, int inputs_rows, uint32_t has, bool marks) {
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
  // Held in place, not on the heap: the plan is made each frame in play.
  struct Wants {
    std::array<Want, 2 + std::size(kPlayPanels)> a{};
    size_t n = 0;
    void push_back(const Want &g) { a[n++] = g; }
    bool empty() const { return n == 0; }
    const Want *begin() const { return a.data(); }
    const Want *end() const { return a.data() + n; }
  };
  Wants want;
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
    // Above and below the game, in rows: the left column's in the band above, the right column's in the band below,
    // each band at its own scale, the largest that holds every panel asked for there, each row centred on the game.
    // Full: as tiles made for the bands (gadgets_tile.cpp), or Full's own panels where those come out larger; Compact's
    // where the tiles would be smaller than the size words have on a wide screen of this width (their letters drop to
    // the game's own size there). Compact: its panels, never larger than Full's (its scale four fifths of Full's at
    // the most). Where not all have room even compact at the smallest, those that fit, in order (the page says the
    // rest wait for room). The marks' strip (marks_place) is kept beside a row only where no band has room for it.
    p.bands = true;
    p.column[0] = l.band[0];
    p.column[1] = l.band[1];
    const float W = static_cast<float>(w);
    const float least = W / 1920.0f, most = W / 1080.0f * 1.4f, tile_least = W / 1440.0f;
    enum class Look { kFull, kTiles, kCompact };
    auto panels = [&](Look look, int side) {
      std::vector<BandPanel> out;
      for (const Want &g : want) {
        if (g.side != side) continue;
        if (look == Look::kTiles)
          out.push_back({g.box, matters_most(g.box) ? kTileMainW : kTileLookW, kTileH, kTileH, 1.35f});
        else
          out.push_back({g.box, look == Look::kFull ? kFullW : kCompactW, height(g, look == Look::kFull, inputs_rows),
                         height(g, look == Look::kFull, 2)});
      }
      return out;
    };
    float compact_most[2] = {most, most};
    if (s.gadget_layout == GadgetLayout::kCompact) {
      Settings full = s;
      full.gadget_layout = GadgetLayout::kFull;
      const GadgetPlan f = plan_gadgets(full, w, h, inputs_rows, has);
      for (int side = 0; side < 2; ++side)
        if (f.band_u[side] > 0) compact_most[side] = std::max(least, 0.8f * f.band_u[side]);
    }
    const MarksScale ms = marks_scale(l, w);
    // Kept at each end of a row so its right end holds the strip with its room from the row and from the screen's
    // edge (the row's own edge, inside the keep, gives back what rounding takes).
    const float marks_keep = std::round((kMarksW + 2 * kMarksPad) * ms.least);
    // One look in both bands, the marks' room kept in neither band, the one above or the one below: the plan, its
    // worth (the smaller band's scale; Compact's panels count for less than the others' at the same scale), or a worth
    // of 0 where not all fit, or (`need`) the marks have no room. `floor`: the least scale; 0, the look's own.
    auto try_look = [&](Look look, int keep_in, bool need, float floor, GadgetPlan &q) -> float {
      q = p;
      if (floor <= 0) floor = look == Look::kTiles ? tile_least : least;
      float worth = 1e9f;
      std::vector<SDL_FRect> at[2];
      for (int side = 0; side < 2; ++side) {
        const std::vector<BandPanel> ps = panels(look, side);
        const float top = look == Look::kCompact ? compact_most[side] : most;
        const BandFit f = fit_band(ps, l.band[side], side == keep_in ? marks_keep : 0, floor, top);
        if (!f.ok) return 0;
        for (size_t i = 0; i < ps.size(); ++i) q.*(ps[i].box) = f.at[i];
        at[side] = f.at;
        if (!ps.empty()) {
          q.band_u[side] = f.u;
          worth = std::min(worth, f.u);
        }
      }
      // The marks: beside the row where there is the more room for them, the band above where both have as much.
      const float pad = std::round(kMarksPad * ms.least);
      const SDL_FRect r0 = marks_room(l.band[0], at[0], pad), r1 = marks_room(l.band[1], at[1], pad);
      const bool placed = r1.w > r0.w + 0.5f ? marks_in(r1, l.band[1], ms, q) || marks_in(r0, l.band[0], ms, q)
                                             : marks_in(r0, l.band[0], ms, q) || marks_in(r1, l.band[1], ms, q);
      if (!placed) {
        q.marks = {};
        q.marks_u = 0;
        if (need) return 0;
      }
      q.u = worth;
      q.tiles = look == Look::kTiles;
      q.layout = look == Look::kCompact ? GadgetLayout::kCompact : GadgetLayout::kFull;
      q.fell_back = q.layout != s.gadget_layout;
      return look == Look::kCompact ? worth * 0.8f : worth;
    };
    // The look is chosen with the marks left aside, so that a mark never makes the gadgets change their look.
    std::vector<Look> looks;
    if (s.gadget_layout == GadgetLayout::kFull) looks = {Look::kFull, Look::kTiles};
    looks.push_back(Look::kCompact);
    GadgetPlan best;
    Look chosen = Look::kCompact;
    float best_worth = 0;
    for (const Look look : looks) {
      GadgetPlan q;
      const float worth = try_look(look, -1, false, 0, q);
      if (worth > best_worth + 1e-4f) {
        best = q;
        best_worth = worth;
        chosen = look;
      }
    }
    if (best_worth > 0) {
      // While a mark shows and no band has room beside its row: the row of one band (the one that loses the less)
      // laid narrower, still centred, so that it has; in the same look, smaller if it must be.
      if (!marks || best.marks.w > 0) return best;
      GadgetPlan kept;
      float kept_worth = 0;
      for (int keep_in = 0; keep_in < 2; ++keep_in) {
        GadgetPlan q;
        const float worth = try_look(chosen, keep_in, true, least, q);
        if (worth > kept_worth + 1e-4f) {
          kept = q;
          kept_worth = worth;
        }
      }
      return kept_worth > 0 ? kept : best;
    }
    // Not all of them have room even so: those that fit, in order, compact at the smallest, the marks' room kept in
    // the band with the fewer.
    GadgetPlan q = p;
    q.layout = GadgetLayout::kCompact;
    q.fell_back = s.gadget_layout == GadgetLayout::kFull;
    q.u = least;
    int counts[2] = {0, 0};
    for (const Want &g : want) ++counts[g.side];
    const int keep_in = counts[1] < counts[0] ? 1 : 0;
    std::vector<SDL_FRect> at[2];
    for (int side = 0; side < 2; ++side) {
      std::vector<BandPanel> ps = panels(Look::kCompact, side);
      const float keep = side == keep_in ? marks_keep : 0;
      BandFit f = fit_band(ps, l.band[side], keep, least, least);
      while (!f.ok && !ps.empty()) {
        ps.pop_back();
        f = fit_band(ps, l.band[side], keep, least, least);
      }
      if (ps.empty()) continue;
      for (size_t i = 0; i < ps.size(); ++i) q.*(ps[i].box) = f.at[i];
      at[side] = f.at;
      q.band_u[side] = least;
    }
    if (!q.shown()) {
      p.off = GadgetPlan::Off::kNoRoom;
      return p;
    }
    const float pad = std::round(kMarksPad * ms.least);
    marks_in(marks_room(l.band[keep_in], at[keep_in], pad), l.band[keep_in], ms, q);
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

GadgetPlan plan_dashboard(const Settings &s, int w, int h, int inputs_rows, uint32_t has) {
  GadgetPlan p;
  p.dashboard = true;
  if (s.gadget_layout == GadgetLayout::kOff) {
    p.off = GadgetPlan::Off::kLayout;
    return p;
  }
  struct Want {
    SDL_FRect GadgetPlan::*box;
    float full_h, compact_h;
    bool inputs;
  };
  std::vector<Want> want;
  if (s.gadget_speed) want.push_back({&GadgetPlan::speed, kFullSpeedH, kCompactSpeedH, false});
  if (s.gadget_inputs) want.push_back({&GadgetPlan::inputs, 0, 0, true});
  for (const PlayPanel &g : kPlayPanels)
    if ((has & g.gadget) && s.*(g.place) != GadgetPlace::kOff) want.push_back({g.box, g.full_h, g.compact_h, false});
  if (want.empty() || w <= 0 || h <= 0) {
    p.off = want.empty() ? GadgetPlan::Off::kAllOff : GadgetPlan::Off::kNoRoom;
    return p;
  }
  const bool full = s.gadget_layout == GadgetLayout::kFull;
  p.layout = s.gadget_layout;
  // In 1080p pixels: the panels' width, the gap between two in a column and between two columns (wider: the columns
  // read as columns), and the room kept free round the block (a share of the screen's shorter side).
  const float gw = full ? kFullW : kCompactW, gap = full ? 28.0f : 32.0f, col_gap = full ? 64.0f : 56.0f;
  const float W = static_cast<float>(w), H = static_cast<float>(h);
  const float margin = std::round(std::min(W, H) * 0.06f);
  const size_t n = want.size();
  std::vector<float> hh(n), shown_h(n);
  for (size_t i = 0; i < n; ++i) {
    hh[i] = want[i].inputs ? inputs_h(full, 2) : full ? want[i].full_h : want[i].compact_h;  // room for two players
    shown_h[i] = want[i].inputs ? inputs_h(full, inputs_rows) : hh[i];
  }
  // The panels in order split into `cols` columns, each a run of them, the tallest as short as it can be.
  auto split = [&](int cols, std::vector<size_t> &starts) {
    // best[k][i]: the tallest column when the first i panels go into k columns.
    const float inf = 1e30f;
    std::vector<std::vector<float>> best(static_cast<size_t>(cols) + 1, std::vector<float>(n + 1, inf));
    std::vector<std::vector<size_t>> from(static_cast<size_t>(cols) + 1, std::vector<size_t>(n + 1, 0));
    best[0][0] = 0;
    for (size_t k = 1; k <= static_cast<size_t>(cols); ++k)
      for (size_t i = 1; i <= n; ++i)
        for (size_t j = k - 1; j < i; ++j) {
          if (best[k - 1][j] >= inf) continue;
          float col = 0;
          for (size_t q = j; q < i; ++q) col += hh[q] + (q > j ? gap : 0);
          const float m = std::max(best[k - 1][j], col);
          if (m < best[k][i]) {
            best[k][i] = m;
            from[k][i] = j;
          }
        }
    starts.assign(static_cast<size_t>(cols), 0);
    size_t i = n;
    for (size_t k = static_cast<size_t>(cols); k >= 1; --k) {
      starts[k - 1] = from[k][i];
      i = from[k][i];
    }
    return best[static_cast<size_t>(cols)][n];
  };
  // The number of columns that lets them be largest; never more than twice their size beside the game on a screen as
  // high as this one is (or as wide, upright), so a few gadgets on a large screen do not become posters.
  const float cap = 2.0f * std::min(W, H) / 1080.0f;
  float best_u = 0;
  int best_cols = 1;
  std::vector<size_t> best_starts;
  for (int cols = 1; cols <= static_cast<int>(n); ++cols) {
    std::vector<size_t> starts;
    const float tall = split(cols, starts);
    const float block_w = gw * static_cast<float>(cols) + col_gap * static_cast<float>(cols - 1);
    const float uu = std::min({(W - 2 * margin) / block_w, (H - 2 * margin) / tall, cap});
    if (uu > best_u * 1.02f) {  // a column more only where it makes them larger
      best_u = uu;
      best_cols = cols;
      best_starts = starts;
    }
  }
  if (best_u <= 0) {
    p.off = GadgetPlan::Off::kNoRoom;
    return p;
  }
  const float u = best_u;
  p.u = u;
  p.columns = best_cols;
  // Laid out at that scale, in whole pixels: the block in the middle of the screen, each column from its top.
  const float pw = std::round(gw * u), pg = std::round(gap * u), pcg = std::round(col_gap * u);
  // The scale leaves room for a second player's row of the input display; the columns stack as they are now (a
  // second player coming lays them out again, at the same scale), so no gap stands under it meanwhile.
  float tallest = 0;
  for (int c = 0; c < best_cols; ++c) {
    const size_t from = best_starts[static_cast<size_t>(c)];
    const size_t to = c + 1 < best_cols ? best_starts[static_cast<size_t>(c) + 1] : n;
    float col = 0;
    for (size_t q = from; q < to; ++q) col += std::round(shown_h[q] * u) + (q > from ? pg : 0);
    tallest = std::max(tallest, col);
  }
  const float block_w = pw * static_cast<float>(best_cols) + pcg * static_cast<float>(best_cols - 1);
  const float x0 = std::round((W - block_w) / 2), y0 = std::round((H - tallest) / 2);
  for (int c = 0; c < best_cols; ++c) {
    const size_t from = best_starts[static_cast<size_t>(c)];
    const size_t to = c + 1 < best_cols ? best_starts[static_cast<size_t>(c) + 1] : n;
    float y = y0;
    const float x = x0 + static_cast<float>(c) * (pw + pcg);
    for (size_t q = from; q < to; ++q) {
      p.*(want[q].box) = {x, y, pw, std::round(shown_h[q] * u)};
      y += std::round(shown_h[q] * u) + pg;
    }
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
  std::swap(before_, play_);
  read_play(m, mem_, play_);
  const PlayReading &before = before_;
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
  auto graph = [&](const SDL_FRect &g) { speed_graph(g); };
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
    // The unit where the widest pace leaves it room (in a band above or below the game the panel may be narrower
    // than its letters, whole steps of the game's own, would have it).
    const float widest = e + std::round(12 * u) + type_w("180.06", 0, 2) + std::round(8 * u) + type_w("FPS", 0, 2);
    if (widest <= right) type("FPS", e2 + std::round(8 * u), py, 0, 2, dim);
  }
}

void Gadgets::speed_graph(const SDL_FRect &g) {
  const float u = u_;
  fill_rect(r_, g, rgb(0x000000, 0.38f));
  const float line = std::max(1.0f, std::round(u));
  fill_rect(r_, {g.x, g.y, g.w, line}, rgb(kCream, 0.28f));                         // 100%
  fill_rect(r_, {g.x, std::round(g.y + g.h / 2), g.w, line}, rgb(kCream, 0.10f));  // 50%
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
}

bool Gadgets::button_at(int p, int b, float &x, float &y, float &radius) const {
  const SDL_FRect &box = last_.inputs;
  if (box.w <= 0 || p < 0 || p > (two_ ? 1 : 0) || b < 0 || b > 3) return false;
  const bool full = last_.layout == GadgetLayout::kFull;
  const float u = last_.bands ? last_.scale_of(box) : u_;
  if (last_.tiles) {
    tile_button(box, u, two_ ? 2 : 1, p, b, x, y, radius);
    return true;
  }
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
  if (away_) {
    GadgetPlan p;
    p.off = GadgetPlan::Off::kAway;
    return p;
  }
  return plan_gadgets(s, w, h, two_ ? 2 : 1, mem_ ? mem_->shows : 0, marks_);
}

GadgetPlan Gadgets::dashboard_plan(const Settings &s, int w, int h) const {
  return plan_dashboard(s, w, h, two_ ? 2 : 1, mem_ ? mem_->shows : 0);
}

std::string Gadgets::shown_key(uint64_t now_ns) const {
  // Every value a panel draws from, as text. The pace by the clock as the panel rounds it.
  std::ostringstream k;
  const double pace = speed_.pace(now_ns);
  char pace_text[16];
  std::snprintf(pace_text, sizeof pace_text, "%.2f", pace > 0 ? pace : -1.0);
  k << speed_.percent() << ' ' << speed_.advances() << '/' << speed_.frames() << ' ' << speed_.history().size() << ' '
    << (speed_.history().empty() ? 0 : speed_.history().back()) << ' ' << pace_text << " p" << int{ports_[0]} << ','
    << int{ports_[1]} << ',' << int{ports_[2]} << (two_ ? " 2P" : "") << " c" << counter_;
  const PlayReading &q = play_;
  k << " r" << q.in_play << q.out << q.p2_in_play << ' ' << q.stage_counter << ' ' << q.rank_raw << ' ' << q.rank_top << ' '
    << q.rank_ceiling << " l" << q.lives << ' ' << q.bombs << ' ' << q.pieces << ' ' << q.power << ' ' << q.power_count
    << ' ' << q.power_need << ' ' << q.charge << ' ' << q.ship_speed << q.speeds_up << ' ' << q.hits << ' ' << q.score
    << " m" << q.medal_step << ' ' << q.medal_value << ' ' << q.medals_out << " d" << q.drop_place << ' '
    << q.drop_length << ' ' << q.kills << '/' << q.kills_every << q.every_kill << q.extend_next << ':';
  for (const uint8_t c : q.next_codes) k << int{c} << ',';
  int out = 0;
  for (const int i : q.items_out) out += i >= 0;
  k << " i" << out << " h" << history_.frames() << ' ' << history_.points().size();
  k << " b" << static_cast<int>(boss_.state()) << ' ' << boss_.core().health << '/' << boss_.core().top << ' '
    << boss_.elapsed() << boss_.timed();
  for (const BossWatch::Part &part : boss_.parts()) k << ',' << part.health << '/' << part.top;
  k << " s" << static_cast<int>(pace_.state()) << pace_.compares() << ' ' << pace_.difference() << ' '
    << pace_.best_here() << pace_.new_best() << ' ' << pace_.history().frames();
  return k.str();
}

GadgetPlan Gadgets::draw_dashboard(SDL_Renderer *r, Text &text, ArtTextures &art, const Settings &s, int w, int h,
                                   uint64_t now_ns) {
  const GadgetPlan p = dashboard_plan(s, w, h);
  dash_last_ = p;
  if (!p.shown()) return p;
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  draw_panels(r, text, art, p, h, now_ns);
  return p;
}

GadgetPlan Gadgets::draw(SDL_Renderer *r, Text &text, ArtTextures &art, const Settings &s, int w, int h,
                         uint64_t now_ns) {
  const GadgetPlan p = plan(s, w, h);
  last_ = p;
  if (!p.shown()) return p;
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  draw_columns(r, p);
  draw_panels(r, text, art, p, h, now_ns);
  return p;
}

void Gadgets::draw_columns(SDL_Renderer *r, const GadgetPlan &p) {
  // The side art dims further behind them, its column a little and the panels' ground more.
  for (int side = 0; side < 2; ++side) {
    bool used = false;
    for (const SDL_FRect &b : p.boxes())
      used = used || (b.w > 0 && (p.bands ? b.y >= p.column[side].y && b.y < p.column[side].y + p.column[side].h
                                          : b.x >= p.column[side].x && b.x < p.column[side].x + p.column[side].w));
    if (used) fill_rect(r, p.column[side], rgb(0x000000, 0.30f));
  }
}

void Gadgets::begin(SDL_Renderer *r, Text &text, ArtTextures &art, const GadgetPlan &p, int h) {
  r_ = r;
  text_ = &text;
  art_ = &art;
  u_ = p.u > 0 ? p.u : static_cast<float>(h) / 1080.0f;
}

void Gadgets::draw_frames(const GadgetPlan &p) {
  const float u0 = u_;
  for (const SDL_FRect &b : p.boxes()) {
    if (b.w <= 0) continue;
    u_ = p.bands ? p.scale_of(b) : u0;
    fill_rect(r_, {b.x + std::round(8 * u_), b.y + std::round(14 * u_), b.w, b.h}, rgb(0x000000, 0.35f));
    fill_rect(r_, b, rgb(kDeepNavy, p.dashboard ? 0.90f : 0.86f));
    frame(r_, b, std::max(1.0f, std::round(u_)), rgb(kCream, 0.16f));
  }
  u_ = u0;
}

void Gadgets::draw_panels(SDL_Renderer *r, Text &text, ArtTextures &art, const GadgetPlan &p, int h, uint64_t now_ns) {
  begin(r, text, art, p, h);
  draw_frames(p);
  for (int i = 0; i < kPanels; ++i) draw_panel(i, p, now_ns);
}

GadgetPlan Gadgets::draw_ground(SDL_Renderer *r, Text &text, ArtTextures &art, const Settings &s, int w, int h) {
  const GadgetPlan p = plan(s, w, h);
  last_ = p;
  begin(r, text, art, p, h);
  if (!p.shown()) return p;
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  draw_columns(r, p);
  draw_frames(p);
  return p;
}

void Gadgets::draw_panel(int which, const GadgetPlan &p, uint64_t now_ns) {
  const SDL_FRect b = p.boxes()[static_cast<size_t>(which)];
  if (b.w <= 0) return;
  const float u0 = u_;
  // Each at its band's scale (beside the game, all at one).
  u_ = p.bands ? p.scale_of(b) : u0;
  const bool full = p.layout == GadgetLayout::kFull, tiles = p.tiles;
  static const char *const kRegion[kPanels] = {"the speed gadget", "the input gadget",  "the rank gadget",
                                               "the shot power gadget", "the medal gadget", "the ships gadget",
                                               "the item gadget",  "the bomb gadget",   "the shield gadget",
                                               "the boss gadget",  "the score pace gadget"};
  const InkLog::Region region(ink_log(), kRegion[which], b);
  switch (which) {
    case 0: tiles ? tile_speed(b, now_ns) : draw_speed(b, full, now_ns); break;
    case 1: tiles ? tile_inputs(b) : draw_inputs(b, full); break;
    case 2: tiles ? tile_rank(b) : draw_rank(b, full); break;
    case 3: tiles ? tile_power(b) : draw_power(b, full); break;
    case 4: tiles ? tile_medal(b) : draw_medal(b, full); break;
    case 5: tiles ? tile_lives(b) : draw_lives(b, full); break;
    case 6: tiles ? tile_items(b) : draw_items(b, full); break;
    case 7: tiles ? tile_bombs(b) : draw_bombs(b, full); break;
    case 8: tiles ? tile_shield(b) : draw_shield(b, full); break;
    case 9: tiles ? tile_boss(b) : draw_boss(b, full); break;
    case 10: tiles ? tile_pace(b) : draw_pace(b, full); break;
    default: break;
  }
  u_ = u0;
}

namespace {

// FNV-1a over what a panel draws from.
struct Key {
  uint64_t k = 1469598103934665603ull;
  void add(uint64_t v) {
    for (int i = 0; i < 8; ++i, v >>= 8) k = (k ^ (v & 0xff)) * 1099511628211ull;
  }
  void addf(float v) {
    uint32_t u = 0;
    std::memcpy(&u, &v, sizeof u);
    add(u);
  }
  void rect(const SDL_FRect &r) { addf(r.x), addf(r.y), addf(r.w), addf(r.h); }
  void points(const std::vector<RankHistory::Point> &pts) {
    add(pts.size());
    for (const RankHistory::Point &q : pts) {
      add(static_cast<uint64_t>(static_cast<uint32_t>(q.hi)) << 32 | static_cast<uint32_t>(q.lo));
      add(q.life_lost);
    }
  }
};

}  // namespace

uint64_t Gadgets::ground_key(const GadgetPlan &p) const {
  Key k;
  k.add(static_cast<uint64_t>(p.off));
  k.add(static_cast<uint64_t>(p.layout));
  k.add(p.bands), k.add(p.tiles), k.add(p.dashboard);
  k.addf(p.u), k.addf(p.band_u[0]), k.addf(p.band_u[1]);
  for (const SDL_FRect &b : p.boxes()) k.rect(b);
  k.rect(p.column[0]), k.rect(p.column[1]);
  return k.k;
}

uint64_t Gadgets::panel_key(int which, const GadgetPlan &p, uint64_t now_ns) const {
  // Every value draw_panel(which) reads, with its place, scale and layout, and the faces that set its words: a panel
  // whose key is the same draws the same.
  Key k;
  const SDL_FRect &b = p.boxes()[static_cast<size_t>(which)];
  k.add(static_cast<uint64_t>(which));
  k.rect(b);
  k.addf(p.bands ? p.scale_of(b) : p.u);
  k.add(static_cast<uint64_t>(p.layout)), k.add(p.tiles), k.add(p.bands), k.add(p.dashboard);
  k.add(reinterpret_cast<uintptr_t>(art_)), k.add(reinterpret_cast<uintptr_t>(text_));
  if (art_) {
    for (const Face f : {Face::kSmall, Face::kLarge, Face::kNumerals}) k.add(art_->type().ok(f));
    k.add(art_->type().drops());
  }
  k.add(mem_ != nullptr);
  const PlayReading &q = play_;
  auto n = [](auto v) { return static_cast<uint64_t>(v); };
  switch (which) {
    case 0: {
      k.add(n(speed_.percent())), k.add(n(speed_.advances())), k.add(n(speed_.frames()));
      k.add(speed_.history().size());
      for (const uint8_t h : speed_.history()) k.add(h);
      // The pace by the clock as the panel writes it.
      const double pace = speed_.pace(now_ns);
      char pace_text[16];
      std::snprintf(pace_text, sizeof pace_text, "%.2f", pace > 0 ? pace : -1.0);
      for (const char *c = pace_text; *c; ++c) k.add(static_cast<uint8_t>(*c));
      break;
    }
    case 1: k.add(ports_[0]), k.add(ports_[1]), k.add(ports_[2]), k.add(two_); break;
    case 2:
      k.add(q.in_play), k.add(q.rank_raw), k.add(q.rank_top), k.add(q.rank_ceiling), k.add(counter_ & 8);
      k.add(n(history_.frames() / 60));
      k.points(history_.points());
      break;
    case 3: k.add(q.in_play), k.add(n(q.power)), k.add(n(q.power_count)), k.add(n(q.power_need)); break;
    case 4: k.add(q.in_play), k.add(n(q.medal_value)), k.add(n(q.medal_step)), k.add(n(q.medals_out)); break;
    case 5: k.add(q.in_play), k.add(n(q.lives)), k.add(n(q.hits)), k.add(q.extend_next); break;
    case 6:
      k.add(q.in_play), k.add(n(q.drop_place)), k.add(n(q.drop_length)), k.add(q.extend_next);
      k.add(n(q.medal_step)), k.add(n(q.medal_value)), k.add(n(q.kills_every)), k.add(n(q.kills)), k.add(q.every_kill);
      k.add(q.next_codes.size());
      for (const uint8_t c : q.next_codes) k.add(c);
      k.add(q.items_out.size());
      for (const int i : q.items_out) k.add(n(i));
      for (const int i : q.items_sub) k.add(n(i));
      break;
    case 7: k.add(q.in_play), k.add(n(q.bombs)), k.add(n(q.pieces)); break;
    case 8: k.add(q.in_play), k.add(n(q.charge)), k.add(n(q.ship_speed)), k.add(q.speeds_up); break;
    case 9:
      k.add(n(boss_.state())), k.add(n(boss_.core().health)), k.add(n(boss_.core().top));
      k.add(n(boss_.elapsed())), k.add(boss_.timed());
      k.add(boss_.parts().size());
      for (const BossWatch::Part &part : boss_.parts()) k.add(n(part.health)), k.add(n(part.top));
      break;
    case 10:
      k.add(n(pace_.state())), k.add(pace_.compares()), k.add(pace_.new_best());
      k.add(pace_.best().known()), k.add(n(pace_.best().score));
      k.add(n(pace_.difference()));
      k.points(pace_.history().points());
      break;
    default: break;
  }
  return k.k;
}

}  // namespace rg
