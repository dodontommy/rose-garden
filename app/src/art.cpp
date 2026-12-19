#include "art.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>

#include "cv1k_blitter.h"
#include "machine.h"
#include "utf8.h"

namespace rg {
namespace {

constexpr int VW = ibara::Cv1kBlitter::kVramWidth, VH = ibara::Cv1kBlitter::kVramHeight;

// A 5-bit channel as the blitter keeps it (in the top bits of a byte) to 8 bits.
uint32_t expand(uint32_t c) { return c | (c >> 5); }

// Transparent pixels take the colour of an opaque neighbour, so the piece has no dark fringe when it is drawn
// smoothed (the alpha stays 0).
void bleed(ArtImage &im) {
  for (int pass = 0; pass < 3; ++pass) {
    std::vector<uint32_t> next = im.px;
    for (int y = 0; y < im.h; ++y)
      for (int x = 0; x < im.w; ++x) {
        uint32_t &p = next[static_cast<size_t>(y) * im.w + x];
        if (p >> 24) continue;
        if (p & 0xffffff) continue;  // filled by an earlier pass
        for (const auto [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
          const int nx = x + dx, ny = y + dy;
          if (nx < 0 || ny < 0 || nx >= im.w || ny >= im.h) continue;
          const uint32_t q = im.px[static_cast<size_t>(ny) * im.w + nx];
          if (q & 0xffffff) {
            p = q & 0xffffff;
            break;
          }
        }
      }
    im.px.swap(next);
  }
}

std::string cache_file(const std::filesystem::path &dir, const ArtRecipe &recipe) {
  return path_to_utf8(dir / ("menu-art-" + std::to_string(recipe.version) + ".bin"));
}

constexpr char kMagic[8] = {'R', 'G', 'A', 'R', 'T', '1', 0, 0};

bool load_cache(const std::filesystem::path &file, const GameDesc &game, ArtSet &out) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return false;
  char magic[8];
  uint32_t crc = 0, count = 0;
  in.read(magic, 8);
  in.read(reinterpret_cast<char *>(&crc), 4);
  in.read(reinterpret_cast<char *>(&count), 4);
  if (!in || std::memcmp(magic, kMagic, 8) != 0 || crc != (game.files[0].crc ^ game.files[1].crc) ||
      count != game.art.pieces.size())
    return false;
  for (const ArtPieceSpec &spec : game.art.pieces) {
    uint32_t len = 0, w = 0, h = 0;
    in.read(reinterpret_cast<char *>(&len), 4);
    if (!in || len > 64) return false;
    std::string name(len, '\0');
    in.read(name.data(), len);
    in.read(reinterpret_cast<char *>(&w), 4);
    in.read(reinterpret_cast<char *>(&h), 4);
    // A piece the cut left out is stored with no pixels.
    if (!in || name != spec.name || !((w == static_cast<uint32_t>(spec.h) && h == static_cast<uint32_t>(spec.w)) ||
                                      (w == 0 && h == 0)))
      return false;
    if (w == 0) continue;
    ArtImage im;
    im.w = static_cast<int>(w);
    im.h = static_cast<int>(h);
    im.px.resize(static_cast<size_t>(w) * h);
    in.read(reinterpret_cast<char *>(im.px.data()), static_cast<std::streamsize>(im.px.size() * 4));
    if (!in) return false;
    out.pieces[name] = std::move(im);
  }
  out.from_cache = true;
  return true;
}

void save_cache(const std::filesystem::path &file, const GameDesc &game, const ArtSet &set) {
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path temp = file;
  temp += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    const uint32_t crc = game.files[0].crc ^ game.files[1].crc;
    const uint32_t count = static_cast<uint32_t>(game.art.pieces.size());
    out.write(kMagic, 8);
    out.write(reinterpret_cast<const char *>(&crc), 4);
    out.write(reinterpret_cast<const char *>(&count), 4);
    for (const ArtPieceSpec &spec : game.art.pieces) {
      const std::string name = spec.name;
      const uint32_t len = static_cast<uint32_t>(name.size());
      const auto it = set.pieces.find(name);
      const uint32_t w = it == set.pieces.end() ? 0 : static_cast<uint32_t>(it->second.w);
      const uint32_t h = it == set.pieces.end() ? 0 : static_cast<uint32_t>(it->second.h);
      out.write(reinterpret_cast<const char *>(&len), 4);
      out.write(name.data(), len);
      out.write(reinterpret_cast<const char *>(&w), 4);
      out.write(reinterpret_cast<const char *>(&h), 4);
      if (w) out.write(reinterpret_cast<const char *>(it->second.px.data()),
                       static_cast<std::streamsize>(it->second.px.size() * 4));
    }
    out.close();
    if (!out) return;
  }
  std::filesystem::rename(temp, file, ec);
}

}  // namespace

ArtSet cut_art(const std::vector<uint32_t> &vram, const ArtRecipe &recipe, std::string &missing) {
  ArtSet set;
  if (vram.size() != static_cast<size_t>(VW) * VH) return set;
  for (const ArtPieceSpec &spec : recipe.pieces) {
    if (spec.x < 0 || spec.y < 0 || spec.x + spec.w > VW || spec.y + spec.h > VH) continue;
    // Upright: the board's picture turned as the screen is (ROT270). The piece's right column becomes its top row.
    ArtImage im;
    im.w = spec.h;
    im.h = spec.w;
    im.px.resize(static_cast<size_t>(im.w) * im.h);
    size_t opaque = 0;
    std::set<uint32_t> colours;
    for (int uy = 0; uy < im.h; ++uy)
      for (int ux = 0; ux < im.w; ++ux) {
        const uint32_t pen = vram[static_cast<size_t>(spec.y + ux) * VW + (spec.x + spec.w - 1 - uy)];
        const bool on = ((pen >> 29) & 1) && !(spec.filler && (pen & 0xffffff) == spec.filler);
        uint32_t out = 0;
        if (on) {
          out = 0xff000000u | (expand((pen >> 16) & 0xf8) << 16) | (expand((pen >> 8) & 0xf8) << 8) |
                expand(pen & 0xf8);
          ++opaque;
          if (colours.size() < 64) colours.insert(out);
        }
        im.px[static_cast<size_t>(uy) * im.w + ux] = out;
      }
    const float share = static_cast<float>(opaque) / static_cast<float>(im.px.size());
    if (share < spec.min_opaque || colours.size() < 32) {
      char note[96];
      std::snprintf(note, sizeof note, "%s%s (%.0f%% opaque, %zu colours)", missing.empty() ? "" : ", ", spec.name,
                    share * 100, colours.size());
      missing += note;
      continue;
    }
    bleed(im);
    // A picture the game crops square at its left, right and top edges fades out there instead, so it sits in the
    // menu's light (its foot stands on the screen's edge).
    if (spec.fade > 0) {
      auto keep = [&](int d) {
        if (d >= spec.fade) return 255u;
        const float k = (static_cast<float>(d) + 0.5f) / static_cast<float>(spec.fade);
        return static_cast<uint32_t>(std::lround(255 * k * k * (3 - 2 * k)));
      };
      for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
          const uint32_t a = std::min({keep(x), keep(im.w - 1 - x), keep(y)});
          if (a == 255) continue;
          uint32_t &p = im.px[static_cast<size_t>(y) * im.w + x];
          p = (p & 0xffffff) | (((p >> 24) * a / 255) << 24);
        }
    }
    set.pieces[spec.name] = std::move(im);
  }
  return set;
}

void ArtJob::start(const GameDesc &game, const ibara::Roms &roms, const std::filesystem::path &cache_dir) {
  cancel();
  done_ = false;
  cancel_ = false;
  frame_ = 0;
  result_ = ArtSet{};
  problem_.clear();
  total_ = std::max<uint32_t>(1, game.art.capture_frame);
  if (game.art.pieces.empty()) {
    problem_ = "no art recipe for this game";
    done_ = true;
    return;
  }
  thread_ = std::thread(&ArtJob::run, this, std::cref(game), roms, cache_dir);
}

void ArtJob::cancel() {
  cancel_ = true;
  if (thread_.joinable()) thread_.join();
}

float ArtJob::progress() const {
  return std::min(1.0f, static_cast<float>(frame_.load()) / static_cast<float>(total_));
}

ArtSet ArtJob::take() {
  if (thread_.joinable() && done_) thread_.join();
  return std::move(result_);
}

void ArtJob::run(const GameDesc &game, ibara::Roms roms, std::filesystem::path cache_dir) {
  const std::filesystem::path file = path_from_utf8(cache_file(cache_dir, game.art));
  ArtSet set;
  if (load_cache(file, game, set)) {
    roms = ibara::Roms{};
    frame_ = total_;
    result_ = std::move(set);
    done_ = true;
    return;
  }
  try {
    // A fixed clock and a factory-fresh EEPROM: the same start-up every time, so the pictures are where the
    // recipe says.
    const ibara::RtcTime clock{2026, 12, 18, 6, 12, 0, 0};
    ibara::Machine m(std::move(roms), clock);
    const ArtRecipe &r = game.art;
    for (uint32_t f = 1; f <= r.capture_frame; ++f) {
      if (cancel_) {
        done_ = true;
        return;
      }
      for (const ArtInput &in : r.inputs) {
        if (f == in.frame) m.set_button(in.button, true);
        if (f == in.frame + in.hold) m.set_button(in.button, false);
      }
      m.run_frame();
      frame_ = f;
    }
    std::string missing;
    result_ = cut_art(m.video_ram(), r, missing);
    if (!missing.empty()) problem_ = "art not found in video RAM: " + missing;
    if (!result_.pieces.empty()) save_cache(file, game, result_);
  } catch (const std::exception &e) {
    problem_ = std::string("the art could not be made: ") + e.what();
  }
  done_ = true;
}

void ArtTextures::release() {
  for (auto &[name, t] : tex_)
    if (t.t) SDL_DestroyTexture(t.t);
  tex_.clear();
  if (sky_blur_) SDL_DestroyTexture(sky_blur_);
  sky_blur_ = nullptr;
}

void ArtTextures::make(SDL_Renderer *r, const ArtSet &set) {
  release();
  for (const auto &[name, im] : set.pieces) {
    Tex t;
    t.t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, im.w, im.h);
    if (!t.t) continue;
    SDL_UpdateTexture(t.t, nullptr, im.px.data(), im.w * 4);
    SDL_SetTextureBlendMode(t.t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t.t, SDL_SCALEMODE_NEAREST);  // whole-number scales, sharp pixels
    t.w = im.w;
    t.h = im.h;
    double sum[3] = {0, 0, 0};
    size_t n = 0;
    for (const uint32_t p : im.px)
      if (p >> 24) {
        sum[0] += (p >> 16) & 0xff;
        sum[1] += (p >> 8) & 0xff;
        sum[2] += p & 0xff;
        ++n;
      }
    if (n) t.avg = {static_cast<float>(sum[0] / n / 255), static_cast<float>(sum[1] / n / 255),
                    static_cast<float>(sum[2] / n / 255), 1};
    tex_[name] = t;
  }
  // The sky blurred: the middle of the 240 x 240 picture cropped to 16:9, sampled down, then three box blurs (close
  // to a Gaussian). Drawn stretched with smoothing it is a soft field of the same colours, not a smeared picture.
  const auto sky = set.pieces.find("sky");
  if (sky != set.pieces.end()) {
    const ArtImage &im = sky->second;
    std::vector<float> c(static_cast<size_t>(kBlurW) * kBlurH * 3);
    const float cw = static_cast<float>(im.w), ch = cw * 9 / 16, y0 = (static_cast<float>(im.h) - ch) * 0.35f;
    for (int y = 0; y < kBlurH; ++y)
      for (int x = 0; x < kBlurW; ++x) {
        const int sx = std::clamp(static_cast<int>((x + 0.5f) * cw / kBlurW), 0, im.w - 1);
        const int sy = std::clamp(static_cast<int>(y0 + (y + 0.5f) * ch / kBlurH), 0, im.h - 1);
        const uint32_t p = im.px[static_cast<size_t>(sy) * im.w + sx];
        float *o = &c[(static_cast<size_t>(y) * kBlurW + x) * 3];
        o[0] = static_cast<float>((p >> 16) & 0xff);
        o[1] = static_cast<float>((p >> 8) & 0xff);
        o[2] = static_cast<float>(p & 0xff);
      }
    auto box = [&](int rad, bool horizontal) {
      std::vector<float> out(c.size());
      const int n = horizontal ? kBlurW : kBlurH, lines = horizontal ? kBlurH : kBlurW;
      for (int l = 0; l < lines; ++l)
        for (int i = 0; i < n; ++i) {
          float s[3] = {0, 0, 0};
          int cnt = 0;
          for (int k = -rad; k <= rad; ++k) {
            const int j = std::clamp(i + k, 0, n - 1);
            const size_t at = horizontal ? (static_cast<size_t>(l) * kBlurW + j) : (static_cast<size_t>(j) * kBlurW + l);
            for (int q = 0; q < 3; ++q) s[q] += c[at * 3 + q];
            ++cnt;
          }
          const size_t at = horizontal ? (static_cast<size_t>(l) * kBlurW + i) : (static_cast<size_t>(i) * kBlurW + l);
          for (int q = 0; q < 3; ++q) out[at * 3 + q] = s[q] / static_cast<float>(cnt);
        }
      c.swap(out);
    };
    for (int pass = 0; pass < 3; ++pass) {
      box(4, true);
      box(4, false);
    }
    std::vector<uint32_t> px(static_cast<size_t>(kBlurW) * kBlurH);
    for (size_t i = 0; i < px.size(); ++i) {
      auto q = [&](int k) { return static_cast<uint32_t>(std::clamp(c[i * 3 + k], 0.0f, 255.0f)); };
      px[i] = 0xff000000u | (q(0) << 16) | (q(1) << 8) | q(2);
    }
    sky_blur_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, kBlurW, kBlurH);
    if (sky_blur_) {
      SDL_UpdateTexture(sky_blur_, nullptr, px.data(), kBlurW * 4);
      SDL_SetTextureScaleMode(sky_blur_, SDL_SCALEMODE_LINEAR);
    }
  }
}

SDL_Texture *ArtTextures::get(const std::string &name, int *w, int *h) const {
  const auto it = tex_.find(name);
  if (it == tex_.end()) return nullptr;
  if (w) *w = it->second.w;
  if (h) *h = it->second.h;
  return it->second.t;
}

SDL_FColor ArtTextures::average(const std::string &name) const {
  const auto it = tex_.find(name);
  return it == tex_.end() ? SDL_FColor{0.5f, 0.5f, 0.5f, 1} : it->second.avg;
}

}  // namespace rg
