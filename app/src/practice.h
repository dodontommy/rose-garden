// Practice (the engine; its screen comes later): a credit that takes over a replay at any frame, or begins at the start
// of a stage or at the frame before a stage's boss comes, with what the player chose set in the game's memory. Nothing
// here draws.
//
// Every credit begun here is Casual from its first frame and earns nothing: its recording (replay.h) says what it began
// as (`practice`), is marked casual, and keeps the writes to work RAM that made it (`pokes`), so it plays back exactly
// from power-on like any other replay. `earns` (replay.h) is false for it, which the achievements, the leaderboards and
// the best pace go by, and the program does not keep the board's EEPROM after it (its score table).
//
// How each game is brought to a stage (docs/notes/findings.md, "Practice"): the three games keep a credit's scenes in a
// list of their own, a script of "next scene" commands (0xFF02 and the scene's id) that the game reads one at a time;
// where it is in that list waits in a saved place while a scene runs, and the stage counter goes up by one as each is
// entered. A start at stage N moves that place on by N - 1 entries and the counter with it, before the game reads the
// entry for its first stage, and the game's own code then enters stage N as it enters any stage after a clear: the
// scene's own script, enemies, ground and name. Only then are the chosen values given.
//
// The options (and Pink Sweets' shot power) are not values the game holds in one place: taking an option item makes an
// option of the game's own, a thing with its place, picture and shot. So practice puts option items (power items) on
// the ship, written as the game's own item spawn writes one, and lets kItemFrames run: the game's own pickup takes them
// and makes the options. The other values are written after those frames (a pickup moves the rank).
//
// A boss start: no game has a way of its own to the boss (it is a time in the stage's script, not an entry of the list),
// so the stage is run on in memory, nothing pressed, the ship kept from harm by the game's own time without harm (the
// one it gives a ship coming back), to the frame the boss comes; the board is then taken back to kItemFrames before the
// frame before it, the items put and the values written, and the ship given the short time without harm a ship coming back has
// (kBossGrace), counted down by the game: the shots it stood in while kept from harm pass. The board there is kept in
// memory (PracticeKeep) for the next try.
#pragma once
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "boss_watch.h"
#include "data_dir.h"
#include "machine.h"
#include "replay.h"

namespace rg {

// What a practice start may set, each a value the game holds in work RAM (findings.md, "Practice", says which memory
// each is and how it was verified). A game that has no such value, or where it was not found, has none: the screen
// does not offer it.
enum class PracticeValue { kLives, kBombs, kPieces, kPower, kMedal, kShield, kOptions, kOptionType, kRank, kCount };
const char *practice_value_name(PracticeValue v);  // "lives", "bombs"...

// The time without harm a boss start ends with, in frames (the game counts it down; a ship coming back has 240).
constexpr int kBossGrace = 120;
// The frames an item put on the ship takes to be picked up: the game moves a new item once before its pickup sees it
// (in all three games, the second frame); every start lets these run, items or none, before the values are written.
// At a stage's very start the pickup may not have begun yet (Pink Sweets with characters 1 and 2): a stage start runs
// on until the game has taken them, kItemFramesMost at the most.
constexpr int kItemFrames = 2, kItemFramesMost = 60;

// How a game's item spawn writes an item (findings.md, "Practice"): Ibara's, Black Label's (the same fields, another
// fall) and Pink Sweets' (other offsets, a table of kinds 32 bytes a kind).
enum class ItemForm { kIbara, kBlack, kPink };

// Where a game keeps what practice reads and writes. Work RAM, big-endian; an address 0 is one the game has not.
struct PracticeGame {
  const char *game;  // GameDesc::id
  int stages;
  // The scene list (findings.md): the stage counter (a byte), the script place (a long), the saved places (longs)
  // and how many are saved (a byte), and the scene's id (a byte).
  uint32_t counter, script, places, depth, scene;
  // How the first stage's entry is reached: false, while the ship select runs, its place saved (the counter 1, one place
  // saved: Ibara, Black Label); true, in the frame the game reads it from the script place itself (the counter 0xFF:
  // Pink Sweets).
  bool read_in_place;
  int counter_first;  // the counter in the first stage: 2, or 0 (Pink Sweets)
  // The ship: the game's own select, moved on by `ship_presses` of the stick to the right from where it starts; which
  // was chosen is the byte at `ship` in player 1's block, `ship_step` apart (0: the game has no choice for one player).
  int ships;
  uint32_t ship, ship_step;
  uint64_t ship_press_at, ship_press_every;  // frames after the coin, and between presses
  // The ship's custom type, a second select after the ship's (Black Label: types A to D, the stick down once a type
  // before the press that takes it); held in the ship's byte, ship * ship_step + custom. 0: the game has none.
  int customs;
  uint64_t custom_press_at, custom_press_every;
  // Items put on the ship for the game's own pickup (the options; Pink Sweets' shot power): the item array, how many of
  // its slots hold items (Pink Sweets: the words at item_first and item_end hold the first and the end), the game's
  // table of each kind's sprite, and the ship's place in the player's block (two longs, as an item's).
  ItemForm item_form;
  uint32_t item_pool, item_size, item_slots, item_first, item_end, item_kinds, ship_place;
  // The options: the byte that counts those taken (an address), the most the game makes, and their type: one the
  // player chooses for all (`option_types` of them, held a byte each from `option_type_at` in the player's block as
  // type * 2: Ibara), or the game's own order (Black Label: its drops give the first type in `option_order`, 7 longs,
  // not yet held, a long each from `option_held`; Pink Sweets has one type).
  uint32_t options;
  int most_options, option_types;
  uint32_t option_type_at, option_order, option_held;
  bool power_items;  // the shot power is raised by power items (Pink Sweets: kind 0), not written
  // The values: player 1's block and offsets in it, or addresses of their own; the most each may be.
  uint32_t player;
  uint32_t lives, bombs, pieces, power, power_count, shield;  // offsets
  uint32_t medal, rank, rank_ceiling;                          // addresses
  int most_lives, most_bombs, most_pieces, most_power, most_medal, most_shield;
  // The ship kept from harm while a stage is run on to its boss: the byte at `guard` in the player's block is the
  // game's own time without harm, which it sets to about 240 as a ship comes back and counts down to 0, while the
  // state (+0, a byte) is `state_on`.
  uint32_t guard;
  uint8_t state_on;
  // The stock on the game's display is drawn again only when bit `redraw_bit` of the byte at `redraw` in the player's
  // block is set (Pink Sweets; 0: the game draws it every frame).
  uint32_t redraw;
  uint8_t redraw_bit;
  bool has(PracticeValue v) const;
  int most(PracticeValue v) const;  // the rank: its raw value's most (0xFFFFFF)
};
const PracticeGame *practice_game(std::string_view game_id);

// What the player chose. Values left empty stay as the game set them.
struct PracticeSetup {
  int stage = 1;      // 1 to the game's stages
  bool boss = false;  // at the frame before the stage's boss comes
  int ship = 0;       // 0 to ships - 1
  int custom = 0;     // 0 to customs - 1 (Black Label: type A to D)
  std::optional<int> lives, bombs, pieces, power, medal, shield;
  std::optional<int> options, option_type;  // options taken (0 to most_options); their type (Ibara: 0 to 6)
  std::optional<uint32_t> rank;  // raw, as the game holds it: lower is harder
  std::optional<int> value(PracticeValue v) const;
};

// How a practice board is powered on: the player's set, clock, EEPROM and CPU timing, and its CPU engine.
struct PracticeBoard {
  ibara::Roms roms;
  ibara::RtcTime clock{2026, 12, 18, 6, 12, 0, 0};
  std::optional<Eeprom> eeprom;  // empty: as the board powers on (factory-fresh)
  ibara::Machine::CpuTiming timing = ibara::Machine::CpuTiming::cache;
  std::function<void(ibara::Machine &)> engine;  // gives a new board its CPU engine (empty: the interpreter)
};

// A practice credit ready to be played: its board at the frame the player takes over, and its recording from power-on
// to there. again() puts both back as they were at that frame, at once (the state kept in memory, loaded with
// Machine::load_own_state: 20 to 80 ms on the Mac, findings.md).
class PracticeCredit {
 public:
  std::unique_ptr<ibara::Machine> machine;
  Replay recording;
  std::string game;
  uint64_t start_frame = 0;  // the board's frame the player takes over after
  double made_seconds = 0;   // how long it took to make
  bool from_keep = false;    // a boss start's board taken from the kept state, not played again

  // Back to the start: the board and the recording as they were. Returns an error text, or an empty string.
  std::string again();
  // The state kept for again(), and its recording.
  void keep_start();
  const std::vector<uint8_t> &start_state() const { return start_state_; }
  const Replay &start_recording() const { return start_recording_; }

 private:
  std::vector<uint8_t> start_state_;
  Replay start_recording_;
};

// What a stage start saw on the way, for the self-test and the log.
struct PracticeReport {
  std::vector<int> scenes;    // the scene ids the game's list names for its stages, the first stage first
  uint64_t select_frame = 0;  // the frame the place was moved on (0: stage 1, nothing moved)
  uint64_t stage_frame = 0;   // the stage's first frame: the counter at the stage's value
  uint64_t boss_frame = 0;    // the frame the boss came (a boss start; the player takes over the frame before)
  uint64_t items_frame = 0;   // the frame before which the items were put on the ship
  uint64_t values_frame = 0;  // the frame before which the values were written
  int items = 0;              // items put on the ship
  int item_frames = 0;        // frames run for the game to take them
  int ship_chosen = -1;       // as the game holds it, read after the stage began (-1: the game has no choice)
  int custom_chosen = -1;     // the same, the custom type (-1: none)
  int hits = 0;               // times the ship was hit while the stage was run on to its boss (it should be kept from it)
  int lives_kept = 0;         // lives given back after such a hit
  int guards = 0;             // times its time without harm was set again on the way
  double boss_seconds = 0;    // how long running the stage on to its boss took
};

// The boss a start is brought to has come: a core worth 100,000 or more (a stage's boss; the mid-bosses' are worth
// 50,000: findings.md, "Bosses"), seen by `w` since the stage began.
bool boss_here(const BossWatch &w);

// The boss starts made so far, kept in memory for the next try (a stage run on to its boss takes seconds).
class PracticeKeep {
 public:
  struct Kept {
    std::vector<uint8_t> state;
    Replay recording;
    PracticeReport report;
  };
  const Kept *find(const std::string &key) const;
  void put(const std::string &key, Kept k);
  void clear() { kept_.clear(); }

 private:
  std::map<std::string, Kept> kept_;
};

// Takes over `r` after its frame `frame` (1 to its frames): a board powered on as the replay's was, played to there
// with its inputs and writes. Returns an error text, or an empty string with `out` filled.
std::string practice_take_over(const PracticeBoard &board, const Replay &r, uint64_t frame, PracticeCredit &out,
                               const std::string &what);

// A new credit begun at the start of `setup.stage`, or at the frame before its boss comes. `keep`: where boss starts
// are kept for the next try (may be null). Returns an error text, or an empty string with `out` (and `report`) filled.
std::string practice_start(const PracticeBoard &board, const std::string &game_id, const PracticeSetup &setup,
                           PracticeCredit &out, PracticeReport *report = nullptr, PracticeKeep *keep = nullptr);

// Writes the chosen values into `m`'s work RAM, as pokes recorded in `rec` for the next frame. Returns what was set.
// The options and power items are not among them: practice_put_items.
std::string practice_set_values(ibara::Machine &m, Replay &rec, const PracticeGame &g, const PracticeSetup &setup);

// Puts on the ship the option items (and power items) that bring it to what `setup` chose, as pokes recorded in `rec`
// for the next frame; the game's own pickup takes them as that frame runs. `put`: how many. Returns an error text.
std::string practice_put_items(ibara::Machine &m, Replay &rec, const PracticeGame &g, const PracticeSetup &setup,
                               int *put = nullptr);

// Reads the values practice sets, as the game holds them now.
struct PracticeValues {
  int lives = -1, bombs = -1, pieces = -1, power = -1, medal = -1, shield = -1, options = -1, option_type = -1;
  uint32_t rank = 0;
  int ship = -1, custom = -1;
  int stage_counter = 0, scene = 0;
  int get(PracticeValue v) const;
};
PracticeValues practice_read(const ibara::Machine &m, const PracticeGame &g);

// --- The rank to offer -------------------------------------------------------------------------------------------

// The rank at one stage's start or boss's coming in one credit (the moments the rank is read at).
struct RankMoment {
  int stage = 0;  // 1 to the game's stages
  bool boss = false;
  uint32_t rank = 0;  // raw
};
// Plays `r` on a board of its own and reads the rank at each stage's start and each boss's coming. A practice replay
// gives none (its ranks were chosen, not played). `stop`: asked now and then; true ends the playback.
std::vector<RankMoment> replay_rank_moments(const PracticeBoard &board, const Replay &r,
                                            const std::function<bool()> &stop = {});

// What to offer at one stage's start or boss: the lowest, usual (the median) and highest rank the player had there,
// raw (lowest = the easiest, the highest raw value). `from_replays` false: no replay reached it, and these are the
// table's, a plain credit's in a scripted run.
struct RankOffer {
  bool known = false;
  bool from_replays = false;
  int replays = 0;
  uint32_t lowest = 0, usual = 0, highest = 0;
};
RankOffer rank_offer(const std::vector<RankMoment> &moments, const std::string &game_id, int stage, bool boss);
// The fixed table: the rank a plain credit has there in a scripted run (findings.md, "Practice").
std::optional<uint32_t> rank_table(const std::string &game_id, int stage, bool boss);

// The player's moments, kept in `{data}/<game id>/practice-ranks.txt`, a line for each replay read: its file name,
// then `stage:s|b:RANK` for each moment (a replay with none is kept with none, so it is not read again).
class RankFile {
 public:
  static std::filesystem::path path(const std::filesystem::path &data, const std::string &game_id);
  // Reads the file; problems are returned (a damaged file is read as far as it goes).
  std::string load(const std::filesystem::path &file);
  std::string save(const std::filesystem::path &file) const;
  bool has(const std::string &replay_name) const { return by_replay_.count(replay_name) != 0; }
  void put(const std::string &replay_name, std::vector<RankMoment> m) { by_replay_[replay_name] = std::move(m); }
  // Only the replays still in the folder count.
  void keep_only(const std::vector<std::string> &names);
  std::vector<RankMoment> all() const;
  size_t replays() const { return by_replay_.size(); }

 private:
  std::map<std::string, std::vector<RankMoment>> by_replay_;
};
// Reads every replay of `game_id` in the data folder not yet in the file, and writes the file. Returns an error text.
std::string update_rank_file(const std::filesystem::path &data, const std::string &game_id, const PracticeBoard &board,
                             RankFile &file, const std::function<bool()> &stop = {});

}  // namespace rg
