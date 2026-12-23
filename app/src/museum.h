// The museum's engine: each game's own music, sounds and pictures, taken from the player's ROM set at run time. Nothing
// here draws (the screens that show them come later). How each thing was found, and how much of each game it covers:
// docs/notes/findings.md, "The museum".
//
// Nothing of it is stored in the repository or the release. The tables in museum.cpp hold places and sizes only: phrase
// numbers, frames of a run of the game, rectangles of the blitter's video RAM. The sounds are decoded by the sound chip
// itself (ibara::Ymz770, the machine's own) from the set's u23/u24; the pictures are put together from the blitter's
// video RAM as the game's own draw list puts them, in a private copy of the machine run on a worker thread at the first
// visit, and kept in {data}/<game>/cache as the menus' art is (art.h).
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "art.h"
#include "cv1k_bus.h"
#include "games.h"
#include "machine.h"
#include "roms.h"
#include "ymz770.h"

namespace rg {

// ---- Sounds ----

enum class SoundKind : uint8_t { kMusic, kEffect, kVoice };
const char *sound_kind_name(SoundKind k);  // "music", "effect", "voice"

// One phrase of the sound chip's ROM: what the chip plays when the game asks for it by number (findings.md, "The sound
// chip"). Every phrase the chip's table points at with something in it is one entry; numbers that point at the same data
// are one entry with the others in `also`.
struct MuseumSound {
  int phrase = 0;
  std::vector<int> also;
  SoundKind kind = SoundKind::kEffect;
  int volume = 0;         // the channel volume it is played at (register 0x41), the game's for its kind
  std::string title;      // "Stage 1", "Boss (opening)", "Effect 57": how the game uses it, never a title from elsewhere
  uint32_t samples = 0;   // its length at the chip's 16,000 a second, as the chip decodes it
  bool loops = false;     // the game lets it run on past its end, over and over
  int sequence = -1;      // the chip's sequence that plays it (music), or -1
  std::string how;        // how its kind, title and loop were told
  uint32_t crc = 0;       // the CRC-32 of its decoded samples
};

constexpr uint32_t kMuseumSampleRate = ibara::Ymz770::kSampleRate;

// Every phrase of `game`'s sound ROM (Roms::sound: u23 then u24, swapped as the chip reads them), music first, then
// effects, then voices, each by number. Decodes each one (a few seconds of work). Empty when the game has no table here.
std::vector<MuseumSound> museum_sounds(const GameDesc &game, const std::vector<uint8_t> &sound_rom);

// Plays one phrase on a sound chip of its own, as the game keys it on (its main volume, its channel volume, the
// middle of the stereo field, the loop bit): the chip's own samples, 16-bit at 16,000 a second, mono (what the board's
// one speaker gets). `rom` must outlive the player.
class PhrasePlayer {
 public:
  explicit PhrasePlayer(const std::vector<uint8_t> &rom);
  ~PhrasePlayer();
  PhrasePlayer(const PhrasePlayer &) = delete;
  PhrasePlayer &operator=(const PhrasePlayer &) = delete;

  // Starts `sound` from its beginning (whatever was playing stops).
  void start(const MuseumSound &sound);
  void stop();
  // True while it sounds: a phrase that loops never ends by itself.
  bool playing() const { return playing_; }
  // The next `count` samples (silence once it has ended), appended to `out`.
  void render(std::vector<int16_t> &out, uint32_t count);

 private:
  void write(uint8_t reg, uint8_t data);
  std::unique_ptr<ibara::Ymz770> chip_;
  uint64_t sample_ = 0;  // the chip's next sample
  uint64_t end_ = 0;     // where a phrase that does not loop ends
  bool playing_ = false, loops_ = false;
};

// A whole phrase, once through (a looping one once round): its samples, as PhrasePlayer plays it.
std::vector<int16_t> render_phrase(const std::vector<uint8_t> &rom, const MuseumSound &sound);

// ---- Pictures ----

enum class PictureKind : uint8_t { kCharacter, kBoss, kEnemy, kShip, kBackground };
const char *picture_kind_name(PictureKind k);  // "character", "boss", "enemy", "ship", "background"

struct MuseumPicture {
  std::string id;      // stable: the cache's and the screens' name for it
  PictureKind kind = PictureKind::kCharacter;
  std::string title;   // what it is
  std::string source;  // where it comes from: the run, the frame, the video RAM it is drawn from
  std::string how;     // how it was found
  std::vector<ArtImage> frames;  // upright, cropped to the picture; more than one: its animation, in order
  int ticks = 0;       // board frames each animation frame shows (0: a still)
  // Where frames[0]'s top-left stood on the upright 240 x 320 screen (it may stand partly off it).
  int screen_x = 0, screen_y = 0;
};

struct MuseumCatalogue {
  std::vector<MuseumSound> sounds;
  std::vector<MuseumPicture> pictures;
  bool from_cache = false;
};

// One draw of the blitter's operation list (cv1k_blitter.cpp, `draw`): a rectangle of video RAM copied onto the screen.
// `dst_x`, `dst_y` are in the board's orientation from the screen's top-left (the list's clip origin).
struct DrawOp {
  int src_x = 0, src_y = 0, w = 0, h = 0, dst_x = 0, dst_y = 0;
  bool flip_x = false, flip_y = false, transparent = false;
  bool blended = false;  // a blending draw (shadows, glows): not a copy of the picture, left out of it
  // A draw that blends but all but opaquely (source mode 0 and destination mode 4, what lies under it weighing 3/31 at
  // most): a copy of the picture, its colours times `alpha` / 0x1f as the blitter makes them.
  uint8_t alpha = 0x1f;
  uint8_t under = 0;     // of such a draw, how much of what lies under it shows through, of 0x1f (3 at most)
  bool tinted = false;   // drawn with a colour tint (a hit's flash, a fade, a darker wall)
  uint8_t tint[3] = {0x20, 0x20, 0x20};  // its red, green and blue factor, 0x20 the colour as it is
  bool screen = false;   // drawn with the screen's clip (not into the video RAM's work areas)
};

// The list the blitter ran last, as it stands in work RAM at the end of a frame (the game builds it there; the address
// is the blitter's own register). `origin_x`, `origin_y`: the screen's top-left in video RAM. Empty when it cannot be read.
struct DrawList {
  std::vector<DrawOp> ops;
  int origin_x = 0, origin_y = 0;
};
DrawList read_draw_list(const ibara::Machine &machine, ibara::Cv1kBus &bus);

// ---- The recipe (what is made, and from where) ----

// A run of a private copy of the machine from power-on: a fixed clock and a factory-fresh EEPROM, as the menus' art.
// `seed` 0: no presses (the attract sequence); else a credit: coin, start, the ship chosen, then the museum's own
// presses from that seed (fire held, moves, now and then a bomb, coins and Start for continues: MuseumPresses).
struct MuseumRun {
  const char *name;
  uint32_t seed;
  uint32_t frames;  // how far it is run at most
};

// The presses of a run with a seed: coin at 1500, Start at 1560, the first button at 1700, 1800, 1850 and 1900 (the
// ship, its type, the character), then from 1950 blocks of 55 frames, each: the first button held 50 frames, a move of 4
// to 30 frames (or none), a bomb in 6 blocks of 100, a coin every ninth block and Start every third (a continue when the
// game is over). The moves and bombs come from xorshift32 on the seed. Nothing is pressed before 1500.
class MuseumPresses {
 public:
  MuseumPresses(uint32_t seed, uint32_t frames);
  bool held(ibara::Button b, uint32_t frame) const;

 private:
  std::vector<uint32_t> blocks_;  // each block's random word
};

struct VramRect {
  int x0, y0, x1, y1;  // video RAM, the board's orientation; x1, y1 past the end
};

struct MuseumPictureSpec {
  const char *id;
  PictureKind kind;
  const char *title;
  const char *how;
  int run;                          // index into the recipe's runs
  uint32_t frame;                   // the frame of that run whose draw list it is taken from
  std::span<const VramRect> from;   // the draws whose source lies inside one of these
  int frames = 1;                   // animation: this many, `step` board frames apart
  int step = 0;
  bool whole_screen = false;        // a background: the screen's 240 x 320 as those draws cover it
  // Where several things are drawn from those places: the one nearest this point of the upright screen (its draws
  // that touch one another), followed from frame to frame of an animation. -1: all of them.
  int near_x = -1, near_y = -1;
};

// The game's music as the game uses it, found by watching it play (findings.md, "The museum").
struct MusicUse {
  int phrase;
  const char *title;
  int part;    // 0 the whole piece, 1 its opening (played once, then the next), 2 what follows it
  int loops;   // 1 seen to run on past its end, 0 seen to end, -1 not seen long enough (told by its part)
};

struct MuseumRecipe {
  uint32_t version;
  std::span<const MuseumRun> runs;
  std::span<const MuseumPictureSpec> pictures;
  std::span<const MusicUse> music;
  int voices_from;  // phrases from this number on (that are not music) are voices; below it, effects
  int music_volume, effect_volume, voice_volume;  // the channel volumes the game gives them, the commonest seen
};

// The recipe for `game`, or null.
const MuseumRecipe *museum_recipe(const GameDesc &game);

// Runs `run` from power-on on the machine's recompiler where the system allows it (else the interpreter),
// calling `each` after every frame with the machine and its bus, until `each` returns false, the run's frames are done
// or `cancel` is set. The museum's job runs its pictures' runs so. `keep_sound`: the machine keeps what its speaker gets
// (Machine::set_sound_recording), for a watch to take.
void museum_run(ibara::Roms roms, const MuseumRun &run,
                const std::function<bool(ibara::Machine &, ibara::Cv1kBus &)> &each,
                const std::atomic<bool> *cancel = nullptr, bool keep_sound = false);

// One picture from a frame's draw list and the video RAM as it stands: the draws `spec` names, put together as the
// game puts them on the screen (each whole, even where the screen cuts it), upright and cropped, tinted as the blitter
// tints them. Draws that blend (shadows, glows) are left out. `screen_x`, `screen_y`: where its top-left stands on the
// upright screen. Empty when none of its draws is on the screen. `near_x`, `near_y`: as the spec's (for an animation's later
// frames, where the thing was in the one before).
// The draws of `list` (indices into its ops) that compose_picture puts together for `spec`, in the list's order.
std::vector<size_t> picture_draws(const DrawList &list, const MuseumPictureSpec &spec, int near_x, int near_y);

struct Composed {
  ArtImage image;
  int screen_x = 0, screen_y = 0;
  int anchor_x = 0, anchor_y = 0;  // the upright top-left of its first draw: where the thing itself is
  int centre_x = 0, centre_y = 0;  // the middle of its draws
};
Composed compose_picture(const DrawList &list, const std::vector<uint32_t> &vram, const MuseumPictureSpec &spec,
                         int near_x, int near_y);

// ---- The job ----

// The catalogue an earlier visit made for `game`, read without running anything. False when there is none (or it was
// made by another recipe or from another set).
bool read_museum_cache(const std::filesystem::path &cache_dir, const GameDesc &game, MuseumCatalogue &out);

// A look into the job's runs, for the self-test: called on each run's thread after every frame (the run's index in the
// recipe, the frame from 1), before that frame's pictures are taken. With one, the runs keep their sound.
using MuseumWatch = std::function<void(size_t run, uint32_t frame, ibara::Machine &, ibara::Cv1kBus &)>;

// Makes the catalogue on a worker thread (its runs side by side, a thread each), unless the cache holds it, and keeps
// it there. Each run goes as far as its last picture needs, or `runs_to` (its frames from 1) where that is further.
class MuseumJob {
 public:
  MuseumJob() = default;
  MuseumJob(const MuseumJob &) = delete;
  MuseumJob &operator=(const MuseumJob &) = delete;
  ~MuseumJob() { cancel(); }

  void start(const GameDesc &game, const ibara::Roms &roms, const std::filesystem::path &cache_dir,
             MuseumWatch watch = {}, std::vector<uint32_t> runs_to = {});
  void cancel();
  bool running() const { return thread_.joinable() && !done_; }
  bool done() const { return done_; }
  float progress() const;  // 0..1
  // Once done: the catalogue (as far as it could be made) and what went wrong, if anything.
  MuseumCatalogue take();
  const std::string &problem() const { return problem_; }

 private:
  void run(const GameDesc &game, ibara::Roms roms, std::filesystem::path cache_dir);
  // How far each run of the recipe goes (0: not run).
  std::vector<uint32_t> run_frames(const MuseumRecipe &recipe) const;
  std::thread thread_;
  MuseumWatch watch_;
  std::vector<uint32_t> runs_to_;
  std::atomic<bool> done_{false}, cancel_{false};
  std::atomic<uint32_t> frames_done_{0};
  uint32_t frames_total_ = 1;
  MuseumCatalogue result_;
  std::string problem_;
};

}  // namespace rg
