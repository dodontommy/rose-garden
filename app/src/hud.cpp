#include "hud.h"

#include <algorithm>
#include <cstdlib>

namespace rg {
namespace {

// Work RAM's low bytes, one each 32-bit word, starting at byte `phase`; anything not printable becomes '|'.
std::string cells_of(const std::vector<uint8_t> &ram, size_t phase) {
  std::string cells;
  cells.reserve(ram.size() / 4);
  for (size_t a = phase; a < ram.size(); a += 4) {
    const unsigned char c = ram[a];
    cells.push_back(c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '|');
  }
  return cells;
}

// The number after `label` at `at` (spaces allowed between), or -1.
long long number_at(const std::string &s, size_t at, size_t label_len) {
  size_t i = at + label_len;
  while (i < s.size() && s[i] == ' ') ++i;
  if (i >= s.size() || s[i] < '0' || s[i] > '9') return -1;
  return std::strtoll(s.c_str() + i, nullptr, 10);
}

long long number_after(const std::string &near, std::string_view label) {
  const size_t p = near.find(label);
  return p == std::string::npos ? -1 : number_at(near, p, label.size());
}

std::string squeeze(const std::string &near) {
  std::string out;
  for (const char c : near)
    if (!(c == '|' && !out.empty() && out.back() == '|') && !(c == ' ' && !out.empty() && out.back() == ' '))
      out.push_back(c);
  return out;
}

bool stage_like(const std::string &t) {
  if (t.size() < 3 || t.find("CREDIT") != std::string::npos || t.find("COIN") != std::string::npos) return false;
  return std::all_of(t.begin(), t.end(), [](char c) { return (c >= 'A' && c <= 'Z') || c == ' '; });
}

}  // namespace

HudText read_hud(const std::vector<uint8_t> &ram, std::string_view stage) {
  HudText hud;
  for (size_t phase = 0; phase < 4 && !hud.found; ++phase) {
    const std::string cells = cells_of(ram, phase);
    const size_t at = cells.find(stage);
    if (at == std::string::npos) continue;
    hud.found = true;
    hud.stage = std::string(stage);
    const size_t lo = at > 400 ? at - 400 : 0, hi = std::min(cells.size(), at + 400);
    const std::string near = cells.substr(lo, hi - lo);
    hud.score1 = number_after(near, "1P");
    hud.top = number_after(near, "TOP");
    hud.credit = static_cast<int>(number_after(near, "CREDIT"));
    hud.around = squeeze(near);
  }
  return hud;
}

HudText find_hud(const std::vector<uint8_t> &ram) {
  HudText hud;
  for (size_t phase = 0; phase < 4 && !hud.found; ++phase) {
    const std::string cells = cells_of(ram, phase);
    for (size_t top = cells.find("TOP"); top != std::string::npos && !hud.found; top = cells.find("TOP", top + 3)) {
      const long long best = number_at(cells, top, 3);
      if (best < 0) continue;
      // The 1P score just before TOP.
      const size_t from = top > 64 ? top - 64 : 0;
      const size_t p1 = cells.rfind("1P", top);
      if (p1 == std::string::npos || p1 < from) continue;
      const long long score = number_at(cells, p1, 2);
      if (score < 0) continue;
      hud.found = true;
      hud.score1 = score;
      hud.top = best;
      // The stage's name: the nearest text of capitals before CREDIT (or before 1P when the credit line says
      // something else).
      const size_t win = p1 > 96 ? p1 - 96 : 0;
      size_t credit = cells.rfind("CREDIT", p1);
      if (credit != std::string::npos && credit >= win) hud.credit = static_cast<int>(number_at(cells, credit, 6));
      const size_t end = credit != std::string::npos && credit >= win ? credit : p1;
      const std::string before = cells.substr(win, end - win);
      size_t stop = before.size();
      while (stop > 0) {
        const size_t bar = before.rfind('|', stop - 1);
        const size_t start = bar == std::string::npos ? 0 : bar + 1;
        std::string token = before.substr(start, stop - start);
        while (!token.empty() && token.front() == ' ') token.erase(0, 1);
        // GUESS: the other player's message can follow the name in the next cells ("PORTTOWN  TO PLAY" was seen
        // while 2P's PUSH START blinked); the name ends at the first two spaces (findings.md).
        if (const size_t gap = token.find("  "); gap != std::string::npos) token.erase(gap);
        while (!token.empty() && token.back() == ' ') token.pop_back();
        if (stage_like(token)) {
          hud.stage = token;
          break;
        }
        if (bar == std::string::npos) break;
        stop = bar;
      }
      // Pink Sweets keeps the name and 2P's message in one text of 19 cells, the name in the first 8 and the message
      // in the last 11 with no gap between them where the message fills its cells ("ROSEBASEINSERT COIN",
      // "ROSEBASE 1 CREDIT  "; findings.md, "Pink Sweets in the program"). GUESS: every stage's name is in those 8.
      if (hud.stage.empty()) {
        const std::string all = cells.substr(win, p1 - win);
        for (size_t e = all.size(); e > 0 && hud.stage.empty();) {
          const size_t bar = all.rfind('|', e - 1);
          const size_t start = bar == std::string::npos ? 0 : bar + 1;
          if (e - start == 19) {
            std::string name = all.substr(start, 8);
            while (!name.empty() && name.back() == ' ') name.pop_back();
            if (stage_like(name)) hud.stage = name;
          }
          if (bar == std::string::npos) break;
          e = bar;
        }
      }
      const size_t lo = win, hi = std::min(cells.size(), top + 32);
      hud.around = squeeze(cells.substr(lo, hi - lo));
    }
  }
  // Ibara Kuro Black Label's play screen (findings.md, "Its play screen's text"): one text of the 1P score (9 cells),
  // the high score (10) and a message (11: INSERT COIN, 1 CREDIT, TO PLAY or blank), then the labels' text,
  // " PLAYER-1 ", "HIGH-<name>" and CREDIT with the credits (or the message's second line). No stage name is there.
  for (size_t phase = 0; phase < 4 && !hud.found; ++phase) {
    const std::string cells = cells_of(ram, phase);
    for (size_t p = cells.find("PLAYER-1"); p != std::string::npos && !hud.found; p = cells.find("PLAYER-1", p + 8)) {
      const size_t high = cells.find("HIGH-", p);
      if (p < 4 || high == std::string::npos || high > p + 16 || cells.compare(p - 3, 2, "||") != 0) continue;
      // The score line: the cells after the run of '|' before it, up to the "||" before the labels.
      const size_t end = p - 3;
      const size_t bar = cells.rfind('|', end - 1);
      const size_t start = bar == std::string::npos ? 0 : bar + 1;
      if (end - start != 30) continue;
      const std::string score = cells.substr(start, 9), best = cells.substr(start + 9, 10);
      auto number = [](const std::string &field) -> long long {
        size_t i = 0;
        while (i < field.size() && field[i] == ' ') ++i;
        if (i == field.size()) return -1;
        for (size_t j = i; j < field.size(); ++j)
          if (field[j] < '0' || field[j] > '9') return -1;
        return std::strtoll(field.c_str() + i, nullptr, 10);
      };
      const long long s = number(score), t = number(best);
      if (s < 0 || t < 0) continue;
      hud.found = true;
      hud.score1 = s;
      hud.top = t;
      const size_t labels_end = std::min(cells.size(), high + 24);
      const std::string labels = cells.substr(high, labels_end - high);
      hud.credit = static_cast<int>(number_after(labels, "CREDIT"));
      hud.around = squeeze(cells.substr(start, labels_end - start));
    }
  }
  return hud;
}

}  // namespace rg
