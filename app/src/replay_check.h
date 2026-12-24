// The check the replay board's scores rest on (docs/notes/findings.md, "The replay check"):
//
//   RoseGarden --game ZIP --check-replay FILE
//
// plays the replay on a board of its own with no window, no sound, no settings and no data folder, as fast as the
// machine runs, and prints one line of JSON on stdout:
//
//   {"result":"ok","score":N,"stage":N,"continues":N,"frames":N,"ranked":BOOL,"fingerprint":"<sha-256 hex>"}
//   {"result":"differs"}       the run does not end as the file says (its memory's or picture's checksum, or score)
//   {"result":"not_a_replay"}  the file is not a replay this program plays safely (the board's strict reading)
//
// Exit code 0 when it could judge; 2 when it could not (the ROM set is missing, damaged or another game's), with why on
// stderr and nothing on stdout. FILE is a replay file as the program writes it, or as the board carries one (zlib in
// base64).
//
// score: player 1's score as the game shows it after the last frame (what the program writes in the file). stage: the
// highest stage the credit that score belongs to reached (the last credit begun in the replay), 0 when no credit was
// played. continues: the continues taken in that credit. ranked: not Casual, not practice, no pokes, player 1 alone
// (player 1 played, player 2 never did), the game's factory settings in the EEPROM it began from (factory_settings),
// and Test never pressed in the run (Test Mode changes the settings inside it: the Operator menu presses Test into a
// recording). fingerprint: a SHA-256 over the game, the presses and the end (replay_fingerprint).
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "data_dir.h"
#include "replay.h"
#include "roms.h"

namespace rg {

struct ReplayVerdict {
  enum class Result { kOk, kDiffers, kNotAReplay, kCannotJudge };
  Result result = Result::kNotAReplay;
  std::string why;  // for stderr: what differs, why it is not a replay, why it could not judge
  long long score = -1;
  int stage = 0, continues = 0;
  uint64_t frames = 0;
  bool ranked = false;
  std::string fingerprint;
  // What the check saw beside (for the self-test and the log).
  bool factory = false, p1_played = false, p2_played = false, test_pressed = false;
  uint32_t end_ram = 0, end_picture = 0;
};

// The one line of JSON the check prints (no newline).
std::string verdict_json(const ReplayVerdict &v);

// Whether the EEPROM a run began from holds the game's factory settings: a fresh chip (every word 0xFFFF, which the
// game fills with its defaults), or the words where the game keeps its operator settings (Test Mode's DIP SWITCH
// SETTING and the like) as the game itself writes them on a fresh chip (findings.md, "Each game's settings in the
// EEPROM"). A game whose settings are not known is never factory.
bool factory_settings(std::string_view game, const Eeprom &e);
// The words a game keeps its settings in, and their factory values (for the self-test): false for a game not known.
bool settings_words(std::string_view game, size_t &first, size_t &count, const uint16_t *&factory);

// The fingerprint: SHA-256 over a canonical form of the run (the game, the power-on clock and EEPROM, the CPU timing,
// every press and write to memory in order, the length, and the end: checksums and score). The same however the file
// is spelled (comments, the order of its lines, quoting, case of hex, spaces); nothing that does not change the run
// (its time, stage name, Casual mark, practice note) counts.
std::string replay_fingerprint(const Replay &r);

// The file's replay read as the check reads it: the text, or the board's packed form of it, through the strict
// reading. Returns why not, or "".
std::string read_checked_replay(const std::filesystem::path &file, Replay &out);

// Plays `r` (read strictly) on a board from `roms` and judges it.
ReplayVerdict judge_replay(const Replay &r, const ibara::Roms &roms);

// The whole check: the file read, the set read for the replay's game, the replay judged.
ReplayVerdict check_replay(const std::filesystem::path &set, const std::filesystem::path &file);

// main()'s part: when the command line asks for the check (--check-replay), runs it and returns the exit code; else
// returns -1 and does nothing.
int check_replay_main(int argc, char **argv);

}  // namespace rg
