// Replays (docs/spec/app.md, "Player features"): every credit is recorded as the board's inputs from power-on, in
// the scenario format's [[input]] events (frame, button, hold), with the clock and the EEPROM the board started
// from. Played back on a fresh board from the same ROM set, they reproduce the run exactly: the file also keeps the
// work RAM's and the picture's CRC-32 at its last frame, which the playback compares with its own.
//
//   {data}/<game id>/replays/<game id>-YYYYMMDD-HHMMSS.toml   the replay
//   {data}/<game id>/replays/<game id>-YYYYMMDD-HHMMSS.png    the picture it ended on, 240 x 320
//   {data}/<game id>/replays/<game id>-YYYYMMDD-HHMMSS.ghost  its ghost's track, once one is made (ghost.h)
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "data_dir.h"
#include "machine.h"

namespace rg {

constexpr int kButtons = static_cast<int>(ibara::Button::count);

// A press: `button` held for frames `frame` to `frame + hold - 1` (the frame the machine counts as it runs it).
// `hold` 0 is a press not yet let go (in the recording a save state keeps).
struct ReplayInput {
  uint64_t frame = 0;
  ibara::Button button = ibara::Button::coin1;
  uint64_t hold = 0;
};

// A write to work RAM a practice credit made (practice.h): `bytes` written at `address` before frame `frame` runs, as
// Machine::poke_work_ram writes them. A replay that has them plays them back at the same frames.
struct ReplayPoke {
  uint64_t frame = 0;
  uint32_t address = 0;
  std::vector<uint8_t> bytes;
};

struct Replay {
  std::string game;           // the game's id
  ibara::RtcTime clock;       // the clock chip's time at power-on
  Eeprom eeprom{};            // the EEPROM at power-on
  uint64_t frames = 0;        // frames recorded
  bool casual = false;        // states loaded, slow motion or frame advance in this credit
  // A practice credit's (practice.h): what it began as ("stage 3", "boss 2", "take over at 41250 of ..."), empty for
  // any other credit. A practice credit is casual from its first frame and earns nothing.
  std::string practice;
  std::vector<ReplayPoke> pokes;  // in frame order
  bool credit = false;        // a coin, a Start or the service button was pressed: a credit, worth keeping
  // How the board counted the CPU's time (Machine::CpuTiming): played back with the same. A file without the line was
  // made before the setting existed, under MAME's interpreter timing.
  ibara::Machine::CpuTiming cpu_timing = ibara::Machine::CpuTiming::interpreter;
  std::vector<ReplayInput> inputs;  // presses let go, in the order they were let go
  std::array<uint64_t, kButtons> down_at{};  // the frame a button still held went down, 0 when up
  // What the run ended as (a finished replay's).
  std::string recorded;       // local time, "YYYY-MM-DDTHH:MM:SS"
  std::string stage;          // the stage's name the game showed, or empty
  long long score = -1;       // player 1's score, or -1
  uint32_t end_ram = 0, end_picture = 0;  // Machine::ram_crc and picture_crc after the last frame

  // A recording starts at power-on, before the first frame.
  void begin(const std::string &game_id, const ibara::RtcTime &power_on, const Eeprom &e);
  // The buttons the machine holds for the frame it runs next.
  void note(const ibara::Machine &m);
  // Every press sorted by frame (then button); those still held are let go after the last frame.
  std::vector<ReplayInput> events() const;
  double seconds() const;
};

// The credit earns what a plain credit earns (achievements, a place on the leaderboards, the best pace): not casual, and
// not begun by practice.
inline bool earns(const Replay &r) { return !r.casual && r.practice.empty(); }

// The file's text. `open` keeps presses still held as `hold = 0` (a save state's recording); otherwise they are let
// go after the last frame.
std::string replay_text(const Replay &r, bool open);
// Reads it back; `head_only` stops at the first input (for the list). Returns an error text, or an empty string.
std::string parse_replay(const std::string &text, Replay &out, bool head_only = false);

// Plays a replay's inputs back: before each frame the machine runs, the buttons as they were recorded, and a practice
// credit's writes to work RAM.
class ReplayPlayer {
 public:
  explicit ReplayPlayer(const Replay &r);
  void apply(ibara::Machine &m);
  // Where a board at `frame` (Machine::frame()) is: the presses up to that frame done, as a state of that frame holds
  // them (replay_seek.h). Earlier or later than where it was.
  void seek(uint64_t frame);
  uint64_t frames() const { return frames_; }

 private:
  struct Edge {
    uint64_t frame;
    ibara::Button button;
    bool down;
  };
  std::vector<Edge> edges_;
  size_t next_ = 0;
  std::vector<ReplayPoke> pokes_;
  size_t next_poke_ = 0;
  uint64_t frames_ = 0;
};

// Writes `p` into the machine's work RAM.
void apply_poke(ibara::Machine &m, const ReplayPoke &p);

// A replay in the folder.
struct ReplayEntry {
  std::filesystem::path file;
  Replay head;  // without its inputs
  std::string problem;  // why it cannot be read, or empty
};

std::filesystem::path replays_dir(const std::filesystem::path &data_dir, const std::string &game_id);
// Newest first.
std::vector<ReplayEntry> list_replays(const std::filesystem::path &dir);
// Writes the replay and its picture (`upright`: 240 x 320, 0x--RRGGBB). Returns an error text, or an empty string;
// `written` is the replay's file.
std::string save_replay(const std::filesystem::path &dir, const Replay &r, const std::vector<uint32_t> &upright,
                        std::filesystem::path &written);
std::string load_replay(const std::filesystem::path &file, Replay &out);
// The replay's picture, 240 x 320, if there is one.
bool load_replay_picture(const std::filesystem::path &replay_file, std::vector<uint32_t> &upright);
// The replay, its picture and its moments (replay_seek.h).
void delete_replay(const std::filesystem::path &replay_file);

// The local time now, "YYYY-MM-DDTHH:MM:SS".
std::string local_time_now();
// That time as the menus show it: "19 Dec 2026  14:32" in English, "2026年12月19日 14:32" in Japanese.
std::string shown_time(const std::string &iso);
// Its date alone ("19 Dec 2026", "2026年12月19日") and its time of day alone ("14:32").
std::string shown_date(const std::string &iso);
std::string shown_clock(const std::string &iso);
// A length of play: "4:07", or "1:04:07".
std::string shown_length(double seconds);
// A score with thousands set apart: "1,234,560".
std::string shown_score(long long score);

}  // namespace rg
