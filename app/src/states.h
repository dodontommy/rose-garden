// Save states (docs/spec/app.md, "Player features"): ten slots per game, each a file holding the moment's picture,
// when it was saved, the stage and score the game showed, the credit's recording so far (replay.h), and the whole
// machine (ibara::Machine::save_state), compressed.
//
//   {data}/<game id>/states/slot-01.state ... slot-10.state
//
// A loaded state continues exactly: the machine is the one that was saved, and the credit's recording goes on from
// where it was, so the replay of a credit that loaded states still plays from power-on (marked casual).
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rg {

constexpr int kStateSlots = 10;

// What a slot's file says about it, read without the machine.
struct StateHead {
  bool used = false;
  std::string game;
  std::string saved;          // local time, "YYYY-MM-DDTHH:MM:SS"
  std::string stage;          // the stage's name the game showed, or empty
  long long score = -1;       // player 1's score, or -1
  uint64_t frame = 0;         // the machine's frame
  bool casual = false;        // the credit was casual before it was saved
  std::string gadgets;        // where the stage and the boss began, for the gadgets (Gadgets::mark), or empty
  std::vector<uint32_t> picture;  // the board's picture, upright 240 x 320, 0x--RRGGBB
  std::string problem;        // the file is there but cannot be read
};

std::filesystem::path state_file(const std::filesystem::path &data_dir, const std::string &game_id, int slot);

StateHead read_state_head(const std::filesystem::path &file);
// Writes the slot's file (through a temporary file). Returns an error text, or an empty string.
std::string write_state(const std::filesystem::path &file, const StateHead &head, const std::string &recording,
                        const std::vector<uint8_t> &machine);
// Reads all of it. Returns an error text, or an empty string.
std::string read_state(const std::filesystem::path &file, StateHead &head, std::string &recording,
                       std::vector<uint8_t> &machine);
void delete_state(const std::filesystem::path &file);

}  // namespace rg
