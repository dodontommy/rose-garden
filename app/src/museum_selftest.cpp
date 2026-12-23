// The museum's engine (museum.h), a group a game (`museum` Ibara, `museum-blk`, `museum-pink`: each run plays some
// 13,000 frames, into stage 2): no start of the program, the museum's job alone, as the museum's screens will run it.
// The game's set (Ibara's is the self-test's; the others' zips are looked for in ROSEGARDEN_SELFTEST_ROMS), into a
// cache folder of its own made empty first:
//
// `museum-<game>`: the catalogue. Every picture of the recipe made, in its order, an animation with more than one
//   frame where the recipe asks for one; every piece of music the recipe names there, with its title; effects and voices
//   there. None blank: a picture has opaque pixels and colours enough, a background fills the screen (95%: the game
//   leaves a strip bare where other layers cover it); every sound has something to hear in it. None cut off: no plain
//   draw on the screen, of art kept beside the picture's in video RAM, drawn among the picture's own in the list and
//   over its place, is left out of it (a part missing), and none of its own art is drawn wholly off the screen
//   touching it (the thing taken half out of the screen); each sound, played on a chip of its own without its loop bit,
//   ends by itself where its length says (silence after it). None twice: ids, titles and pixels of the pictures; phrase
//   numbers, titles and samples of the sounds. The job then started again on the same folder takes it all from its
//   cache, the same; that cache cut short (a tenth to nine tenths of it) is refused, and the catalogue it was read into
//   left as it was. The step's picture: the game's sheet, every picture with its frames, for a person to look over.
// `museum-<game>-game`: ten or more entries against what the game itself draws and plays, in the same run of the
//   machine (the job's watch). Each picture against the screen the game's draw list drew into video RAM at that frame:
//   the list replayed for which draw wrote each pixel last, every pixel the picture's own draws wrote last must be the
//   picture's, opaque and of its colour where the picture says it stands (99% of them; the rest of it was drawn over),
//   and a fifth of it at least must show. Three sounds against the speaker's samples around the frame the game asks for
//   them: their normalised correlation at the best offset, 0.8 at least (the game's effects sound over them). On a
//   picture that fails, OUT/museum-<game>-<id>-differs.png shows the screen beside the picture, its differences marked.
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "cv1k_blitter.h"
#include "museum.h"
#include "png.h"
#include "romset.h"
#include "selftest_groups.h"
#include "selftest_util.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr int kW = 240, kH = 320;  // the upright screen

// A sound the game asks for at a known frame of one of the recipe's runs (findings.md, "The museum").
struct HeardAt {
  int phrase;
  int run;
  uint32_t frame;
};

constexpr HeardAt kIbaraHeard[] = {{193, 0, 1508}, {152, 0, 1694}, {15, 0, 1882}};
constexpr HeardAt kBlkHeard[] = {{0, 0, 1562}, {27, 0, 2112}, {28, 0, 3012}};
constexpr HeardAt kPinkHeard[] = {{10, 0, 1701}, {0, 0, 2060}, {1, 0, 2231}};
constexpr uint32_t kSearch = 40;  // frames either side of it searched for its start

std::span<const HeardAt> heard_for(const GameDesc &g) {
  if (std::string(g.id) == "ibara") return kIbaraHeard;
  if (std::string(g.id) == "ibarablk") return kBlkHeard;
  if (std::string(g.id) == "pinkswts") return kPinkHeard;
  return {};
}

struct GameCheck {
  const GameDesc *game = nullptr;
  std::filesystem::path set, out;
  std::string problem;  // the set could not be read, or the job failed
  ibara::Roms roms;
  MuseumCatalogue cat, again;
  std::string again_problem;
  int cut_tried = 0;
  std::string cut_note;  // what went wrong with the cache cut short, if anything
  double seconds = 0, seconds_again = 0;
  // What the job's runs saw (the watch), a slot a run.
  std::vector<std::set<uint32_t>> want;                             // the frames whose screen is kept
  std::vector<std::map<uint32_t, std::vector<uint32_t>>> drawn;     // frame -> the screen the list drew, upright
  // A picture (its index in the recipe) -> each upright screen pixel whose last write that frame was one of the
  // picture's own draws: 1 + how many steps what lay under it may move its colour (DrawOp::under); else 0.
  std::vector<std::map<size_t, std::vector<uint8_t>>> mine;
  // A picture -> the plain draws left out of it that the game drew among its own and over its place (parts of it
  // left out: the picture cut off), as words; empty when none.
  std::vector<std::map<size_t, std::string>> left_out;
  // Per run: the draws of the picture's own art wholly off the screen that touch its parts (the thing taken while
  // partly out of the screen, so drawn without them).
  std::vector<std::map<size_t, std::string>> off_screen;
  std::vector<std::vector<int16_t>> sound;                          // the speaker, from power-on
  std::vector<std::vector<size_t>> frame_end;                       // samples by the end of each frame (0: power-on)
  // The checks' words.
  std::string catalogue_note, game_note;
  bool catalogue_ok = false, game_ok = false;
  std::string sheet;
};

double since(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

std::string f2(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.2f", v);
  return b;
}

void add(std::string &to, const std::string &what) { to += (to.empty() ? "" : "; ") + what; }

// The screen as the game's draw list drew it into video RAM this frame, upright, colours as the pictures keep them.
std::vector<uint32_t> drawn_screen(const DrawList &list, const std::vector<uint32_t> &vram) {
  std::vector<uint32_t> up(static_cast<size_t>(kW) * kH, 0);
  for (int by = 0; by < ibara::Machine::kScreenHeight; ++by)
    for (int bx = 0; bx < ibara::Machine::kScreenWidth; ++bx) {
      const int vx = list.origin_x + bx, vy = list.origin_y + by;
      if (vx < 0 || vy < 0 || vx >= ibara::Cv1kBlitter::kVramWidth || vy >= ibara::Cv1kBlitter::kVramHeight) continue;
      up[static_cast<size_t>(ibara::Machine::kScreenWidth - 1 - bx) * kW + by] =
          vram[static_cast<size_t>(vy) * ibara::Cv1kBlitter::kVramWidth + vx] & 0xf8f8f8;
    }
  return up;
}

// Which of the list's draws wrote each upright screen pixel last (-1: none): the list replayed for where it writes
// alone (a draw that keeps its clear pixels writes only its opaque ones).
std::vector<int> last_writer(const DrawList &list, const std::vector<uint32_t> &vram) {
  constexpr int VW = ibara::Cv1kBlitter::kVramWidth, VH = ibara::Cv1kBlitter::kVramHeight;
  std::vector<int> last(static_cast<size_t>(kW) * kH, -1);
  for (size_t i = 0; i < list.ops.size(); ++i) {
    const DrawOp &o = list.ops[i];
    const int x0 = std::max(0, o.dst_x), x1 = std::min(ibara::Machine::kScreenWidth, o.dst_x + o.w);
    const int y0 = std::max(0, o.dst_y), y1 = std::min(ibara::Machine::kScreenHeight, o.dst_y + o.h);
    for (int by = y0; by < y1; ++by)
      for (int bx = x0; bx < x1; ++bx) {
        const int xx = bx - o.dst_x, yy = by - o.dst_y;
        const int sx = o.src_x + (o.flip_x ? o.w - 1 - xx : xx), sy = o.src_y + (o.flip_y ? o.h - 1 - yy : yy);
        if (sx >= VW || sy >= VH) continue;
        if (o.transparent && !((vram[static_cast<size_t>(sy) * VW + sx] >> 29) & 1)) continue;
        last[static_cast<size_t>(ibara::Machine::kScreenWidth - 1 - bx) * kW + by] = static_cast<int>(i);
      }
  }
  return last;
}

bool load_set(GameCheck &g) {
  RomSetResult r = read_rom_set(g.set, g.game);
  if (!r.problems.empty()) {
    g.problem = "its set could not be read: " + describe(r.problems);
    return false;
  }
  const ibara::Game *machine_game = ibara::find_game(g.game->mame_set);
  if (!machine_game) {
    g.problem = "the machine does not know it";
    return false;
  }
  try {
    g.roms = ibara::Roms::from_files(std::move(r.files.data[0]), std::move(r.files.data[1]),
                                     std::move(r.files.data[2]), r.files.data[3], *machine_game);
  } catch (const ibara::RomError &e) {
    g.problem = e.what();
    return false;
  }
  return true;
}

void wait_for(MuseumJob &job) {
  while (!job.done()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
}

// The job twice on a fresh folder: made, then from its cache. The first with the watch.
void run_game(GameCheck &g, const std::filesystem::path &cache) {
  if (!load_set(g)) return;
  const MuseumRecipe *recipe = museum_recipe(*g.game);
  if (!recipe) {
    g.problem = "no recipe";
    return;
  }
  const size_t runs = recipe->runs.size();
  g.want.resize(runs);
  g.drawn.resize(runs);
  g.mine.resize(runs);
  g.left_out.resize(runs);
  g.off_screen.resize(runs);
  g.sound.resize(runs);
  g.frame_end.assign(runs, std::vector<size_t>{0});
  for (const MuseumPictureSpec &s : recipe->pictures)
    if (s.run >= 0 && static_cast<size_t>(s.run) < runs) g.want[static_cast<size_t>(s.run)].insert(s.frame);
  std::vector<uint32_t> runs_to(runs, 0);
  for (const HeardAt &h : heard_for(*g.game))
    if (static_cast<size_t>(h.run) < runs) runs_to[static_cast<size_t>(h.run)] =
        std::max(runs_to[static_cast<size_t>(h.run)], h.frame + kSearch + 40);
  std::error_code ec;
  std::filesystem::remove_all(cache, ec);
  MuseumJob job;
  const auto t = std::chrono::steady_clock::now();
  job.start(*g.game, g.roms, cache,
            [&g, recipe](size_t run, uint32_t frame, ibara::Machine &m, ibara::Cv1kBus &bus) {
              m.take_sound(g.sound[run]);
              g.frame_end[run].push_back(g.sound[run].size());
              if (!g.want[run].count(frame)) return;
              const DrawList list = read_draw_list(m, bus);
              g.drawn[run][frame] = drawn_screen(list, m.video_ram());
              const std::vector<int> last = last_writer(list, m.video_ram());
              for (size_t pi = 0; pi < recipe->pictures.size(); ++pi) {
                const MuseumPictureSpec &spec = recipe->pictures[pi];
                if (spec.run != static_cast<int>(run) || spec.frame != frame) continue;
                std::vector<uint8_t> owner(list.ops.size(), 0);
                const std::vector<size_t> own = picture_draws(list, spec, spec.near_x, spec.near_y);
                int bx0 = INT32_MAX, by0 = INT32_MAX, bx1 = INT32_MIN, by1 = INT32_MIN;
                for (const size_t i : own) {
                  const DrawOp &o = list.ops[i];
                  owner[i] = static_cast<uint8_t>(1 + o.under);
                  bx0 = std::min(bx0, o.dst_x), by0 = std::min(by0, o.dst_y);
                  bx1 = std::max(bx1, o.dst_x + o.w), by1 = std::max(by1, o.dst_y + o.h);
                }
                // A part left out: a plain draw on the screen, among the picture's own in the list, over its place,
                // of art kept beside the picture's in video RAM (within 512 pixels of its parts: not a shot, not the
                // score).
                std::string &out = g.left_out[run][pi];
                for (size_t i = own.empty() ? 0 : own.front() + 1; !own.empty() && i < own.back(); ++i) {
                  const DrawOp &o = list.ops[i];
                  if (owner[i] || o.blended || spec.whole_screen) continue;
                  if (o.dst_x >= bx1 || o.dst_y >= by1 || o.dst_x + o.w <= bx0 || o.dst_y + o.h <= by0) continue;
                  if (o.dst_x + o.w <= 0 || o.dst_y + o.h <= 0 || o.dst_x >= ibara::Machine::kScreenWidth ||
                      o.dst_y >= ibara::Machine::kScreenHeight)
                    continue;
                  bool beside = false;
                  for (const VramRect &r : spec.from)
                    beside = beside || (o.src_x + o.w > r.x0 - 512 && o.src_x < r.x1 + 512 &&
                                        o.src_y + o.h > r.y0 - 512 && o.src_y < r.y1 + 512);
                  if (!beside) continue;
                  char what[96];
                  std::snprintf(what, sizeof what, "%s%d x %d from %d, %d", out.empty() ? "" : ", ", o.w, o.h,
                                o.src_x, o.src_y);
                  if (out.size() < 400) out += what;
                }
                // Cut by the screen: a plain draw of the picture's own art wholly off the screen, touching its parts
                // (within the two pixels the museum's grouping allows).
                std::string &off = g.off_screen[run][pi];
                for (size_t i = 0; i < list.ops.size() && !own.empty() && !spec.whole_screen; ++i) {
                  const DrawOp &o = list.ops[i];
                  if (!o.screen || o.blended) continue;
                  if (o.dst_x + o.w > 0 && o.dst_y + o.h > 0 && o.dst_x < ibara::Machine::kScreenWidth &&
                      o.dst_y < ibara::Machine::kScreenHeight)
                    continue;
                  bool mine_art = false;
                  for (const VramRect &r : spec.from)
                    mine_art = mine_art || (o.src_x >= r.x0 && o.src_y >= r.y0 && o.src_x + o.w <= r.x1 &&
                                            o.src_y + o.h <= r.y1);
                  if (!mine_art) continue;
                  if (o.dst_x > bx1 + 2 || o.dst_y > by1 + 2 || o.dst_x + o.w < bx0 - 2 || o.dst_y + o.h < by0 - 2)
                    continue;
                  char what[96];
                  std::snprintf(what, sizeof what, "%s%d x %d from %d, %d", off.empty() ? "" : ", ", o.w, o.h,
                                o.src_x, o.src_y);
                  if (off.size() < 400) off += what;
                }
                std::vector<uint8_t> &mask = g.mine[run][pi];
                mask.assign(last.size(), 0);
                for (size_t k = 0; k < last.size(); ++k)
                  if (last[k] >= 0) mask[k] = owner[static_cast<size_t>(last[k])];
              }
            },
            runs_to);
  wait_for(job);
  g.seconds = since(t);
  g.cat = job.take();
  if (!job.problem().empty()) g.problem = job.problem();
  MuseumJob again;
  const auto t2 = std::chrono::steady_clock::now();
  again.start(*g.game, g.roms, cache);
  wait_for(again);
  g.seconds_again = since(t2);
  g.again = again.take();
  g.again_problem = again.problem();
  // The cache cut short (as a full disk or a crash leaves it): each length from a tenth to nine tenths of it, read
  // into a catalogue that already holds one sound, must be refused and leave that catalogue as it was.
  std::error_code ec2;
  const std::filesystem::path made = cache / ("museum-" + std::to_string(recipe->version) + ".bin");
  const std::filesystem::path cut = cache.parent_path() / "cache-cut";
  std::filesystem::create_directories(cut, ec2);
  std::vector<char> bytes;
  {
    std::ifstream f(made, std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  }
  g.cut_tried = 0;
  g.cut_note.clear();
  for (int tenth = 1; tenth < 10 && bytes.size() > 100; ++tenth) {
    {
      std::ofstream f(cut / made.filename(), std::ios::binary | std::ios::trunc);
      f.write(bytes.data(), static_cast<std::streamsize>(bytes.size() * static_cast<size_t>(tenth) / 10));
    }
    MuseumCatalogue out;
    out.sounds.resize(1);
    ++g.cut_tried;
    if (read_museum_cache(cut, *g.game, out) || out.sounds.size() != 1 || !out.pictures.empty())
      add(g.cut_note, "cut at " + std::to_string(tenth) + "/10 it was " +
                          (out.sounds.size() != 1 || !out.pictures.empty() ? "read in part" : "taken whole"));
  }
  if (bytes.size() <= 100) add(g.cut_note, "no cache file to cut");
}

int opaque(const ArtImage &im) {
  int n = 0;
  for (const uint32_t p : im.px) n += (p >> 24) != 0;
  return n;
}

void check_catalogue(GameCheck &g, const MuseumRecipe &recipe) {
  std::string wrong;
  const MuseumCatalogue &c = g.cat;
  // Every entry made.
  if (c.pictures.size() != recipe.pictures.size())
    add(wrong, std::to_string(c.pictures.size()) + " pictures of the recipe's " + std::to_string(recipe.pictures.size()));
  int animations = 0;
  for (size_t i = 0; i < recipe.pictures.size() && i < c.pictures.size(); ++i) {
    const MuseumPictureSpec &s = recipe.pictures[i];
    const MuseumPicture &p = c.pictures[i];
    if (p.id != s.id) add(wrong, "picture " + std::to_string(i) + " is " + p.id + ", not " + s.id);
    if (p.frames.empty()) add(wrong, p.id + " has no frame");
    if (s.frames > 1) {
      ++animations;
      if (p.frames.size() < 2) add(wrong, p.id + " does not move (" + std::to_string(p.frames.size()) + " frame)");
    }
    if (p.source.empty() || p.how.empty() || p.title.empty()) add(wrong, p.id + " has no title, source or how");
  }
  int music = 0, effects = 0, voices = 0;
  for (const MuseumSound &s : c.sounds) {
    music += s.kind == SoundKind::kMusic;
    effects += s.kind == SoundKind::kEffect;
    voices += s.kind == SoundKind::kVoice;
  }
  for (const MusicUse &u : recipe.music) {
    const auto it = std::find_if(c.sounds.begin(), c.sounds.end(), [&](const MuseumSound &s) { return s.phrase == u.phrase; });
    if (it == c.sounds.end() || it->kind != SoundKind::kMusic || it->title.rfind(u.title, 0) != 0)
      add(wrong, "the music of phrase " + std::to_string(u.phrase) + " (" + u.title + ") is not in it as such");
  }
  if (!effects || !voices) add(wrong, "no effects or no voices");
  // None blank, none cut off.
  for (size_t i = 0; i < recipe.pictures.size(); ++i) {
    const MuseumPictureSpec &spec = recipe.pictures[i];
    const auto &runs = g.left_out[static_cast<size_t>(spec.run)];
    const auto it = runs.find(i);
    if (it == runs.end()) add(wrong, std::string(spec.id) + ": its frame was not seen");
    else if (!it->second.empty())
      add(wrong, std::string(spec.id) + ": cut off: drawn among its parts and over it but left out: " + it->second);
    const auto &offs = g.off_screen[static_cast<size_t>(spec.run)];
    const auto off = offs.find(i);
    if (off != offs.end() && !off->second.empty())
      add(wrong, std::string(spec.id) + ": cut by the screen's edge: parts of it drawn off the screen: " + off->second);
  }
  for (const MuseumPicture &p : c.pictures) {
    const MuseumPictureSpec *spec = nullptr;
    for (const MuseumPictureSpec &s : recipe.pictures)
      if (p.id == s.id) spec = &s;
    for (size_t k = 0; k < p.frames.size(); ++k) {
      const ArtImage &im = p.frames[k];
      const int n = opaque(im);
      std::set<uint32_t> colours;
      for (const uint32_t px : im.px)
        if (px >> 24 && colours.size() < 16) colours.insert(px);
      const std::string at = p.id + (p.frames.size() > 1 ? " frame " + std::to_string(k) : "");
      if (spec && spec->whole_screen) {
        if (im.w != kW || im.h != kH || n < kW * kH * 95 / 100)
          add(wrong, at + ": a background that does not fill the screen (" + std::to_string(n) + " of " +
                         std::to_string(kW * kH) + " pixels)");
      } else {
        if (n < 64 || colours.size() < 4 || n * 10 < static_cast<int>(im.px.size()))
          add(wrong, at + ": blank (" + std::to_string(n) + " opaque pixels of " + std::to_string(im.px.size()) + ", " +
                         std::to_string(colours.size()) + " colours)");
      }
    }
  }
  uint64_t played = 0;
  for (const MuseumSound &s : c.sounds) {
    MuseumSound once = s;
    once.loops = false;
    PhrasePlayer p(g.roms.sound);
    p.start(once);
    std::vector<int16_t> pcm;
    p.render(pcm, s.samples + 1 + 3200);
    played += pcm.size();
    int peak = 0, tail = 0;
    for (size_t i = 0; i < pcm.size(); ++i) {
      const int v = std::abs(static_cast<int>(pcm[i]));
      if (i <= s.samples) peak = std::max(peak, v);
      else tail = std::max(tail, v);
    }
    if (peak < 64) add(wrong, s.title + " (phrase " + std::to_string(s.phrase) + ") is silent: peak " + std::to_string(peak));
    if (tail) add(wrong, s.title + " (phrase " + std::to_string(s.phrase) + ") goes on past its length of " +
                             std::to_string(s.samples) + " samples (the chip still sounds, peak " + std::to_string(tail) + ")");
  }
  // None twice.
  std::set<std::string> ids, titles, sound_titles;
  std::set<std::vector<uint32_t>> pixels;
  for (const MuseumPicture &p : c.pictures) {
    if (!ids.insert(p.id).second) add(wrong, "the id " + p.id + " twice");
    if (!titles.insert(p.title).second) add(wrong, "the title " + p.title + " twice");
    if (!p.frames.empty() && !pixels.insert(p.frames[0].px).second) add(wrong, p.id + " is a picture already shown");
  }
  std::set<int> phrases;
  std::set<uint32_t> crcs;
  for (const MuseumSound &s : c.sounds) {
    if (!phrases.insert(s.phrase).second) add(wrong, "phrase " + std::to_string(s.phrase) + " twice");
    for (const int a : s.also)
      if (!phrases.insert(a).second) add(wrong, "phrase " + std::to_string(a) + " twice");
    if (!sound_titles.insert(s.title).second) add(wrong, "the title " + s.title + " twice");
    if (!crcs.insert(s.crc).second) add(wrong, s.title + " is a sound already in it");
  }
  // The cache, read back.
  bool same = g.again.from_cache && g.again_problem.empty() && g.again.sounds.size() == c.sounds.size() &&
              g.again.pictures.size() == c.pictures.size();
  for (size_t i = 0; same && i < c.sounds.size(); ++i)
    same = g.again.sounds[i].crc == c.sounds[i].crc && g.again.sounds[i].title == c.sounds[i].title &&
           g.again.sounds[i].samples == c.sounds[i].samples && g.again.sounds[i].how == c.sounds[i].how;
  for (size_t i = 0; same && i < c.pictures.size(); ++i) {
    same = g.again.pictures[i].id == c.pictures[i].id && g.again.pictures[i].frames.size() == c.pictures[i].frames.size();
    for (size_t k = 0; same && k < c.pictures[i].frames.size(); ++k)
      same = g.again.pictures[i].frames[k].px == c.pictures[i].frames[k].px;
  }
  if (!g.cut_note.empty()) add(wrong, "a cache cut short: " + g.cut_note);
  if (!same) add(wrong, "the job started again did not take the same catalogue from its cache" +
                            (g.again_problem.empty() ? std::string() : " (" + g.again_problem + ")"));
  char counts[512];
  std::snprintf(counts, sizeof counts,
                "%zu pictures (%d animated), %zu sounds: %d music, %d effects, %d voices (%.0f s of sound played); "
                "made in %.1f s, read back from its cache in %.2f s, refused cut short %d times",
                c.pictures.size(), animations, c.sounds.size(), music, effects, voices,
                static_cast<double>(played) / kMuseumSampleRate, g.seconds, g.seconds_again, g.cut_tried);
  g.catalogue_ok = wrong.empty();
  g.catalogue_note = (wrong.empty() ? std::string() : "WRONG: " + wrong + "; ") + counts;
}

// A picture's pixel and the screen's the same colour, within `steps` of 31 in each channel (what a draw that blends all
// but opaquely lets through of what lies under it, DrawOp::under, and one for the rounding).
bool alike(uint32_t picture, uint32_t screen, int steps) {
  for (int shift = 3; shift < 24; shift += 8) {
    const int a = static_cast<int>(picture >> shift & 0x1f), b = static_cast<int>(screen >> shift & 0x1f);
    if (std::abs(a - b) > steps) return false;
  }
  return true;
}

// The normalised correlation of `a` against `rec` from `at`.
double correlation(const std::vector<int16_t> &a, const std::vector<int16_t> &rec, size_t at, size_t n) {
  double ab = 0, aa = 0, bb = 0;
  for (size_t i = 0; i < n; ++i) {
    const double x = a[i], y = rec[at + i];
    ab += x * y, aa += x * x, bb += y * y;
  }
  return aa > 0 && bb > 0 ? ab / std::sqrt(aa * bb) : 0;
}

void check_against_game(GameCheck &g, const MuseumRecipe &recipe) {
  std::string wrong, seen;
  int compared = 0;
  for (size_t i = 0; i < recipe.pictures.size(); ++i) {
    const MuseumPictureSpec &s = recipe.pictures[i];
    const auto pit = std::find_if(g.cat.pictures.begin(), g.cat.pictures.end(),
                                  [&](const MuseumPicture &p) { return p.id == s.id; });
    const auto &shots = g.drawn[static_cast<size_t>(s.run)];
    const auto sit = shots.find(s.frame);
    if (pit == g.cat.pictures.end() || pit->frames.empty() || sit == shots.end()) {
      add(wrong, std::string(s.id) + ": nothing to compare");
      continue;
    }
    const auto &masks = g.mine[static_cast<size_t>(s.run)];
    const auto mit = masks.find(i);
    if (mit == masks.end()) {
      add(wrong, std::string(s.id) + ": its draws were not followed");
      continue;
    }
    // Where the picture's own draws were the last to write the screen, the screen must be the picture: every such
    // pixel opaque in it and of its colour. (Elsewhere something was drawn over it: a shot, a shadow, the score.)
    const ArtImage &im = pit->frames[0];
    const std::vector<uint32_t> &screen = sit->second;
    const std::vector<uint8_t> &mask = mit->second;
    auto pixel = [&](int sx, int sy) -> uint32_t {
      const int x = sx - pit->screen_x, y = sy - pit->screen_y;
      if (x < 0 || y < 0 || x >= im.w || y >= im.h) return 0;
      return im.px[static_cast<size_t>(y) * im.w + x];
    };
    int on = 0, seen_px = 0, same = 0;
    for (int sy = 0; sy < kH; ++sy)
      for (int sx = 0; sx < kW; ++sx) {
        const size_t k = static_cast<size_t>(sy) * kW + sx;
        const uint32_t p = pixel(sx, sy);
        on += (p >> 24) != 0;
        if (!mask[k]) continue;
        ++seen_px;
        same += (p >> 24) && alike(p, screen[k], mask[k]);
      }
    const double share = seen_px ? static_cast<double>(same) / seen_px : 0;
    ++compared;
    add(seen, std::string(s.id) + " " + std::to_string(same) + "/" + std::to_string(seen_px) + " (of " +
                  std::to_string(on) + " on the screen)");
    if (seen_px < 32 || seen_px * 5 < on || share < 0.99) {
      add(wrong, std::string(s.id) + ": " + std::to_string(same) + " of the " + std::to_string(seen_px) +
                     " pixels its draws left on the screen as the picture has them (" + std::to_string(on) +
                     " of it on the screen)");
      // For a person: the screen as the game drew it, beside the picture where it says it stands: grey where
      // something was drawn over it, magenta where it differs from what the game drew.
      std::vector<uint32_t> two(static_cast<size_t>(2 * kW + 8) * kH, 0x181820);
      for (int sy = 0; sy < kH; ++sy)
        for (int sx = 0; sx < kW; ++sx) {
          const size_t k = static_cast<size_t>(sy) * kW + sx;
          two[static_cast<size_t>(sy) * (2 * kW + 8) + sx] = screen[k];
          const uint32_t p = pixel(sx, sy);
          if (!mask[k] && !(p >> 24)) continue;
          two[static_cast<size_t>(sy) * (2 * kW + 8) + kW + 8 + sx] =
              !mask[k] ? 0x505058 : (p >> 24) && alike(p, screen[k], mask[k]) ? p & 0xffffff : 0xff00ff;
        }
      ibara::write_png(g.out / ("museum-" + std::string(g.game->id) + "-" + s.id + "-differs.png"), two, 2 * kW + 8, kH);
    }
  }
  for (const HeardAt &h : heard_for(*g.game)) {
    const auto it = std::find_if(g.cat.sounds.begin(), g.cat.sounds.end(), [&](const MuseumSound &s) {
      return s.phrase == h.phrase || std::find(s.also.begin(), s.also.end(), h.phrase) != s.also.end();
    });
    const std::vector<size_t> &ends = g.frame_end[static_cast<size_t>(h.run)];
    const std::vector<int16_t> &rec = g.sound[static_cast<size_t>(h.run)];
    if (it == g.cat.sounds.end() || ends.size() <= h.frame + kSearch) {
      add(wrong, "phrase " + std::to_string(h.phrase) + ": nothing to compare");
      continue;
    }
    const std::vector<int16_t> mine = render_phrase(g.roms.sound, *it);
    const size_t n = std::min<size_t>(mine.size(), 8000);
    double best = -1;
    size_t best_at = 0;
    for (size_t at = ends[h.frame - kSearch]; at < ends[h.frame + kSearch] && at + n <= rec.size(); ++at) {
      const double r = correlation(mine, rec, at, n);
      if (r > best) best = r, best_at = at;
    }
    const auto f = std::upper_bound(ends.begin(), ends.end(), best_at) - ends.begin();
    ++compared;
    add(seen, it->title + " " + f2(best) + " at frame " + std::to_string(f));
    if (best < 0.8)
      add(wrong, it->title + " (phrase " + std::to_string(h.phrase) + "): correlation " + f2(best) +
                     " at best with the game's sound near frame " + std::to_string(h.frame));
  }
  if (compared < 10) add(wrong, "only " + std::to_string(compared) + " entries compared");
  g.game_ok = wrong.empty();
  g.game_note = (wrong.empty() ? std::string() : "WRONG: " + wrong + "; ") + std::to_string(compared) +
                " against the game: " + seen;
}

// Every picture with its frames, on a dark ground, rows packed left to right.
bool write_sheet(const GameCheck &g, const std::filesystem::path &file) {
  constexpr int kSheetW = 1280, kGap = 10;
  struct Place {
    const ArtImage *im;
    int x, y, mul, div;  // shown at mul / div of its size: the large halved, the small doubled
  };
  std::vector<Place> places;
  int x = kGap, y = kGap, row_h = 0;
  for (const MuseumPicture &p : g.cat.pictures)
    for (size_t k = 0; k < p.frames.size() && k < 8; ++k) {
      const ArtImage &im = p.frames[k];
      const int div = im.w > 480 || im.h > 480 ? 2 : 1, mul = im.w <= 64 && im.h <= 64 ? 2 : 1;
      const int w = im.w * mul / div, h = im.h * mul / div;
      if (x + w + kGap > kSheetW && x > kGap) {
        x = kGap;
        y += row_h + kGap;
        row_h = 0;
      }
      places.push_back({&im, x, y, mul, div});
      x += w + (k + 1 < p.frames.size() ? 2 : kGap * 2);
      row_h = std::max(row_h, h);
    }
  const int sheet_h = y + row_h + kGap;
  std::vector<uint32_t> px(static_cast<size_t>(kSheetW) * sheet_h, 0x181820);
  for (const Place &pl : places) {
    const ArtImage &im = *pl.im;
    for (int yy = 0; yy < im.h * pl.mul / pl.div; ++yy)
      for (int xx = 0; xx < im.w * pl.mul / pl.div && pl.x + xx < kSheetW; ++xx) {
        const uint32_t p = im.px[static_cast<size_t>(yy * pl.div / pl.mul) * im.w + xx * pl.div / pl.mul];
        // A faint check where it is clear, so its outline shows.
        px[static_cast<size_t>(pl.y + yy) * kSheetW + pl.x + xx] =
            (p >> 24) ? p & 0xffffff : (((xx >> 3) + (yy >> 3)) & 1 ? 0x2a2a34 : 0x222230);
      }
  }
  return ibara::write_png(file, px, kSheetW, sheet_h);
}

}  // namespace

void museum_selftests(SelftestLog &log, const Options &options, const std::string &game_id) {
  std::error_code ec;
  const char *roms = SDL_getenv("ROSEGARDEN_SELFTEST_ROMS");
  std::vector<std::unique_ptr<GameCheck>> checks;
  for (const GameDesc &g : games()) {
    if (!g.playable || !museum_recipe(g) || g.id != game_id) continue;
    auto c = std::make_unique<GameCheck>();
    c->game = &g;
    c->out = log.out;
    const bool given = &g == &default_game();
    if (given && options.game) c->set = *options.game;
    else if (!given && roms && *roms) c->set = path_from_utf8(roms) / (std::string(g.mame_set) + ".zip");
    checks.push_back(std::move(c));
  }
  std::vector<std::future<void>> all;
  for (auto &c : checks) {
    if (c->set.empty() || !std::filesystem::is_regular_file(c->set, ec)) continue;
    all.push_back(std::async(std::launch::async, run_game, std::ref(*c),
                             options.data / "museum-selftest" / c->game->id / "cache"));
  }
  for (auto &f : all) f.get();
  for (auto &cp : checks) {
    GameCheck &g = *cp;
    const std::string id = g.game->id;
    SelftestLog::Step cat{"museum-" + id, false, "", ""}, game{"museum-" + id + "-game", false, "", ""};
    if (g.set.empty() || !std::filesystem::is_regular_file(g.set, ec)) {
      const std::string why = g.set.empty() ? "skipped: no set of this game is known (ROSEGARDEN_SELFTEST_ROMS)"
                                            : "skipped: there is no " + path_to_utf8(g.set);
      cat.ok = game.ok = &*g.game != &default_game();
      cat.note = game.note = why;
    } else {
      const MuseumRecipe &recipe = *museum_recipe(*g.game);
      if (!g.cat.sounds.empty() || !g.cat.pictures.empty()) {
        check_catalogue(g, recipe);
        check_against_game(g, recipe);
      }
      cat.ok = g.problem.empty() && g.catalogue_ok;
      game.ok = g.problem.empty() && g.game_ok;
      cat.note = (g.problem.empty() ? std::string() : "WRONG: " + g.problem + "; ") + g.catalogue_note;
      game.note = (g.problem.empty() ? std::string() : "WRONG: " + g.problem + "; ") + g.game_note;
      const std::string png = "museum-" + id + ".png";
      if (!g.cat.pictures.empty() && write_sheet(g, log.out / png)) cat.shot = png;
      else add(cat.note, "no sheet written");
    }
    log.steps.push_back(cat);
    log.steps.push_back(game);
  }
}

namespace {

[[maybe_unused]] const bool kMuseumGroup = selftest_group("museum", 420, [](SelftestRun &r) {
  museum_selftests(r.log, r.options, "ibara");
});
[[maybe_unused]] const bool kMuseumBlkGroup = selftest_group("museum-blk", 430, [](SelftestRun &r) {
  museum_selftests(r.log, r.options, "ibarablk");
});
[[maybe_unused]] const bool kMuseumPinkGroup = selftest_group("museum-pink", 440, [](SelftestRun &r) {
  museum_selftests(r.log, r.options, "pinkswts");
});

}  // namespace

}  // namespace rg
