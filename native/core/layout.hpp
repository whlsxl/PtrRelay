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
    hit = Landing{i, vertical ? (side == Side::Left ? b.pixelsX - 1 : 0)
                              : pixel((t - b.x) * b.sx, b.pixelsX),
                  vertical ? pixel((t - b.y) * b.sy, b.pixelsY)
                           : (side == Side::Top ? b.pixelsY - 1 : 0)};
  }
  return hit;
}
} // namespace uch::layout
