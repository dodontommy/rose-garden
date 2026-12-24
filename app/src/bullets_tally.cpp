#include "bullets_tally.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <utility>

#include "machine.h"

namespace rg {
namespace {

constexpr int kW = ibara::Machine::kScreenWidth, kH = ibara::Machine::kScreenHeight;
constexpr uint32_t kNone = ~0u;

}  // namespace

std::vector<uint32_t> upright(const std::vector<uint32_t> &board, int scale) {
  const int w = kH * scale, h = kW * scale;
  std::vector<uint32_t> out(static_cast<size_t>(w) * h, 0);
  if (board.size() < static_cast<size_t>(kW) * kH) return out;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const int ux = x / scale, uy = y / scale;  // upright: across is the board's y, down is the board's x from the right
      out[static_cast<size_t>(y) * w + x] = board[static_cast<size_t>(ux) * kW + (kW - 1 - uy)];
    }
  return out;
}

void BulletTally::add(const ibara::Machine &m, const BulletFinder &finder) {
  ++frames;
  const BulletPairing &p = finder.last();
  if (p.ran && p.pooled) {
    ++lists;
    const std::vector<BulletRecord> &recs = finder.records();
    const auto &log = finder.draws();
    Pending pend;
    pend.frame = p.frame;
    pend.bx = p.buffer_x;
    pend.by = p.buffer_y;
    uint32_t on_screen = 0, missed_here = 0;
    // The runs of draws the pairs make, in the pool's order (a run breaks where a draw is not within 8 after the one
    // before), and the longest.
    seg_.assign(recs.size(), -1);
    seg_size_.clear();
    {
      uint32_t prev = 0;
      for (size_t r = 0; r < recs.size(); ++r) {
        const uint32_t d = r < p.draw_of.size() ? p.draw_of[r] : kNone;
        if (d == kNone) continue;
        if (seg_size_.empty() || d <= prev || d - prev > 8) seg_size_.push_back(0);
        seg_[r] = static_cast<int>(seg_size_.size()) - 1;
        ++seg_size_.back();
        prev = d;
      }
    }
    const int main_seg = seg_size_.empty() ? -1
                                           : static_cast<int>(std::max_element(seg_size_.begin(), seg_size_.end()) -
                                                              seg_size_.begin());
    // A pair to judge in finish(): the record and the draw taken for it.
    auto take = [&](size_t r, const BulletRecord &rec, const ibara::Cv1kBlitter::DrawRecord &dr, bool past,
                    bool marked) {
      const uint64_t key = uint64_t{rec.cell} >> 8 << 40 | uint64_t{static_cast<uint16_t>(dr.src_x & 0x1fff)} << 20 |
                           static_cast<uint32_t>(((dr.src_y & 0x0fff) - (rec.cell & 0xff)) & 0xfffff);
      if (++seen_so_far_[key] < kSeen && marked) {
        BulletMark mk;
        mk.x = static_cast<int16_t>(dr.dst_x - p.buffer_x);
        mk.y = static_cast<int16_t>(dr.dst_y - p.buffer_y);
        mk.w = static_cast<int16_t>((dr.w & 0x1fff) + 1);
        mk.h = static_cast<int16_t>((dr.h & 0x0fff) + 1);
        pend.doubtful.push_back(mk);
      }
      pairs_.push_back({p.frame, rec.cell, rec.slot, static_cast<int16_t>(dr.dst_x - p.buffer_x),
                        static_cast<int16_t>(dr.dst_y - p.buffer_y), static_cast<uint16_t>(dr.src_x & 0x1fff),
                        static_cast<uint16_t>(dr.src_y & 0x0fff), static_cast<uint16_t>((dr.w & 0x1fff) + 1),
                        static_cast<uint16_t>((dr.h & 0x0fff) + 1), static_cast<uint16_t>(rec.fw),
                        static_cast<uint16_t>(rec.fh), dr.attr, seg_[r] != main_seg, past, marked});
    };
    for (size_t r = 0; r < recs.size(); ++r) {
      const BulletRecord &rec = recs[r];
      const uint32_t d = r < p.draw_of.size() ? p.draw_of[r] : kNone;
      const bool held_back = r < p.held_back.size() && p.held_back[r];
      // Its bullet's age: the lists since its slot was given out or it could first hit, this one counted. Past the first
      // kHoldMost, a list in which it lies on the screen with no mark (held back, or no draw found) is counted, each
      // one: held_long.
      if (bullet_age_.size() < static_cast<size_t>(rec.slot) + 1) bullet_age_.resize(rec.slot + 1u, 0);
      uint16_t &age = bullet_age_[rec.slot];
      if (r < p.fresh.size() && p.fresh[r]) age = 0;
      if (!rec.can_hit()) {
        age = 0;
        if (d != kNone) ++harmless;
        continue;
      }
      if (age < 0xffff) ++age;
      const bool visible = rec.x >= 0 && rec.x < kW && rec.y >= 0 && rec.y < kH;
      if (visible && age > BulletPairing::kHoldMost && (held_back || d == kNone)) {
        ++held_long;
        if (unmarked_notes.size() < 200) {
          char line[160];
          std::snprintf(line, sizeof line, "%llu: slot %u kind %x at %.1f,%.1f cell %04x, in its list %u, %s",
                        static_cast<unsigned long long>(p.frame), rec.slot, rec.kind, rec.x, rec.y, rec.cell, age,
                        held_back ? "held back" : "no draw");
          unmarked_notes.push_back(line);
        }
      }
      if (!visible) {
        // Its place past an edge: not a bullet on the screen, but the finder marks its draw (BulletFinder::pair), so a
        // draw of it that reaches the screen is judged as every other.
        if (d != kNone && rec.framed) {
          const ibara::Cv1kBlitter::DrawRecord &dr = log[d];
          const int x = dr.dst_x - p.buffer_x, y = dr.dst_y - p.buffer_y;
          if (x + (dr.w & 0x1fff) + 1 > 0 && x < kW && y + (dr.h & 0x0fff) + 1 > 0 && y < kH) {
            if (!held_back) ++edge;
            take(r, rec, dr, true, !held_back);
          }
        }
        continue;
      }
      if (d == kNone && r < p.fresh.size() && p.fresh[r]) {
        ++unseen;  // made after the list: not in this picture
        continue;
      }
      ++on_screen;
      kinds[rec.kind] += 1;
      if (d == kNone) {
        ++missed_here;
        if (missed_notes.size() < 200) {
          char line[128];
          std::snprintf(line, sizeof line, "%llu: slot %u kind %x flags %08x at %.1f,%.1f cell %04x frame %d,%d %dx%d",
                        static_cast<unsigned long long>(p.frame), rec.slot, rec.kind, rec.flags, rec.x, rec.y,
                        rec.cell, rec.fx, rec.fy, rec.fw, rec.fh);
          missed_notes.push_back(line);
        }
        BulletMark mk;
        mk.x = static_cast<int16_t>(rec.x - 5);
        mk.y = static_cast<int16_t>(rec.y - 5);
        mk.w = mk.h = 10;
        pend.missed.push_back(mk);
        continue;
      }
      if (held_back) ++held;  // its draw not marked (BulletPairing::held_back): learned from, not judged
      if (rec.framed) take(r, rec, log[d], false, !held_back);
    }
    bullets += on_screen;
    paired += on_screen - missed_here;
    missed += missed_here;
    ambiguous += p.ambiguous;
    if (on_screen) ++lists_with_bullets;
    if (missed_here) ++lists_missed;
    if (on_screen > most) {
      most = on_screen;
      most_frame = p.frame;
    }
    if (picture) {
      bool want = false;
      if (missed_here && shots_missed_ < pictures_each) {
        ++shots_missed_;
        pend.what = "missed";
        want = true;
      }
      if (std::find(asked.begin(), asked.end(), p.frame) != asked.end()) {
        pend.what += std::string(pend.what.empty() ? "" : "-") + "asked";
        want = true;
      }
      if (on_screen > most_shot_ + most_shot_ / 5 + 4) {
        most_shot_ = on_screen;
        pend.most = true;
        want = true;
      }
      if (want) pending_.push_back(std::move(pend));
    }
  }
  // The pictures of lists now shown.
  for (size_t k = 0; k < pending_.size();) {
    Pending &pd = pending_[k];
    if (m.frame() > pd.frame && m.scroll_x() == pd.bx && m.scroll_y() == pd.by) {
      std::vector<uint32_t> pic = m.screen();
      if (pd.what.find("asked") != std::string::npos || pd.most) picture(pd.frame, "plain", pic);
      draw_bullet_marks(pic, m.video_ram(), finder.shown(), BulletLook{}, scratch_);
      const BulletLook red{BulletMarkStyle::kBox, 0xff2020, 1, 0};
      draw_bullet_marks(pic, m.video_ram(), pd.missed, red, scratch_);
      const BulletLook yellow{BulletMarkStyle::kBox, 0xffff00, 1, 0};
      draw_bullet_marks(pic, m.video_ram(), pd.doubtful, yellow, scratch_);
      if (!pd.what.empty()) picture(pd.frame, pd.what, pic);
      if (pd.most) picture(pd.frame, "most", pic);
      pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(k));
    } else if (m.frame() > pd.frame + 8) {
      pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(k));
    } else {
      ++k;
    }
  }
}

void BulletTally::finish() {
  // Where each page lies: a place (x, y less the row) its draws came from kSeen times or more is proposed; its area is
  // the page's pictures there (the column, as wide as the page's widest frame, and 256 rows give or take a frame). It is
  // learned when those draws were at kSeen places on the screen or more, or when kSeen bullets of the page or more
  // (told apart by slot and cell) were drawn from inside the area. Not kSeen draws alone: the pairs learned from are the
  // pairs judged, and a wrong draw taken for one still bullet frame after frame (a digit of the score under it, an item
  // lying there) is drawn at one place for one bullet, and would teach its own place. Either test alone judges real
  // bullets wrong: a kind the stretch fires once (Ibara's spear) is one bullet; a bullet standing still, or the glow
  // Pink Sweets draws where bullets appear (pieces from one picture for bullets of every page), is drawn at one place.
  std::map<uint32_t, std::map<std::pair<int, int>, std::set<uint32_t>>> seen;
  std::map<uint32_t, std::vector<const Pair *>> of_page;
  for (const Pair &q : pairs_) {
    seen[q.cell >> 8][{q.src_x, q.src_y - (q.cell & 0xff)}].insert(uint32_t{static_cast<uint16_t>(q.dst_x)} << 16 |
                                                                    static_cast<uint16_t>(q.dst_y));
    of_page[q.cell >> 8].push_back(&q);
  }
  std::map<uint32_t, std::map<std::pair<int, int>, uint32_t>> draws_at;
  for (const Pair &q : pairs_) draws_at[q.cell >> 8][{q.src_x, q.src_y - (q.cell & 0xff)}] += 1;
  checked = unknown = wrong = lists_wrong = off_run = off_run_wrong = edge_wrong = 0;
  wrong_frames.clear();
  wrong_notes.clear();
  pages.clear();
  std::map<uint32_t, uint16_t> widest, tallest;
  for (const Pair &q : pairs_) {
    widest[q.cell >> 8] = std::max(widest[q.cell >> 8], q.fw);
    tallest[q.cell >> 8] = std::max(tallest[q.cell >> 8], q.fh);
  }
  struct Area {
    int x0, y0, x1, y1;
    bool holds(const Pair &q) const {
      return q.src_x >= x0 && q.src_y >= y0 && q.src_x + q.w <= x1 && q.src_y + q.h <= y1;
    }
  };
  std::vector<Area> areas;
  for (const auto &[page, places] : draws_at)
    for (const auto &[at, n] : places) {
      if (n < kSeen) continue;
      const Area area{at.first, at.second - tallest[page], at.first + widest[page], at.second + 256 + tallest[page]};
      bool learn = seen[page][at].size() >= kSeen;
      if (!learn) {
        std::set<uint32_t> bullets_in;
        for (const Pair *q : of_page[page])
          if (area.holds(*q)) bullets_in.insert(uint32_t{q->slot} << 16 | q->cell);
        learn = bullets_in.size() >= kSeen;
      }
      if (learn) areas.push_back(area);
    }
  learned = areas.size();
  std::map<uint16_t, uint64_t> modes, wrong_modes;
  uint64_t last_wrong = ~uint64_t{0};
  for (const Pair &q : pairs_) {
    if (!q.marked) continue;  // held back: where the pages lie is learned from it, but it marks nothing
    modes[q.attr] += 1;
    if (areas.empty()) {
      ++unknown;
      continue;
    }
    // A draw from a bullet's picture, its own or another's (bullets on top of each other may swap draws: harmless).
    bool inside = false;
    for (const Area &a : areas)
      if (a.holds(q)) {
        inside = true;
        break;
      }
    ++checked;
    if (!inside) wrong_modes[q.attr] += 1;
    off_run += q.off_run;
    if (inside) continue;
    off_run_wrong += q.off_run;
    edge_wrong += q.edge;
    ++wrong;
    if (wrong_notes.size() < 256) {
      char line[128];
      std::snprintf(line, sizeof line, "%llu: slot %u%s cell %04x (%ux%u) drawn from %u,%u (%ux%u) attr %04x",
                    static_cast<unsigned long long>(q.frame), q.slot, q.edge ? " (past an edge)" : "", q.cell, q.fw,
                    q.fh, q.src_x, q.src_y, q.w, q.h, q.attr);
      wrong_notes.push_back(line);
    }
    if (q.frame != last_wrong) {
      ++lists_wrong;
      last_wrong = q.frame;
      if (wrong_frames.size() < 64) wrong_frames.push_back(q.frame);
    }
  }
  for (const auto &[a, n] : modes) {
    char line[96];
    std::snprintf(line, sizeof line, "attr %04x: %llu pairs, %llu wrongly taken", a, static_cast<unsigned long long>(n),
                  static_cast<unsigned long long>(wrong_modes.count(a) ? wrong_modes.at(a) : 0));
    pages.push_back(line);
  }
}

std::string BulletTally::summary() const {
  char s[1024];
  std::snprintf(s, sizeof s,
                "%llu frames, %llu lists (%llu with bullets, the most %u at frame %llu): %llu bullets that can hit on "
                "the screen, %llu paired (%llu of them held back, not marked yet), %llu MISSED (in %llu lists), %llu "
                "unmarked past their first %d lists, %llu new and not drawn yet; of the pairs marked %llu "
                "(%llu of bullets past an edge, drawn on the screen) %llu checked against the bullets' pictures in "
                "video RAM (%llu places learned), %llu WRONGLY TAKEN (in %llu lists), %llu unchecked; %llu "
                "ambiguous, %llu draws of bullets that cannot hit, %zu kinds",
                static_cast<unsigned long long>(frames), static_cast<unsigned long long>(lists),
                static_cast<unsigned long long>(lists_with_bullets), most, static_cast<unsigned long long>(most_frame),
                static_cast<unsigned long long>(bullets), static_cast<unsigned long long>(paired),
                static_cast<unsigned long long>(held), static_cast<unsigned long long>(missed),
                static_cast<unsigned long long>(lists_missed), static_cast<unsigned long long>(held_long),
                BulletPairing::kHoldMost, static_cast<unsigned long long>(unseen),
                static_cast<unsigned long long>(paired - held + edge),
                static_cast<unsigned long long>(edge), static_cast<unsigned long long>(checked),
                static_cast<unsigned long long>(learned),
                static_cast<unsigned long long>(wrong), static_cast<unsigned long long>(lists_wrong),
                static_cast<unsigned long long>(unknown),
                static_cast<unsigned long long>(ambiguous), static_cast<unsigned long long>(harmless), kinds.size());
  return s;
}

}  // namespace rg
