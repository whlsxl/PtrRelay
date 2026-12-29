#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>
namespace uch {
using Bytes = std::string;
inline Bytes bytes(std::initializer_list<int> seq) {
  Bytes b;
  for (auto v : seq)
    b += static_cast<char>(v);
  return b;
}
inline Bytes word(int n) { return bytes({n >> 8, n}); }
inline Bytes frame(const Bytes &b) {
  return word(int(b.size() >> 16)) + word(int(b.size())) + b;
}
inline int u16(const Bytes &b, size_t i) {
  return (uint8_t(b.at(i)) << 8) | uint8_t(b.at(i + 1));
}
inline Bytes command(int code, const Bytes &data) {
  return frame(bytes({code, 1}) + data);
}
inline const uint8_t descriptor[] = {
#include "descriptor.inc"
};
inline const char *edges[] = {"Left", "Right", "Top", "Bottom"};
struct Decoder {
  Bytes pending;
  bool feed(const Bytes &data,
            const std::function<void(const Bytes &)> &receive) {
    pending += data;
    size_t at = 0;
    while (pending.size() - at >= 4) {
      const size_t n = size_t(u16(pending, at)) * 65536 + u16(pending, at + 2);
      if (n < 4 || n > 1048576)
        return false;
      if (n + 4 > pending.size() - at)
        break;
      receive(pending.substr(at + 4, n));
      at += 4 + n;
    }
    pending.erase(0, at);
    return true;
  }
};
inline int key(int c, bool &shift) {
  if (c >= 'A' && c <= 'Z') {
    shift = true;
    return c - 'A' + 4;
  }
  if (c >= 'a' && c <= 'z')
    return c - 'a' + 4;
  static const Bytes plain = "1234567890\n\x1b\b\t -=[]\\#;'\x60,./";
  static const Bytes upper = "!@#$%^&*()     _+{}|~:\"~<>?";
  if (c < 128) {
    auto i = plain.find(char(c));
    if (i != Bytes::npos && c != '#')
      return 30 + int(i);
    i = upper.rfind(char(c));
    if (i != Bytes::npos) {
      shift = true;
      return 30 + int(i);
    }
  }
  static const std::map<int, int> special = {
      {0xef08, 42}, {0xef09, 43}, {0xef0d, 40}, {0xef1b, 41}, {0xefff, 76},
      {0xef50, 74}, {0xef51, 80}, {0xef52, 82}, {0xef53, 79}, {0xef54, 81},
      {0xef55, 75}, {0xef56, 78}, {0xef57, 77}};
  if (c >= 0xefbe && c <= 0xefc9)
    return 58 + c - 0xefbe;
  auto it = special.find(c);
  return it == special.end() ? 0 : it->second;
}
struct Input {
  int x = 0, y = 0, buttons = 0;
  double dx = 0, dy = 0;
  // Synergy on macOS may send key ID zero on release. Match the physical
  // button from key-down even if modifiers or keyboard layout changed.
  std::map<int, int> held;
  bool tapSpace = false;
  std::function<void(Bytes)> send;
  std::function<void()> paste;
  void keyboard(int mods) {
    Bytes report = bytes({1, mods, 0});
    for (const auto &entry : held)
      if (report.size() < 9)
        report += char(entry.second);
    report.resize(9);
    send(report);
  }
  void reset() {
    held.clear();
    buttons = 0;
    dx = dy = 0;
    keyboard(0);
    send(bytes({2, 0, 0, 0, 0}));
    send(bytes({3, 0, 0}));
  }
  bool type(const Bytes &text) {
    std::vector<Bytes> reports;
    for (unsigned char c : text) {
      bool shift = false;
      int k = key(c, shift);
      if (!k)
        return false;
      reports.push_back(bytes({1, shift ? 2 : 0, 0, k, 0, 0, 0, 0, 0}));
    }
    for (const auto &r : reports) {
      send(r);
      send(bytes({1, 0, 0, 0, 0, 0, 0, 0, 0}));
    }
    return true;
  }
  void event(const Bytes &b, double speed, bool invert) {
    auto op = b.substr(0, 4);
    if (op == "COUT") {
      reset();
      return;
    }
    if ((op == "DMDN" || op == "DMUP") && b.size() >= 5) {
      int mask = b[4] == 1 ? 1 : b[4] == 2 ? 4 : b[4] == 3 ? 2 : 0;
      if (op == "DMDN")
        buttons |= mask;
      else
        buttons &= ~mask;
      send(bytes({2, buttons, 0, 0, 0}));
      return;
    }
    if (b.size() < 8)
      return;
    int a = u16(b, 4), c = u16(b, 6);
    if (op == "CINN") {
      x = a;
      y = c;
      dx = dy = 0;
      return;
    }
    if (op == "DMMV" || op == "DMRM") {
      bool absolute = op == "DMMV";
      dx += (absolute ? a - x : int16_t(a)) * speed;
      dy += (absolute ? c - y : int16_t(c)) * speed;
      if (absolute) {
        x = a;
        y = c;
      }
      while (std::abs(dx) >= 1 || std::abs(dy) >= 1) {
        int mx = std::clamp(int(dx), -127, 127),
            my = std::clamp(int(dy), -127, 127);
        dx -= mx;
        dy -= my;
        send(bytes({2, buttons, mx, my, 0}));
      }
    } else if (op == "DMWM") {
      int wheel = int16_t(c ? c : a);
      if (wheel)
        send(bytes(
            {2, buttons, 0, 0, (wheel > 0 ? -1 : 1) * (invert ? -1 : 1)}));
    } else if (op == "DKRP" && tapSpace && a == ' ') {
      // Repeat only when the desktop explicitly requests it.
      event("DKDN" + b.substr(4, 4), speed, invert);
    } else if (op == "DKDN" || op == "DKUP") {
      bool down = op == "DKDN", shift = false;
      if (a == 57519 || a == 57518 || a == 57523) {
        send(bytes({3,
                    down ? (a == 57519   ? 233
                            : a == 57518 ? 234
                                         : 205)
                         : 0,
                    0}));
        return;
      }
      int k = key(a, shift);
      if (down && k == 25 && (c == 2 || c == 16) && paste) {
        paste();
        return;
      }
      int button = b.size() >= 10 ? u16(b, 8) : 0;
      int id = button ? button : -k;
      if (down && k)
        held[id] = k;
      else
        held.erase(id);
      int mods = ((c & 2) ? 1 : 0) | ((c & 1) || shift ? 2 : 0) | (c & 4) |
                 ((c & 16) ? 8 : 0);
      keyboard(mods);
      // An IME can consume key-up during candidate selection. Never leave
      // space held on the tablet waiting for a second network packet.
      if (tapSpace && down && k == 44) {
        held.erase(id);
        keyboard(mods);
      }
    }
  }
};
} // namespace uch
