// The museum's facts for its page (ui_museum.cpp), from the program (app_museum.cpp): the game's own pictures as
// textures and its sounds, as the museum's engine made them (museum.h), and what the player plays now.
#pragma once
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rg {

struct MuseumView {
  bool has = false;         // the game has a museum (a recipe)
  bool making = false;      // the first visit: the catalogue is being made on this PC
  float progress = 0;       // 0..1, how far
  bool sounds_ready = false, pictures_ready = false;
  bool failed = false;      // nothing could be made
  bool partly = false;      // made, but without some of its pictures
  struct Picture {
    std::string title;       // as the engine gives it
    int kind = 0;            // PictureKind (museum.h): character, boss, enemy, ship, background
    int w = 0, h = 0;        // upright pixels
    int ticks = 0;           // board frames each frame shows (0: a still)
    std::vector<SDL_Texture *> frames;
  };
  std::vector<Picture> pictures;
  struct Sound {
    std::string title;       // as the engine gives it
    int kind = 0;            // SoundKind (museum.h): music, effect, voice
    int phrase = 0;
    uint32_t samples = 0;    // at kRate
    bool loops = false;      // the game lets it run on
  };
  std::vector<Sound> sounds;
  static constexpr uint32_t kRate = 16000;
  // Samples of the playing sound kept queued for the device, topped up once a loop (app_museum.cpp): 0.3 s. A loop
  // longer than that lets the device run dry.
  static constexpr uint32_t kAhead = 4800;
  int playing = -1;         // the sound playing (an index into sounds), or -1
  uint64_t played = 0;      // samples of it heard so far (its loops counted on)
  bool loop = true;         // the player's choice: over and over, or once
  // The level of what is heard, newest last, 0..1 (a bar each 1/60 s).
  std::array<float, 40> levels{};
  // The page's targets for the mouse (Ui hits' kinds): a room's tab, a picture of the strip, a sound's row, the master
  // volume's track, loop (0) or once (1), the stage (Confirm), the making panel's Listen.
  static constexpr int kHitShelf = 19, kHitTab = 1, kHitThumb = 11, kHitRow = 12, kHitVolume = 13, kHitMode = 14, kHitStage = 15,
                       kHitListen = 16;
};

}  // namespace rg
