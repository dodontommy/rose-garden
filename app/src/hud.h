// What the game's on-screen text says: the stage name, CREDIT, the players' scores and TOP. The game keeps each text
// it shows in work RAM, one character per 32-bit word in the word's low byte (docs/notes/findings.md, "The game's
// on-screen text in work RAM"). Read only; nothing here touches the machine.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rg {

struct HudText {
  bool found = false;
  std::string around;   // the characters near what was found, for a note
  std::string stage;    // the stage's name as the game shows it, or empty
  long long score1 = -1, top = -1;
  int credit = -1;
};

// Finds the texts around the stage name `stage` (the self-test knows the stage it plays).
HudText read_hud(const std::vector<uint8_t> &ram, std::string_view stage);

// Finds the play screen's texts without knowing the stage: the `1P` score with `TOP` after it, and the name of
// capitals that comes before `CREDIT` among the same texts (Ibara's); or Black Label's score line before its
// `PLAYER-1` and `HIGH-` labels (no stage name).
HudText find_hud(const std::vector<uint8_t> &ram);

}  // namespace rg
