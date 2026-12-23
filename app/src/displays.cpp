#include "displays.h"

#include <algorithm>
#include <climits>
#include <cstdlib>

#include "strings.h"

namespace rg {
namespace {

class SystemScreens : public ScreenList {
 public:
  std::vector<ScreenInfo> read() const override {
    std::vector<ScreenInfo> out;
    int n = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    if (!ids) return out;
    const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    for (int i = 0; i < n; ++i) {
      ScreenInfo s;
      s.id = ids[i];
      if (const char *name = SDL_GetDisplayName(ids[i])) s.name = name;
      if (!SDL_GetDisplayBounds(ids[i], &s.bounds)) continue;
      if (!SDL_GetDisplayUsableBounds(ids[i], &s.usable)) s.usable = s.bounds;
      if (const SDL_DisplayMode *m = SDL_GetDesktopDisplayMode(ids[i])) {
        s.mode_w = m->w;
        s.mode_h = m->h;
        s.density = m->pixel_density > 0 ? m->pixel_density : 1.0f;
        s.refresh = m->refresh_rate;
      } else {
        s.mode_w = s.bounds.w;
        s.mode_h = s.bounds.h;
      }
      const float scale = SDL_GetDisplayContentScale(ids[i]);
      s.scale = scale > 0 ? scale : 1.0f;
      s.primary = ids[i] == primary;
      out.push_back(std::move(s));
    }
    SDL_free(ids);
    return out;
  }
  bool made_up() const override { return false; }
};

std::string shown_name(const std::string &name) { return name.empty() ? std::string(tr(S::kScreenUnnamed)) : name; }

}  // namespace

const ScreenList &system_screens() {
  static const SystemScreens list;
  return list;
}

std::vector<ScreenInfo> numbered_screens(const ScreenList &list) {
  std::vector<ScreenInfo> out = list.read();
  std::stable_sort(out.begin(), out.end(), [](const ScreenInfo &a, const ScreenInfo &b) {
    if (a.bounds.x != b.bounds.x) return a.bounds.x < b.bounds.x;
    return a.bounds.y < b.bounds.y;
  });
  return out;
}

int screen_toward(const std::vector<ScreenInfo> &screens, int from, int dx, int dy) {
  const int n = static_cast<int>(screens.size());
  if (n == 0) return -1;
  if (from < 0 || from >= n) return 0;
  // Middles at twice their coordinates, so they stay whole numbers.
  auto mid = [&](int i, long long &x, long long &y) {
    const SDL_Rect &b = screens[static_cast<size_t>(i)].bounds;
    x = 2LL * b.x + b.w;
    y = 2LL * b.y + b.h;
  };
  long long fx = 0, fy = 0;
  mid(from, fx, fy);
  int best = -1;
  long long best_key = LLONG_MAX;
  for (int i = 0; i < n; ++i) {
    if (i == from) continue;
    long long x = 0, y = 0;
    mid(i, x, y);
    const long long vx = x - fx, vy = y - fy;
    const long long along = vx * dx + vy * dy, across = std::llabs(vx * dy) + std::llabs(vy * dx);
    if (along <= 0) continue;
    const long long key = along + 2 * across;
    if (key < best_key) {
      best_key = key;
      best = i;
    }
  }
  if (best >= 0) return best;
  const int next = dx < 0 || dy < 0 ? from - 1 : from + 1;
  return next >= 0 && next < n ? next : -1;
}

int find_screen(const ScreenChoice &choice, const std::vector<ScreenInfo> &screens) {
  if (choice.automatic) return -1;
  std::vector<int> named;
  for (size_t i = 0; i < screens.size(); ++i)
    if (screens[i].name == choice.name) named.push_back(static_cast<int>(i));
  if (named.empty()) return -1;
  if (choice.same_name > 1 && static_cast<int>(named.size()) < choice.same_name) {
    // One of several alike is gone: the one at the place remembered, if it is there; else it is the one gone.
    for (const int i : named) {
      const ScreenInfo &s = screens[static_cast<size_t>(i)];
      if (s.bounds.x == choice.x && s.bounds.y == choice.y) return i;
    }
    return -1;
  }
  if (named.size() == 1) return named[0];
  // Several of that name: the one at the place remembered, else the nearest to it, the one of the size remembered
  // first.
  int best = -1;
  long long best_d = LLONG_MAX;
  for (const int i : named) {
    const ScreenInfo &s = screens[static_cast<size_t>(i)];
    const long long d = std::llabs(static_cast<long long>(s.bounds.x) - choice.x) +
                        std::llabs(static_cast<long long>(s.bounds.y) - choice.y);
    const bool same_size = s.pixel_w() == choice.w && s.pixel_h() == choice.h;
    const long long key = d * 2 + (same_size ? 0 : 1);
    if (key < best_d) {
      best_d = key;
      best = i;
    }
  }
  return best;
}

ScreenChoice choice_of(const ScreenInfo &s, const std::vector<ScreenInfo> &screens) {
  ScreenChoice c;
  for (const ScreenInfo &o : screens)
    if (o.name == s.name) ++c.same_name;
  if (c.same_name < 2) c.same_name = 0;  // alone of its name: nothing to tell apart (settings.toml leaves it out)
  c.automatic = false;
  c.name = s.name;
  c.w = s.pixel_w();
  c.h = s.pixel_h();
  c.x = s.bounds.x;
  c.y = s.bounds.y;
  return c;
}

std::string screen_label(int number, const ScreenInfo &s) {
  return format(tr(S::kScreenLabel), {std::to_string(number), shown_name(s.name), std::to_string(s.pixel_w()),
                                      std::to_string(s.pixel_h())});
}

std::string missing_label(const ScreenChoice &c) {
  return format(tr(S::kScreenMissing), {shown_name(c.name)});
}

std::string screen_log(int number, const ScreenInfo &s) {
  std::string t = std::to_string(number) + ": " + (s.name.empty() ? std::string("unnamed") : s.name) + ", " +
                  std::to_string(s.pixel_w()) + " x " + std::to_string(s.pixel_h()) + " at " +
                  std::to_string(s.bounds.x) + "," + std::to_string(s.bounds.y);
  if (s.scale != 1.0f) t += ", scaled " + std::to_string(static_cast<int>(s.scale * 100 + 0.5f)) + "%";
  if (s.refresh > 0) t += ", " + std::to_string(static_cast<int>(s.refresh + 0.5f)) + " Hz";
  return t;
}

SDL_Point window_size_for(const ScreenInfo &s) {
  const SDL_Rect &u = s.usable.w > 0 && s.usable.h > 0 ? s.usable : s.bounds;
  const int w = std::min(u.w, std::max(std::min(960, u.w), u.w * 3 / 4));
  const int h = std::min(u.h, std::max(std::min(540, u.h), u.h * 3 / 4));
  return {std::max(1, w), std::max(1, h)};
}

WindowAsk plan_window(WindowMode mode, const ScreenInfo &s, int number, SDL_Point cur) {
  WindowAsk a;
  a.mode = mode;
  a.display = s.id;
  a.number = number;
  if (mode == WindowMode::kWindowed) {
    const SDL_Rect &u = s.usable.w > 0 && s.usable.h > 0 ? s.usable : s.bounds;
    // The window's size now while it fits the screen (with room for its title bar), else a size that does.
    SDL_Point size = cur;
    if (size.x <= 0 || size.y <= 0 || size.x > u.w || size.y > u.h - 40) size = window_size_for(s);
    a.rect = {u.x + (u.w - size.x) / 2, u.y + (u.h - size.y) / 2, size.x, size.y};
  } else {
    a.rect = s.bounds;
  }
  if (mode == WindowMode::kExclusive) {
    a.mode_w = s.mode_w;
    a.mode_h = s.mode_h;
    a.refresh = s.refresh;
  }
  return a;
}

}  // namespace rg
