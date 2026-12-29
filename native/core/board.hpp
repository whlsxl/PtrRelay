#pragma once
#include "hub.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace uch::layout {
// Desktop UI coordinates are relative to the primary screen's top-left.
// The same transform is used for drawing, hit testing and drag translation.
struct Tile {
  std::string id;
  int row, number;
  double x, y, width, height;
  bool contains(double px, double py) const {
    return x <= px && px < x + width && y <= py && py < y + height;
  }
};
struct Board {
  std::vector<Tile> tiles;
  double scale = 1;
  std::string dragId;
  double startX = 0, startY = 0, dx = 0, dy = 0;
  int dragRow = -1;

  void cancel() {
    dragId.clear();
    dragRow = -1;
    dx = dy = 0;
  }
  bool dragging() const { return dragRow >= 0; }

  void fit(double width, double height, int w, int h) {
    if (dragging())
      return;
    tiles.clear();
    if (width <= 0 || height <= 0 || w <= 0 || h <= 0)
      return;
    tiles.push_back({"", -1, 0, 0, 0, double(w), double(h)});
    double left = 0, top = 0, right = w, bottom = h;
    for (int i = 0; i < hub_count(); ++i) {
      if (!hub_online(i) || !hub_enabled(i))
        continue;
      int side = hub_side(i), offset = hub_offset(i);
      double tw = hub_width(i), th = hub_height(i);
      double x = side == 0 ? -tw : side == 1 ? w : offset;
      double y = side == 2 ? -th : side == 3 ? h : offset;
      tiles.push_back({hub_id(i), i, hub_edge(i) + 1, x, y, tw, th});
      left = std::min(left, x);
      top = std::min(top, y);
      right = std::max(right, x + tw);
      bottom = std::max(bottom, y + th);
    }
    scale = std::min(width / (right - left + w * .5),
                     height / (bottom - top + h * .7));
    for (auto &t : tiles) {
      t.x = (t.x - (left + right) / 2) * scale + width / 2;
      t.y = (t.y - (top + bottom) / 2) * scale + height / 2;
      t.width *= scale;
      t.height *= scale;
    }
  }

  int begin(double x, double y) {
    cancel();
    for (auto &t : tiles) {
      if (t.row < 0 || !t.contains(x, y) || t.id != hub_id(t.row) ||
          !hub_online(t.row) || !hub_enabled(t.row))
        continue;
      dragId = t.id;
      startX = x;
      startY = y;
      dragRow = t.row;
      break;
    }
    return dragRow;
  }
  Tile preview(Tile t) const {
    if (dragging() && t.row == dragRow) {
      t.x += dx;
      t.y += dy;
    }
    return t;
  }
  bool finish(double deltaX, double deltaY) {
    int r = dragRow;
    bool valid = dragging() && dragId == hub_id(r) && hub_online(r) &&
                 hub_enabled(r) && !*hub_get("host");
    cancel();
    if (!valid)
      return false;
    if (std::hypot(deltaX, deltaY) < 3)
      return true;
    for (auto &t : tiles)
      if (t.row == r) {
        auto &host = tiles.front();
        return hub_drop(r, (t.x + t.width / 2 + deltaX - host.x) / scale,
                        (t.y + t.height / 2 + deltaY - host.y) / scale);
      }
    return false;
  }
};
} // namespace uch::layout
