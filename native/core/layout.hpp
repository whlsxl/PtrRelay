#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace uch::layout {
// All rectangles use top-left, half-open logical coordinates. Supply effective
// scale factors from the OS, or calibrated px/unit for physical alignment.
struct Display {
  int pixelsX, pixelsY;
  double sx, sy, x, y;
  bool active = true;
  double right() const { return x + pixelsX / sx; }
  double bottom() const { return y + pixelsY / sy; }
  bool valid() const {
    return pixelsX > 0 && pixelsY > 0 && sx > 0 && sy > 0 &&
           std::isfinite(right()) && std::isfinite(bottom()) && right() > x &&
           bottom() > y;
  }
};
enum class Side { Left, Right, Top, Bottom };
struct Landing {
  size_t index;
  int x, y;
};
inline bool overlaps(const Display &a, const Display &b) {
  return std::max(a.x, b.x) < std::min(a.right(), b.right()) &&
         std::max(a.y, b.y) < std::min(a.bottom(), b.bottom());
}
// offset is the source pixel on the exit edge. Ambiguous routes fail closed.
inline std::optional<Landing> cross(const std::vector<Display> &screens,
                                    size_t from, Side side, int offset) {
  if (from >= screens.size())
    return {};
  const auto &a = screens[from];
  bool vertical = side == Side::Left || side == Side::Right;
  if (!a.active || !a.valid() || offset < 0 ||
      offset >= (vertical ? a.pixelsY : a.pixelsX))
    return {};
  double t = vertical ? a.y + offset / a.sy : a.x + offset / a.sx;
  std::optional<Landing> hit;
  for (size_t i = 0; i < screens.size(); ++i) {
    const auto &b = screens[i];
    if (i == from || !b.active || !b.valid() || overlaps(a, b))
      continue;
    double gap = side == Side::Left    ? a.x - b.right()
                 : side == Side::Right ? b.x - a.right()
                 : side == Side::Top   ? a.y - b.bottom()
                                       : b.y - a.bottom();
    if (std::abs(gap) > 1e-7 || t < (vertical ? b.y : b.x) ||
        t >= (vertical ? b.bottom() : b.right()))
      continue;
    if (hit)
      return {};
    auto pixel = [](double v, int n) {
      return int(std::clamp(std::floor(v + 1e-8), 0., double(n - 1)));
    };
    hit = Landing{i,
                  vertical ? (side == Side::Left ? b.pixelsX - 1 : 0)
                           : pixel((t - b.x) * b.sx, b.pixelsX),
                  vertical ? pixel((t - b.y) * b.sy, b.pixelsY)
                           : (side == Side::Top ? b.pixelsY - 1 : 0)};
  }
  return hit;
}
} // namespace uch::layout

namespace uch::layout {
// Synergy segments use integer percentages of the source and target edges.
struct Dock {
  int side, offset, width, height;
  bool enabled;
  int anchor = 0; // 0 = host, 1..N = other displays, -1 = missing.
};
struct Link {
  int side, start, end, targetStart, targetEnd;
  size_t to;
};
struct Arrangement {
  std::vector<Display> screens;
  std::vector<std::vector<Link>> routes;
  bool valid = true;
};
inline Display place(const Display &base, const Dock &d) {
  double x = d.side == 0   ? base.x - d.width
             : d.side == 1 ? base.right()
                           : base.x + d.offset;
  double y = d.side == 2   ? base.y - d.height
             : d.side == 3 ? base.bottom()
                           : base.y + d.offset;
  return {d.width, d.height, 1, 1, x, y, d.enabled && base.active};
}
inline Arrangement arrange(int w, int h, const std::vector<Dock> &docks) {
  Arrangement a;
  a.screens.push_back({w, h, 1, 1, 0, 0, true});
  for (auto &d : docks)
    a.screens.push_back({d.width, d.height, 1, 1, 0, 0, false});
  a.routes.resize(a.screens.size());
  // Resolve in at most N passes, independent of discovery order.
  for (size_t pass = 0; pass < docks.size(); ++pass) {
    bool changed = false;
    for (size_t i = 0; i < docks.size(); ++i) {
      auto &d = docks[i];
      if (!d.enabled || a.screens[i + 1].active || d.anchor < 0 ||
          size_t(d.anchor) >= a.screens.size() || !a.screens[d.anchor].active)
        continue;
      a.screens[i + 1] = place(a.screens[d.anchor], d);
      changed = true;
    }
    if (!changed)
      break;
  }

  auto pct = [](double n, int span) { return int(std::round(n * 100 / span)); };
  for (size_t i = 0; i < a.screens.size(); ++i) {
    auto &s = a.screens[i];
    if (!s.active)
      continue;
    if (!s.valid()) {
      a.valid = false;
      return a;
    }
    for (size_t j = 0; j < i; ++j) {
      auto &t = a.screens[j];
      if (!t.active)
        continue;
      if (overlaps(s, t)) {
        a.valid = false;
        return a;
      }
      int side = s.x == t.right()    ? 0
                 : s.right() == t.x  ? 1
                 : s.y == t.bottom() ? 2
                 : s.bottom() == t.y ? 3
                                     : -1;
      if (side < 0)
        continue;
      double u = side < 2 ? s.y : s.x, v = side < 2 ? t.y : t.x;
      int m = side < 2 ? s.pixelsY : s.pixelsX;
      int n = side < 2 ? t.pixelsY : t.pixelsX;
      double lo = std::max(u, v), hi = std::min(u + m, v + n);
      if (hi <= lo)
        continue;
      int p = pct(lo - u, m), q = pct(hi - u, m), r = pct(lo - v, n),
          z = pct(hi - v, n);
      if (p >= q || r >= z)
        continue;
      a.routes[i].push_back({side, p, q, r, z, j});
      a.routes[j].push_back({side ^ 1, r, z, p, q, i});
    }
  }
  for (size_t i = 0; i < docks.size(); ++i) {
    auto &d = docks[i];
    if (!a.screens[i + 1].active)
      continue;
    auto &links = a.routes[i + 1];
    if (std::none_of(links.begin(), links.end(), [&](const Link &l) {
          return l.to == size_t(d.anchor) && l.side == (d.side ^ 1);
        }))
      a.valid = false;
  }
  return a;
}
} // namespace uch::layout
