// Gadgets beside the playfield (docs/plans/m4-feel.toml, "gadgets"): small information panels in the space beside
// the game, as M2's ShotTriggers ports have them, set in the game's own lettering and numerals (game_type.h) and the
// menus' colours, over the side panels' art, which dims further behind them.
//
// They only read the machine: nothing here presses a button, writes memory or marks a credit casual. They are drawn
// over the screen as shown (App::render), never into the board's own picture, so the native screenshot and a
// replay's end picture never hold them. They show in play and while a replay plays.
//
// - Speed: the game's speed now, as the share of the last second's board frames in which the game's own frame
//   counter advanced (it stands still while the board repeats a picture: slowdown), a short history of it, and the
//   program's pace by the clock in frames a second beside the board's 60.02.
// - Inputs: the stick and buttons as the game received them in the last frame (Machine::input_ports), player 2's
//   too once player 2 has pressed anything.
//
// And the play gadgets, from the game's own memory (gadgets_play.cpp, gadgets_versus.cpp), each address found and
// verified for its game (docs/notes/findings.md, "Rank, medals, items and bombs", "Bosses: health and time on screen",
// "Score pace" and "Gadgets for Black Label and Pink Sweets"). Which a game has is chosen for that game (kMemory in
// gadgets.cpp); one that means nothing in it is absent there, not empty:
// - Rank (Ibara, Pink Sweets): a gauge that fills as the game gets harder, after the one Black Label draws itself,
//   which so has no such gadget; the raw number and the credit's history small under it.
// - Shot power (Black Label, in the rank's place): the shot's level, and the power items toward the next.
// - Medal (Ibara, Black Label): what the next medal is worth, and the chain's step.
// - Ships (Pink Sweets): the number in stock as the game holds it, also where its own display cannot draw it, and the
//   hits toward the next 1UP.
// - Drop order: what the game's drop order gives next, to an item carrier shot down or to the last of a count of
//   other kills (the count shown), and what it gives after; Pink Sweets' 1UP when the hits are there. Items from
//   anything else (bonuses, ground targets, a ship's items lost as it is hit) are not in the order and leave it alone.
// - Bombs (Ibara, Black Label): whole bombs and bomb pieces.
// - Shield (Pink Sweets, in the bombs' place): the shield's charge, and the ship's speed.
// - Boss: a boss's or mid-boss's health and its parts', and how long it has been on screen (boss_watch.h).
// - Score pace: the score against the best credit's at the same point, and that difference over the credit
//   (score_pace.h). It alone keeps a file: the best credit's curve.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "boss_watch.h"
#include "score_pace.h"
#include "screen.h"
#include "settings.h"

namespace ibara {
class Machine;
}

namespace rg {

// The self-test's start for the gadgets (gadgets_selftest.cpp); the other starts number from 1 up.
constexpr int kGadgetSelftestPhase = 20;
constexpr int kPlayGadgetSelftestPhase = 21;  // the play gadgets' (gadgets_play_selftest.cpp)

class ArtTextures;
class Text;

// The play gadgets, as bits of the set a game has.
enum PlayGadget : uint32_t {
  kRankGadget = 1,
  kPowerGadget = 2,
  kMedalGadget = 4,
  kLivesGadget = 8,
  kItemsGadget = 16,
  kBombsGadget = 32,
  kShieldGadget = 64,
  kBossGadget = 128,
  kPaceGadget = 256,
};
constexpr uint32_t kIbaraGadgets = kRankGadget | kMedalGadget | kItemsGadget | kBombsGadget | kBossGadget | kPaceGadget;

// Where a game's enemy slots keep what the boss gadget reads (boss_watch.h): offsets into a slot, and which of its
// flags say that a shot can hit it.
struct EnemyLayout {
  uint32_t size = 0xB4;
  uint32_t up = 0x24, across = 0x28, health = 0x3C, score = 0x40, generation = 0x82;
  uint32_t open = 0x03000000;  // any of these: a shot can hit it,
  uint32_t shut = 0;           // unless one of these is set
  uint32_t big = 0x8000;       // a boss's core has it; 0: this game's need not
};

// Where each game keeps what the gadgets read, found and verified in its program (docs/notes/findings.md, as above).
// An address left 0 is one the game has not, or none of its gadgets needs. Work RAM, big-endian.
struct GadgetMemory {
  const char *game;        // GameDesc::id
  uint32_t shows = 0;      // the play gadgets it has (PlayGadget)
  uint32_t frame_counter;  // 32 bits; +1 for each frame the game's main loop finishes
  // The rank, 32 bits, LOWER is harder, 0 the hardest: play takes from it, a life lost adds to it up to the ceiling. A
  // credit's first ceiling is the table's entry for the difficulty (a byte), `rank_top_step` bytes apart.
  uint32_t rank = 0, rank_ceiling = 0, rank_tops = 0, rank_top_step = 4, difficulty = 0;
  // Player 1's block, `player_size` bytes, player 2's after it: +0 the state (`state_on` in play), and offsets into it.
  uint32_t player = 0, player_size = 0;
  uint8_t state_on = 0xDC;
  uint32_t lives = 0, score = 0, bombs = 0, pieces = 0;
  uint32_t power = 0, power_count = 0, power_needs = 0;  // the level, the items toward the next; a byte per level: how many
  uint32_t charge = 0, ship_speed = 0;                   // the shield's (0 to 0x80); the speed's place in its round (0 to 5)
  uint32_t hits = 0, hits_less = 0;  // 16 bits each: past 2,500 more of the first than the second a carrier drops a 1UP
  uint32_t medal_step = 0;   // byte: the chain's step, 0 to 18; the next medal is worth the step's score
  uint32_t item_scores = 0;  // 32 bits per item kind, 8 apart: where its steps are, 16 bytes each, +4 the score
  // The items in the air: `item_slots` of `item_size` bytes, +0 flags, +4 kind, +8 step. One is in the air when its
  // flags under `item_mask` are `item_live`.
  uint32_t item_pool = 0, item_slots = 0x140, item_size = 0x54, item_mask = 0xF0000000, item_live = 0xD0000000;
  // The drop order (findings.md, "What takes from the drop order"): only an item carrier shot down, or the last of a
  // count of other kills, takes its next item; every other item comes from elsewhere and leaves it alone.
  uint32_t drop_order = 0;   // Ibara's and Black Label's: bytes, 0xFF after the last. Pink Sweets': 8 pairs, kind and type
  bool drop_pairs = false;
  // Bytes, one for each value of `drop_index` (the game's own index: 0 in a credit of player 1, 1 in the title's
  // demonstration): where in the order the next item is, and the kills counted toward the next that takes from it.
  uint32_t drop_place = 0, drop_index = 0, kills = 0;
  int kills_every = 0;        // that count's length: the last of so many kills takes from the order
  uint32_t every_kill = 0;    // Black Label: a long; above 6, every kill takes from the order
  uint32_t kills_off = 0;     // Pink Sweets: a byte; not 0, no kill is counted
  uint32_t extend_mode = 0;   // Pink Sweets: the credit's mode, a byte; 3 gives no 1UP
  uint32_t enemies = 0;      // the enemy slots
  EnemyLayout enemy;
  // The stage counter: 0 no credit, 1 the ship select, 2 the first stage and up. Pink Sweets has none: its stage byte
  // (0 the first, 0xFF as a credit is set up) in the scene that is a stage's (the byte `scene` not 0).
  uint32_t stage_counter = 0, scene = 0, stage = 0;
  bool plays() const { return player != 0; }
};
const GadgetMemory *gadget_memory(std::string_view game_id);
// Whether the gadgets read `game_id`'s play at all, and the play gadgets it has.
bool gadget_play_known(std::string_view game_id);
uint32_t gadget_set(std::string_view game_id);
// The counter's value in `m`'s work RAM, or 0 when `mem` is null.
uint32_t read_frame_counter(const ibara::Machine &m, const GadgetMemory *mem);

// What an item carrier's drop code gives (the game's item spawn, findings.md): the item's kind and its step or
// type, which a carrier picks by chance for one code (`sub_known` false). Pink Sweets' kinds are given these numbers
// (read_play); it has no pieces, levels or bombs.
struct GadgetDrop {
  int kind = 0;  // 0 shot, 1 option, 2 bomb piece, 3 medal, 4 shot level, 5 bomb, 6 extend, 7 bonus
  int sub = 0;
  bool sub_known = true;
};
GadgetDrop gadget_drop(uint8_t code, int medal_step);
// Its name as the gadget shows it, in capitals; and its colour there.
const char *gadget_item_name(int kind);
uint32_t gadget_item_colour(int kind);

// What the play gadgets read after a board frame.
struct PlayReading {
  bool known = false;    // the game has the addresses
  bool in_play = false;  // player 1 is in a credit: on, hit or coming back
  bool out = false;      // player 1 is out: the state is 0
  bool p2_in_play = false;
  int stage_counter = 0;
  uint32_t rank_raw = 0;
  uint32_t rank_top = 0, rank_ceiling = 0;  // the easiest a credit begins with, and the easiest it can be now
  int rank = 0;  // (0x1000000 - raw) / 256: rises as the game gets harder
  int lives = 0, bombs = 0, pieces = 0;
  int power = 0, power_count = 0, power_need = 0;
  int charge = 0;       // the shield's, 0 to kFullCharge
  int ship_speed = 0;   // 0 to 3
  bool speeds_up = true;  // the next change makes it faster
  int hits = 0;           // toward the 1UP
  uint32_t score = 0;
  int medal_step = 0;        // 0 to 18
  uint32_t medal_value = 0;  // the next medal's score; 0 when not read
  int medals_out = 0;        // medals in the air
  int drop_place = 0, drop_length = 0;  // where the next is in the order, and the order's length
  int kills = 0, kills_every = 0;       // kills counted toward the next, of how many (0: the game counts none)
  bool every_kill = false;              // Black Label: every kill takes from the order now
  // The hits are there: the next item that comes in the upper half is a 1UP, whatever would have come (next_codes[0] is
  // then the 1UP, and next_codes[1] what the order gives lower down).
  bool extend_next = false;
  std::vector<uint8_t> next_codes;  // the codes the order gives next, the next first (up to 6)
  std::vector<int> items_out;       // each slot of the item pool: its kind while in the air, else -1
  std::vector<int> items_sub;       // and its step or type
};
PlayReading read_play(const ibara::Machine &m, const GadgetMemory *mem);
// The same into `p`, whose lists keep their room (no memory taken once they have it).
void read_play(const ibara::Machine &m, const GadgetMemory *mem, PlayReading &p);
constexpr int kRankShift = 8;
constexpr int rank_shown(uint32_t raw) {
  return raw >= 0x1000000u ? 0 : static_cast<int>((0x1000000u - raw) >> kRankShift);
}
// How full the rank's gauge is, 0 to 1: empty at the easiest a credit begins with, full at 0, the hardest.
constexpr float rank_fill(uint32_t raw, uint32_t top) {
  return top == 0 || raw >= top ? 0.0f : static_cast<float>(top - raw) / static_cast<float>(top);
}
constexpr int kMaxPower = 6, kFullCharge = 0x80, kExtendHits = 2501;
constexpr int kEndlessShips = 6;  // Pink Sweets: with this many in stock, a ship lost is not taken from it

// The speed meter's model: fed once after every board frame.
class SpeedMeter {
 public:
  static constexpr int kWindow = 60;        // board frames: the last second
  static constexpr int kSampleEvery = 15;   // board frames between two points of the history
  static constexpr int kHistory = 48;       // points kept: twelve seconds
  void reset();
  // After a board frame: the game's frame counter as it stands now, and the clock (ns).
  void frame(uint32_t counter, uint64_t now_ns);
  // After a board frame of a game whose counter is not known: the clock alone (pace, no percentage).
  void clock(uint64_t now_ns);
  // Board frames in the window, and those in which the counter advanced.
  int frames() const { return static_cast<int>(advanced_.size()); }
  int advances() const;
  // The game's speed: advances over board frames, as a whole percentage (100 before any frame).
  int percent() const;
  // The speed at each history point, oldest first (0..100).
  const std::deque<uint8_t> &history() const { return history_; }
  // Board frames a second by the clock over the last two seconds; < 0 while not known (fewer than half a second of
  // frames, or the board stopped).
  double pace(uint64_t now_ns) const;

 private:
  std::deque<uint8_t> advanced_;
  std::deque<uint64_t> times_;
  std::deque<uint8_t> history_;
  uint32_t last_ = 0;
  bool have_last_ = false;
  int since_sample_ = 0;
};

// Where the gadgets go on a `w` x `h` screen with these settings, and why not when they do not.
struct GadgetPlan {
  // kAway: they are on a screen of their own (Settings > Gadgets > Gadget screen), not beside the game.
  enum class Off { kNone, kLayout, kAllOff, kRotated, kNoRoom, kAway };
  Off off = Off::kNone;
  GadgetLayout layout = GadgetLayout::kOff;  // as drawn: Compact when Full has no room
  bool fell_back = false;
  bool crowded = false;  // too many on one side: some there are not placed
  SDL_FRect speed{}, inputs{};  // empty (w 0) when not shown
  SDL_FRect rank{}, power{}, medal{}, lives{}, items{}, bombs{}, shield{}, boss{}, pace{};
  SDL_FRect column[2]{};        // the room beside the game, left and right (in `bands`: above and below)
  // An upright screen (ScreenLayout::bands): the left column's gadgets in a row (or two) across the band above the game,
  // the right column's in the band below, each row centred on the game. Each band has its own scale (1080p pixels to
  // the screen's), as large as it holds them. With Full they are tiles there, made for the bands' height: those that
  // matter most in play (rank, shot power, the drop order, bombs, shield, the boss) wider than those only looked up.
  bool bands = false;
  bool tiles = false;
  float u = 0;          // the scale they are drawn at (in `bands`, the smaller band's); 0: the screen's height over 1080
  float band_u[2]{};    // in `bands`: each band's
  // In `bands`: where the marks over play stand while there are any (marks_place), clear of every gadget and the game.
  SDL_FRect marks{};
  float marks_u = 0;
  // A dashboard (plan_dashboard): every gadget on a screen of their own, in columns, `columns` of them.
  bool dashboard = false;
  int columns = 0;
  // The scale the panel `b` is drawn at.
  float scale_of(const SDL_FRect &b) const {
    if (!bands) return u;
    return b.y >= column[1].y && column[1].h > 0 ? band_u[1] : band_u[0];
  }
  bool shown() const {
    for (const SDL_FRect &b : boxes())
      if (b.w > 0) return true;
    return false;
  }
  // Every panel, shown or not, in the order they stack.
  std::array<SDL_FRect, 11> boxes() const {
    return {speed, inputs, rank, power, medal, lives, items, bombs, shield, boss, pace};
  }
};
// `inputs_rows`: player rows the input display holds (1, or 2 when two play). `has`: the play gadgets the game has
// (gadget_set); no other is placed. `marks`: a mark over play (or a note) shows now: on an upright screen it is given a
// place (GadgetPlan::marks) clear of every gadget, a row laid narrower, still centred, where no band has room beside
// its row; without one the gadgets keep nothing for it.
GadgetPlan plan_gadgets(const Settings &s, int w, int h, int inputs_rows = 1, uint32_t has = kIbaraGadgets,
                        bool marks = false);
// The same gadgets on a `w` x `h` screen of their own (gadget_screen.h): a dashboard to be read at a glance from the
// corner of the eye. Every gadget switched on (whatever its side), in the order they stack, in columns down a block in
// the middle of the screen; the number of columns the one that lets them be largest (a wide screen takes more, an
// upright one fewer), never larger than twice the size they have beside the game. Layout Off shows none; the
// picture's rotation is the game's screen's, not this one's.
GadgetPlan plan_dashboard(const Settings &s, int w, int h, int inputs_rows = 1, uint32_t has = kIbaraGadgets);

// Where the marks over play (Ui::draw_play_marks: a replay, the speed, a casual credit) and the program's notes in
// play stand on an upright screen, and the scale they are set at: a strip in a band, beside the row of gadgets there
// (the band above's right end where it has room), over the side art alone. Nothing is kept for them while none shows;
// while one does (plan_gadgets with `marks`), where no band has room beside its gadgets, one band's row is laid
// narrower, still centred, so that one has. `has`: the play gadgets the game has (gadget_set). Beside the game
// (`bands` false) they keep the screen's top left.
struct MarksPlace {
  bool bands = false;
  SDL_FRect strip{};
  float u = 1;
};
MarksPlace marks_place(const Settings &s, int w, int h, uint32_t has);

class Gadgets {
 public:
  // A new board (power-on, a replay's board, a state loaded): what was read of the old one goes. The best credit's
  // curve is the one in `data`; `mark` is what the state loaded kept (mark()).
  void reset(std::string_view game_id, const std::filesystem::path &data, std::string_view mark = {});
  // After each board frame. `plain`: the credit may be kept as the best one (played, and not casual).
  void after_frame(const ibara::Machine &m, uint64_t now_ns, bool plain);
  // The player leaves the credit (the board goes): its score stands.
  void leave_credit() { pace_.leave(); }
  // What a save state keeps for them: where the stage and the boss on screen began by the game's frame counter.
  std::string mark() const;
  // An error with the best credit's curve, once.
  std::string take_problem() { return pace_.take_problem(); }
  // Draws them over the screen as shown on the current target, `w` x `h`, beside the game as `s` places it. Returns
  // the plan drawn.
  GadgetPlan draw(SDL_Renderer *r, Text &text, ArtTextures &art, const Settings &s, int w, int h, uint64_t now_ns);
  // draw() in parts, for a caller that keeps what does not change (play_canvas.h). The ground: the columns dimmed and
  // every panel's shadow, ground and frame, on the current target; returns the plan. Then each panel's contents
  // (0 to kPanels - 1, in GadgetPlan::boxes' order), on the current target, inside its box. A panel's key is the same
  // while it would draw the same; the ground's, while the ground would.
  static constexpr int kPanels = 11;
  GadgetPlan draw_ground(SDL_Renderer *r, Text &text, ArtTextures &art, const Settings &s, int w, int h);
  void draw_panel(int which, const GadgetPlan &p, uint64_t now_ns);
  uint64_t ground_key(const GadgetPlan &p) const;
  uint64_t panel_key(int which, const GadgetPlan &p, uint64_t now_ns) const;
  // The plan the parts draw, its renderer, type and art: as draw_ground sets them, for a frame that keeps the ground.
  void begin(SDL_Renderer *r, Text &text, ArtTextures &art, const GadgetPlan &p, int h);
  void keep_plan(const GadgetPlan &p) { last_ = p; }
  // Where the next draw will put them (before the screen under them is drawn).
  GadgetPlan plan(const Settings &s, int w, int h) const;
  // Whether a mark over play or a note shows with the next draw (plan_gadgets' `marks`).
  void set_marks(bool on) { marks_ = on; }
  // They are on a screen of their own (gadget_screen.h): beside the game none are planned or drawn (Off::kAway).
  void set_away(bool away) { away_ = away; }
  bool away() const { return away_; }
  // Draws them as a dashboard (plan_dashboard) on the current target of `r`, `w` x `h`, with that renderer's own type
  // and art; the screen under them is the caller's. Returns the plan drawn (also dashboard_plan()).
  GadgetPlan draw_dashboard(SDL_Renderer *r, Text &text, ArtTextures &art, const Settings &s, int w, int h,
                            uint64_t now_ns);
  GadgetPlan dashboard_plan(const Settings &s, int w, int h) const;
  const GadgetPlan &last_dashboard() const { return dash_last_; }
  // What they would show now, as words: the same while every number, bar and light they draw is the same (the
  // gadgets' screen is drawn again only when it changes).
  std::string shown_key(uint64_t now_ns) const;

  const SpeedMeter &speed() const { return speed_; }
  bool reads_memory() const { return mem_ != nullptr; }
  bool reads_play() const { return mem_ && mem_->plays(); }
  // The play gadgets' reading after the last frame, and the credit's rank.
  const PlayReading &play() const { return play_; }
  const RankHistory &rank_history() const { return history_; }
  // The self-test's: the play gadgets show `p` until the next board frame is read.
  void show_for_test(const PlayReading &p) { play_ = p; }
  BossWatch &boss() { return boss_; }
  // Where the last draw put the boss's own bar.
  const SDL_FRect &boss_bar() const { return boss_bar_; }
  // And the rank's gauge (inside its frame).
  const SDL_FRect &rank_gauge() const { return rank_gauge_; }
  ScorePace &pace() { return pace_; }
  uint32_t counter() const { return counter_; }
  // The ports as the game received them in the last frame: C, D (player 1), L (player 2), active low.
  const std::array<uint8_t, 3> &ports() const { return ports_; }
  bool two_players() const { return two_; }
  // What the last draw planned, and where it drew player `p`'s button `b` (0-3): its centre and radius.
  const GadgetPlan &last_plan() const { return last_; }
  bool button_at(int p, int b, float &x, float &y, float &radius) const;

 private:
  // Every panel of `p` on `r` (its scale, its frames and its contents).
  void draw_panels(SDL_Renderer *r, Text &text, ArtTextures &art, const GadgetPlan &p, int h, uint64_t now_ns);
  void draw_columns(SDL_Renderer *r, const GadgetPlan &p);  // the side art dimmed behind the columns in use
  void draw_frames(const GadgetPlan &p);                    // every panel's shadow, ground and frame
  void draw_speed(const SDL_FRect &box, bool full, uint64_t now_ns);
  void draw_inputs(const SDL_FRect &box, bool full);
  // gadgets_play.cpp
  void draw_rank(const SDL_FRect &box, bool full);
  void draw_power(const SDL_FRect &box, bool full);
  void draw_medal(const SDL_FRect &box, bool full);
  void draw_lives(const SDL_FRect &box, bool full);
  void draw_items(const SDL_FRect &box, bool full);
  void draw_bombs(const SDL_FRect &box, bool full);
  void draw_shield(const SDL_FRect &box, bool full);
  // gadgets_versus.cpp
  void draw_boss(const SDL_FRect &box, bool full);
  void draw_pace(const SDL_FRect &box, bool full);
  // gadgets_tile.cpp: the same as tiles, above and below the game (GadgetPlan::tiles).
  void tile_speed(const SDL_FRect &box, uint64_t now_ns);
  void tile_inputs(const SDL_FRect &box);
  void tile_rank(const SDL_FRect &box);
  void tile_power(const SDL_FRect &box);
  void tile_medal(const SDL_FRect &box);
  void tile_lives(const SDL_FRect &box);
  void tile_items(const SDL_FRect &box);
  void tile_bombs(const SDL_FRect &box);
  void tile_shield(const SDL_FRect &box);
  void tile_boss(const SDL_FRect &box);
  void tile_pace(const SDL_FRect &box);
  // A tile's line: `label` dim at the left, `value` at the right, both small, their cells' top at `top`. Where the
  // label and `widest` (the widest value the line ever holds; the value when empty) do not fit side by side, the label
  // stands on a line of its own above the value, so a label never comes and goes with the value. Returns the foot;
  // tile_line_h the height it takes.
  float tile_line(const SDL_FRect &box, float top, std::string_view label, std::string_view value, SDL_FColor c,
                  std::string_view widest = {});
  float tile_line_h(const SDL_FRect &box, std::string_view label, std::string_view widest) const;
  // Where a tile of the input display at scale `u`, with `rows` players, has player `p`'s button `b`: its centre and
  // radius.
  static void tile_button(const SDL_FRect &box, float u, int rows, int p, int b, float &x, float &y, float &radius);
  // Shared by the panels and the tiles: the speed's history, the credit's rank and its score against the best.
  void speed_graph(const SDL_FRect &g);
  void rank_graph(const SDL_FRect &h);
  void pace_graph(const SDL_FRect &g, bool live);
  // A small word at the right end of the title band, on the title's foot.
  void band_right(const SDL_FRect &box, std::string_view s, bool full, SDL_FColor c);
  // The largest whole-number scale up to `k` at which `s` is no wider than `room`.
  int fit_k(std::string_view s, int face, int k, float room) const;
  // "--" in the numerals' place while no credit is in play.
  void waiting(const SDL_FRect &box, float top, int k);
  // The game's lettering at whole-number scale `k` (1080p; scaled with the screen), its cell's top at `top`; the
  // shipped face where the game's cannot set it. Returns the x after it.
  float type(std::string_view s, float x, float top, int face, int k, SDL_FColor c);
  float type_w(std::string_view s, int face, int k) const;
  float type_h(int face, int k) const;
  void header(const SDL_FRect &box, std::string_view title, float h);
  // The face that sets `face`: a game without the gold numerals (Pink Sweets) has its large letters stand in, in gold.
  int face_for(int face) const;

  SDL_Renderer *r_ = nullptr;
  Text *text_ = nullptr;
  ArtTextures *art_ = nullptr;
  float u_ = 1;
  const GadgetMemory *mem_ = nullptr;
  SpeedMeter speed_;
  uint32_t counter_ = 0;
  std::array<uint8_t, 3> ports_{0xff, 0xff, 0xff};
  bool two_ = false;
  PlayReading play_;
  PlayReading before_;  // the frame before's, kept with play_ so their lists keep their room (after_frame)
  RankHistory history_;
  BossWatch boss_;
  SDL_FRect boss_bar_{}, rank_gauge_{};
  ScorePace pace_;
  bool was_in_play_ = false;
  bool marks_ = false;
  GadgetPlan last_, dash_last_;
  bool away_ = false;
};

}  // namespace rg
