// The museum's tables, a recipe a game (museum.h): places and sizes only. How each was found: docs/notes/findings.md,
// "The museum".
//
// The pictures come from one run of each game: a credit with the museum's own presses (MuseumPresses, seed 1), its
// ship or character chosen with the first button. Each picture names the frame of that run, the parts of video RAM its
// draws come from (where the game uploaded that art for that stage; it is the same every run, the run being the same)
// and, where several things are drawn from them, a point of the upright screen near the one wanted. They were found by
// listing the draw list at frames of the run and the groups of touching draws by the part of video RAM they come from,
// then looking at each group's picture (findings.md).
#include <cstring>

#include "museum.h"

namespace rg {
namespace {

// Long enough for the first stage's boss and the start of the second: the credit runs through stage 1's boss into
// stage 2 at frame 11973 (Ibara), 10848 (Black Label) and 11932 (Pink Sweets). No later: a run plays the stages in real
// time (no way of starting a later stage was found, findings.md), and the third would be some 40,000 frames on.
constexpr MuseumRun kIbaraCredit[] = {{"credit", 1, 14600}};
constexpr MuseumRun kBlkCredit[] = {{"credit", 1, 13600}};
constexpr MuseumRun kPinkCredit[] = {{"credit", 1, 12600}};

// ---- Ibara ----

// Each stage's music and the bosses', as heard in a credit of random play with continues played through all six
// stages (the stage counter at 0x0C392B08 beside each key-on of channel 0).
constexpr MusicUse kIbaraMusic[] = {
    {15, "Stage 1", 1, 0},  {16, "Stage 1", 2, 1},  {19, "Stage 2", 1, 0},  {20, "Stage 2", 2, 1},
    {21, "Stage 3", 1, 0},  {22, "Stage 3", 2, 1},  {17, "Stage 4", 1, 0},  {18, "Stage 4", 2, 1},
    {23, "Stage 5", 1, 0},  {24, "Stage 5", 2, 1},  {25, "Stage 6", 1, 0},  {26, "Stage 6", 2, 1},
    {9, "Boss", 1, 0},      {10, "Boss", 2, 1},     {7, "Stage 6 boss", 1, 0}, {8, "Stage 6 boss", 2, 1},
    {33, "Last boss", 0, 1}, {2, "After the last boss", 0, 0}, {6, "Game over", 0, 0},
    {4, "Score table", 1, 0}, {5, "Score table", 2, -1},
};

// Its body and guns, its two wings and the wings' tips.
constexpr VramRect kIbaraBoss1[] = {
    {2560, 2048, 5632, 2304}, {3328, 2304, 3456, 2432}, {2560, 2560, 2688, 2688}, {6400, 2048, 6656, 2304}};
constexpr VramRect kIbaraShip[] = {{1792, 0, 2048, 256}};
constexpr VramRect kIbaraPilot[] = {{3840, 1792, 4096, 2048}};
// The sea (drawn line by line, all but opaquely) and the harbour's tiles.
constexpr VramRect kIbaraGround[] = {{768, 0, 1536, 512}, {0, 2304, 1536, 3072}};
constexpr VramRect kIbaraPropeller[] = {{7680, 2048, 7936, 2304}};
constexpr VramRect kIbaraGold[] = {{7936, 2048, 8192, 2304}};
constexpr VramRect kIbaraTurret[] = {{1792, 512, 2048, 768}};
// Its body and its turret.
constexpr VramRect kIbaraTank[] = {{5120, 1024, 5632, 1280}};
// Stage 2: the canyon's tiles; the great tank's hull, tracks and guns.
constexpr VramRect kIbaraGround2[] = {{512, 2048, 1536, 2304}, {0, 2304, 256, 3072}};
constexpr VramRect kIbaraTank2[] = {{1792, 1280, 3584, 1536}};

constexpr MuseumPictureSpec kIbaraPictures[] = {
    {.id = "boss-1", .kind = PictureKind::kBoss, .title = "The stage 1 boss",
     .how = "The enemy slot scoring 100,000 (kind 5, findings.md \"Bosses\") is in the fight from frame 6870; its "
            "body, guns and wings are drawn from these parts of video RAM.",
     .run = 0, .frame = 7300, .from = kIbaraBoss1},
    {.id = "ship", .kind = PictureKind::kShip, .title = "Player 1's ship",
     .how = "The ship chosen at the select, in play: the one thing drawn from this part of video RAM.",
     .run = 0, .frame = 4000, .from = kIbaraShip},
    {.id = "pilot", .kind = PictureKind::kCharacter, .title = "The pilot at the ship select",
     .how = "The ship select's portrait, drawn from this part of video RAM.", .run = 0, .frame = 1690,
     .from = kIbaraPilot},
    {.id = "ground-1", .kind = PictureKind::kBackground, .title = "Stage 1's ground",
     .how = "The screen as the sea and the harbour's tiles cover it, without the things on it.", .run = 0,
     .frame = 4000, .from = kIbaraGround, .whole_screen = true},
    {.id = "blade", .kind = PictureKind::kEnemy, .title = "A spinning blade",
     .how = "Three fly in at the top of stage 1; this one, turning.", .run = 0, .frame = 4000,
     .from = kIbaraPropeller, .frames = 4, .step = 2, .near_x = 109, .near_y = 31},
    {.id = "gold-pod", .kind = PictureKind::kEnemy, .title = "A gold pod",
     .how = "Two fly in beside the spinning blades; this one.", .run = 0, .frame = 4000, .from = kIbaraGold,
     .near_x = 229, .near_y = 53},
    {.id = "turret", .kind = PictureKind::kEnemy, .title = "A harbour turret",
     .how = "Three stand on the harbour; this one.", .run = 0, .frame = 4000, .from = kIbaraTurret, .near_x = 71,
     .near_y = 158},
    {.id = "tank", .kind = PictureKind::kEnemy, .title = "A tank",
     .how = "Four drive in a column at the right; this one.", .run = 0, .frame = 4000, .from = kIbaraTank,
     .near_x = 183, .near_y = 82},
    {.id = "ground-2", .kind = PictureKind::kBackground, .title = "Stage 2's ground",
     .how = "The screen as the canyon's tiles cover it, without the things on it.", .run = 0, .frame = 13500,
     .from = kIbaraGround2, .whole_screen = true},
    {.id = "tank-2", .kind = PictureKind::kEnemy, .title = "A great tank",
     .how = "It rolls down the middle of stage 2 with its twin cannons; drawn in four parts.", .run = 0,
     .frame = 14500, .from = kIbaraTank2, .near_x = 137, .near_y = 90},
};

// ---- Ibara Kuro Black Label ----

constexpr MusicUse kBlkMusic[] = {
    {0, "Ship select", 0, 0}, {27, "Stage 1", 1, 0}, {28, "Stage 1", 2, 1}, {19, "Stage 2", 1, 0},
    {20, "Stage 2", 2, 1},    {21, "Stage 3", 1, 0}, {22, "Stage 3", 2, 1}, {31, "Stage 4", 1, 0},
    {32, "Stage 4", 2, 1},    {29, "Stage 5", 1, 0}, {30, "Stage 5", 2, 1}, {25, "Stage 6", 1, 0},
    {26, "Stage 6", 2, 1},    {9, "Boss", 1, 0},     {10, "Boss", 2, 1},    {7, "Stage 6 boss", 1, 0},
    {8, "Stage 6 boss", 2, 1}, {33, "Last boss", 0, 1}, {2, "After the last boss", 0, 0}, {6, "Game over", 0, 0},
    {4, "Score table", 1, 0}, {5, "Score table", 2, -1},
};

// Its body, guns and wings; the wings' pods (drawn while it comes in, before they are shot off).
constexpr VramRect kBlkBoss1[] = {{2560, 2048, 6656, 2304}, {3328, 2304, 4096, 2432}, {2560, 2560, 2688, 2688},
                                  {2816, 2304, 2944, 2432}, {2048, 2560, 2176, 2688}};
constexpr VramRect kBlkPilot[] = {{3584, 1792, 3840, 2048}};
constexpr VramRect kBlkSelectShip[] = {{4608, 1792, 4864, 2048}};
constexpr VramRect kBlkShip[] = {{1792, 0, 2048, 256}};
constexpr VramRect kBlkFortress[] = {{256, 2048, 512, 2304}};
constexpr VramRect kBlkHovercraft[] = {{768, 2048, 1024, 2304}};
constexpr VramRect kBlkPropeller[] = {{7680, 2048, 7936, 2304}};
constexpr VramRect kBlkGround[] = {{0, 2304, 1280, 3072}};
constexpr VramRect kBlkGround2[] = {{512, 2048, 1536, 2304}, {0, 2304, 256, 3072}};
constexpr VramRect kBlkTank2[] = {{2048, 1280, 3328, 1536}};

constexpr MuseumPictureSpec kBlkPictures[] = {
    {.id = "boss-1", .kind = PictureKind::kBoss, .title = "The stage 1 boss",
     .how = "The enemy slot scoring 100,000 (kind 5) is in the fight from frame 7183; its body, guns and wings are "
            "drawn from these parts of video RAM, taken where it sways wholly inside the screen.",
     .run = 0, .frame = 7220, .from = kBlkBoss1},
    {.id = "pilot", .kind = PictureKind::kCharacter, .title = "The pilot at the ship select",
     .how = "The ship select's portrait of the pilot chosen, drawn from this part of video RAM.", .run = 0,
     .frame = 1690, .from = kBlkPilot},
    {.id = "select-ship", .kind = PictureKind::kShip, .title = "The ship at the ship select",
     .how = "The ship select's picture of the ship chosen.", .run = 0, .frame = 1690, .from = kBlkSelectShip},
    {.id = "ship", .kind = PictureKind::kShip, .title = "Player 1's ship",
     .how = "The ship chosen, in play: the one thing drawn from this part of video RAM.", .run = 0, .frame = 7400,
     .from = kBlkShip},
    {.id = "ground-1", .kind = PictureKind::kBackground, .title = "Stage 1's ground",
     .how = "The screen as stage 1's tiles cover it, without the things on it.", .run = 0, .frame = 4000,
     .from = kBlkGround, .whole_screen = true},
    {.id = "fortress", .kind = PictureKind::kEnemy, .title = "A harbour fortress",
     .how = "It stands on the ground at the top of stage 1, drawn in one piece.", .run = 0, .frame = 4000,
     .from = kBlkFortress},
    {.id = "hovercraft", .kind = PictureKind::kEnemy, .title = "An armoured hovercraft",
     .how = "Two come up stage 1 side by side; the right one.", .run = 0, .frame = 4000, .from = kBlkHovercraft,
     .near_x = 148, .near_y = 51},
    {.id = "blade", .kind = PictureKind::kEnemy, .title = "A spinning blade",
     .how = "Several fly in at the top of stage 1; this one, turning.", .run = 0, .frame = 4000,
     .from = kBlkPropeller, .frames = 4, .step = 2, .near_x = 124, .near_y = 28},
    {.id = "ground-2", .kind = PictureKind::kBackground, .title = "Stage 2's ground",
     .how = "The screen as the canyon's tiles cover it, without the things on it.", .run = 0, .frame = 12500,
     .from = kBlkGround2, .whole_screen = true},
    {.id = "tank-2", .kind = PictureKind::kEnemy, .title = "A great tank",
     .how = "It rolls down the middle of stage 2 with its twin cannons; drawn in three parts.", .run = 0,
     .frame = 13500, .from = kBlkTank2, .near_x = 165, .near_y = 110},
};

// ---- Pink Sweets ----

constexpr MusicUse kPinkMusic[] = {
    {10, "Character select", 0, 0}, {0, "Stage 1", 1, 0}, {1, "Stage 1", 2, 1},  {2, "Stage 2", 1, 0},
    {3, "Stage 2", 2, 1},           {4, "Stage 3", 1, 0}, {5, "Stage 3", 2, 1},  {21, "Stage 4", 1, 0},
    {22, "Stage 4", 2, 1},          {23, "Stage 5", 1, 0}, {24, "Stage 5", 2, 1}, {18, "Stage 6", 1, 0},
    {19, "Stage 6", 2, -1},         {14, "Boss (stages 1 and 2)", 1, 0}, {15, "Boss (stages 1 and 2)", 2, 1},
    {16, "Boss (stages 3 to 5)", 1, 0}, {17, "Boss (stages 3 to 5)", 2, 1}, {20, "Stage clear", 0, 0},
    {8, "Game over", 0, 0},         {12, "Score table", 1, 0}, {13, "Score table", 2, -1},
};

constexpr VramRect kPinkFaces[] = {{0, 1280, 768, 1536}};
constexpr VramRect kPinkCutIn[] = {{5120, 768, 5376, 1024}};
constexpr VramRect kPinkPlayer[] = {{0, 3584, 256, 3840}};
constexpr VramRect kPinkRobot[] = {{1024, 1536, 1280, 1792}};
constexpr VramRect kPinkBig[] = {{7168, 1536, 7424, 1792}, {6144, 1536, 6400, 1792}};
constexpr VramRect kPinkIcon[] = {{6656, 1024, 6912, 1280}, {7168, 1024, 7424, 1280}};
constexpr VramRect kPinkGround[] = {{0, 1792, 1536, 2048}, {0, 2304, 1024, 2560}};
// The boss's body and towers, its two side pods and its crown.
constexpr VramRect kPinkBoss1[] = {{5376, 1792, 7424, 2048}, {2560, 2048, 2816, 2304}, {3840, 2048, 4096, 2304}};
// Stage 2: the sea and its rocks. The game draws the sea's tiles off the screen first, into video RAM beside it, and
// copies that to the screen line by line, each line moved a little (the waves): the picture takes those lines.
constexpr VramRect kPinkGround2[] = {{0, 1792, 512, 2560}, {864, 128, 1200, 464}};

constexpr MuseumPictureSpec kPinkPictures[] = {
    {.id = "faces", .kind = PictureKind::kCharacter, .title = "The heroines at the character select",
     .how = "The character select's two faces, drawn from this part of video RAM.", .run = 0, .frame = 1800,
     .from = kPinkFaces},
    {.id = "cut-in", .kind = PictureKind::kCharacter, .title = "The heroines' cut-in",
     .how = "The pair that cuts in over the play when the player continues.", .run = 0, .frame = 6600,
     .from = kPinkCutIn},
    {.id = "icon", .kind = PictureKind::kCharacter, .title = "A character at the select",
     .how = "The select's small figures; the one at the right.", .run = 0, .frame = 1800, .from = kPinkIcon,
     .near_x = 192, .near_y = 176},
    {.id = "player", .kind = PictureKind::kShip, .title = "Player 1 in flight",
     .how = "The character chosen, in play, its wings beating.", .run = 0, .frame = 4000, .from = kPinkPlayer,
     .frames = 4, .step = 2, .near_x = 88, .near_y = 316},
    {.id = "robot", .kind = PictureKind::kEnemy, .title = "A round robot",
     .how = "Two hover over stage 1; the left one.", .run = 0, .frame = 4000, .from = kPinkRobot, .near_x = 58,
     .near_y = 95},
    {.id = "big", .kind = PictureKind::kEnemy, .title = "A large flyer",
     .how = "It comes down from the top of stage 1 with its four guns; taken when it is wholly inside the screen.",
     .run = 0, .frame = 6780, .from = kPinkBig, .near_x = 120, .near_y = 60},
    {.id = "ground-1", .kind = PictureKind::kBackground, .title = "Stage 1's ground",
     .how = "The screen as stage 1's scenery covers it as the stage begins, without the things on it.", .run = 0,
     .frame = 2600, .from = kPinkGround, .whole_screen = true},
    {.id = "boss-1", .kind = PictureKind::kBoss, .title = "The stage 1 boss",
     .how = "The enemy slot scoring 100,000 (kind 57) is in the fight from frame 9117; its body, towers, side pods "
            "and crown are drawn from these parts of video RAM (its crown reaches above the screen; drawn whole).",
     .run = 0, .frame = 10300, .from = kPinkBoss1, .near_x = 110, .near_y = 60},
    {.id = "ground-2", .kind = PictureKind::kBackground, .title = "Stage 2's ground",
     .how = "The screen as the sea and its rocks cover it, without the things on it.", .run = 0, .frame = 12500,
     .from = kPinkGround2, .whole_screen = true},
};

// GUESS: voices from phrase 128 (Ibara, Black Label) and 96 (Pink Sweets): where the table keeps the long, pitched,
// speech-like phrases (findings.md, "The museum"); the program ROM names no list of them.
constexpr MuseumRecipe kIbara{2, kIbaraCredit, kIbaraPictures, kIbaraMusic, 128, 70, 28, 56};
constexpr MuseumRecipe kBlk{2, kBlkCredit, kBlkPictures, kBlkMusic, 128, 110, 20, 56};
constexpr MuseumRecipe kPink{2, kPinkCredit, kPinkPictures, kPinkMusic, 96, 45, 16, 35};

}  // namespace

const MuseumRecipe *museum_recipe(const GameDesc &game) {
  if (!std::strcmp(game.id, "ibara")) return &kIbara;
  if (!std::strcmp(game.id, "ibarablk")) return &kBlk;
  if (!std::strcmp(game.id, "pinkswts")) return &kPink;
  return nullptr;
}

}  // namespace rg
