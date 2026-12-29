#include "hub.h"
#include "layout.hpp"
#include "protocol.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#define CHECK(x)                                                               \
  do {                                                                         \
    if (!(x))                                                                  \
      throw std::runtime_error(#x);                                            \
  } while (false)
int main() {
  using namespace uch;
  {
    using namespace layout;
    std::vector<Display> screens{{3840, 2160, 2, 2, 0, 0},
                                 {1080, 1200, 2.5, 2.5, 1920, 120},
                                 {1920, 1080, 1.5, 1.5, 1920, 600},
                                 {1200, 900, 1, 1, -100, -900}};
    auto right = cross(screens, 0, Side::Right, 640);
    CHECK(right && right->index == 1 && right->x == 0 && right->y == 500);
    auto back = cross(screens, 1, Side::Left, 500);
    CHECK(back && back->index == 0 && back->x == 3839 && back->y == 640);
    CHECK(!cross(screens, 0, Side::Right, 239));
    CHECK(cross(screens, 0, Side::Right, 1200).value().index == 2);
    CHECK(cross(screens, 0, Side::Top, 20).value().x == 110);
    CHECK(cross(screens, 3, Side::Bottom, 110).value().x == 20);
    CHECK(!cross(screens, 0, Side::Top, 2200));
    screens[2].active = false;
    CHECK(!cross(screens, 0, Side::Right, 1200));
    auto ranges = links(1920, 1080, {{1, 120, 432, 480, true},
                                     {1, 600, 1280, 720, true}});
    CHECK(ranges && ranges->at(0).start == 11 && ranges->at(0).end == 56);
    CHECK(ranges->at(1).start == 56 && ranges->at(1).targetEnd == 67);
    CHECK(!links(1920, 1080, {{1, 120, 432, 480, true}, {1, 599, 1280, 720, true}}));
    CHECK(!links(1920, 1080, {{1, 1080, 432, 480, true}}));
    CHECK(!links(1920, 1080, {{1, -120, 432, 480, true}, {2, 1820, 500, 400, true}}));
    screens[1].sx = 0;
    CHECK(!cross(screens, 0, Side::Right, 640));
  }
  Decoder decoder;
  std::vector<Bytes> packets;
  auto read = [&](const Bytes &b) { packets.push_back(b); };
  auto msg = frame("CALV");
  CHECK(decoder.feed(msg.substr(0, 2), read));
  CHECK(decoder.feed(msg.substr(2) + frame("COUT"), read));
  CHECK(packets.size() == 2 && packets[0] == "CALV" && packets[1] == "COUT");
  CHECK(!decoder.feed(bytes({255, 255, 255, 255}), read));
  auto payload = command(5, "中文🙂\n");
  CHECK(payload.substr(6) == "中文🙂\n" &&
        size_t(u16(payload, 2)) == payload.size() - 4);
  Input input;
  packets.clear();
  input.send = read;
  CHECK(!input.type("a中文") && packets.empty());
  CHECK(input.type("aa") && packets.size() == 4 && packets[0][3] == 4 &&
        packets[1][3] == 0);
  packets.clear();
  for (int i = 0; i < 4; i++)
    input.event("DMRM" + word(-1) + word(1), .25, false);
  CHECK(packets.size() == 1 && uint8_t(packets[0][2]) == 255);
  packets.clear();
  input.event("DMRM" + word(100) + word(-100), 3, false);
  CHECK(packets.size() == 3 && packets[2][2] == 46);
  bool pasted = false;
  input.paste = [&] { pasted = true; };
  input.event("DKDN" + word('v') + word(2), 1, false);
  CHECK(pasted);
  auto temp =
      std::filesystem::temp_directory_path() /
      ("uch-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  hub_init(".", temp.u8string().c_str());
  hub_ble("A", 1, nullptr);
  hub_ble("B", 1, nullptr);
  CHECK(hub_count() == 2 && hub_edge(0) != hub_edge(1));
  int old = hub_edge(1);
  hub_place(0, old);
  CHECK(hub_edge(0) == old && hub_edge(1) != old);
  CHECK(!hub_adjust(0, -1, 3, 1));
  CHECK(hub_adjust(0, 200, 300, 2.5));
  CHECK(hub_width(0) == 200 && hub_speed(1) == 1 && hub_speed(0) == 2.5);
  hub_display(1920, 1080);
  CHECK(hub_dock(0, 1, 0));
  CHECK(!hub_dock(1, 1, 299));
  CHECK(hub_dock(1, 1, 300));
  CHECK(hub_side(1) == 1 && hub_offset(1) == 300);
  CHECK(!hub_dock(1, 1, 1080));
  CHECK(hub_offset(1) == 300);
  hub_reset_layout();
  CHECK(hub_side(1) == hub_edge(1));
  hub_enable(1, 0);
  CHECK(!hub_enabled(1) && hub_enabled(0));
  hub_shutdown();
  std::filesystem::remove(temp / "settings");
  std::filesystem::remove(temp);
  std::cout << "Native protocol, HID and device tests passed\n";
}
