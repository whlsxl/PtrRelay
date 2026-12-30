#include "hub.h"
#include "io.hpp"
#include "layout.hpp"
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <libusb.h>
#include <set>
#include <sstream>
namespace {
using namespace uch;
namespace fs = std::filesystem;
string base, dir, logs, adb = "adb";
std::map<string, string> prefs = {{"mode", "UHID"},
                                  {"port", "24800"},
                                  {"uhid", "9945"},
                                  {"autoUSB", "1"},
                                  {"lock", "Control+Alt+L"}};
bool running = false, scanning = false, usbOK = false;
Child *server = nullptr;
int hostWidth = 0, hostHeight = 0;
bool reloading = false;
string currentLinks;
void startServer();
TCP *listener = nullptr;
uint64_t nextScan = 0, nextLayoutCheck = 0, serverStarted = 0;
int epoch = 0;
const char *(*clipboard)() = nullptr;
void (*asyncClipboard)(const char *) = nullptr;
void note(string msg) { logs = std::move(msg) + "\n" + logs.substr(0, 8192); }
void persist() {
  std::ofstream f(fs::u8path(dir + "/settings"));
  for (auto &it : prefs)
    f << std::quoted(it.first) << ' ' << std::quoted(it.second) << '\n';
}
int number(string key, int fallback, int low, int high) {
  try {
    return std::clamp(std::stoi(prefs.at(key)), low, high);
  } catch (...) {
    return fallback;
  }
}
void (*receiveClip)(const char *) = nullptr;
struct Device;
Device *focused = nullptr;
#if defined(__APPLE__) && !defined(PTRRELAY_TEST_ADB)
constexpr bool nativeHost = true;
#else
constexpr bool nativeHost = false;
#endif
bool direct() { return nativeHost && prefs["host"].empty(); }
struct Device {
  bool syncing = false, literal = false;
  bool aligned = false;
  uint64_t pingAt = 0, lastReply = 0;
  bool heartbeat = false;
  int edgeMask = 0;
  uint64_t nextEdge = 0;
  Bytes lastMove;
  void flushMove() {
    if (!lastMove.empty()) {
      input.event(lastMove, direct() ? 1.0 : speed, false);
      if (direct() && phone && !input.buttons) {
        int x = u16(lastMove, 4), y = u16(lastMove, 6);
        int mask = (x == 0 ? 1 : x == width-1 ? 2 : 0) |
                   (y == 0 ? 4 : y == height-1 ? 8 : 0);
        // A busy Android reader may stop the first correction for queued
        // input. Retry only while new motion still points at this boundary.
        if ((mask & ~edgeMask) || (mask && now() >= nextEdge)) {
          phone->send(command(10, word(x) + word(y) + word(width) + word(height)));
          nextEdge = now() + 50;
        }
        edgeMask = mask;
      }
      lastMove.clear();
    }
  }
  string pendingText;
  uint64_t flushAt = 0;
  void sync(bool on) {
    if (phone && syncing != on)
      phone->send(command(6, bytes({on ? 1 : 0})));
    syncing = on;
  }
  void flushText() {
    if (!pendingText.empty() && !pasting && ready && phone) {
      text(pendingText);
      pendingText.clear();
    }
  }
  bool compose(const Bytes &b) {
    if (!literal || !phone || b.size() < 8)
      return false;
    int ch = u16(b, 4), mods = u16(b, 6);
    if (b.compare(0, 4, "DKDN") != 0 || (mods & (2 | 4 | 16 | 32)))
      return false;
    if (ch == 0xef08 && !pendingText.empty()) {
      pendingText.pop_back();
      return true;
    }
    if (ch < 32 || ch > 126 || pendingText.size() >= 65536)
      return false;
    if ((mods & 1) && ch >= 'a' && ch <= 'z')
      ch -= 32;
    pendingText += char(ch);
    flushAt = now() + 160;
    return true;
  }
  string transport, ticket, backup;
  bool wired = false;
  string id, name, state = "等待设备", error;
  int edge = 0, width = 800, height = 800, delay = 1;
  int side = -1, offset = 0, mm = 0;
  string anchor;
  string pixels;
  bool manualSize = false;
  double speed = 1;
  bool enabled = true, ready = false, online = false, opening = false;
  uint64_t retry = 0, deadline = 0, attempt = 0, pasting = 0;
  int failures = 0;
  uint64_t adbRetry = 0;
  TCP *peer = nullptr, *phone = nullptr;
  libusb_device_handle *usb = nullptr;
  void (*ble)(const char *, const uint8_t *, int) = nullptr;
  Input input;
  Decoder decoder;
  void fail(string msg) {
    error = msg;
    note(id + " · " + msg);
  }
  void report(const Bytes &b) {
    if (phone)
      phone->send(command(2, b));
    else if (ble)
      ble(backup.empty() ? id.c_str() : backup.c_str(), (const uint8_t *)b.data(), int(b.size()));
    else if (usb && libusb_control_transfer(usb, 0x40, 57, 0, 0,
                                            (unsigned char *)b.data(),
                                            uint16_t(b.size()), 100) < 0)
      error = "USB 写入失败";
  }
  int text(const Bytes &s) {
    if (!ready || s.empty() || s.size() > 65536 || pasting) {
      fail("请检查连接、文本长度或等待上次发送完成");
      return 0;
    }
    error.clear();
    if (phone) {
      input.reset();
      phone->send(command(5, s));
      pasting = now() + 8000;
      return 1;
    }
    if (!input.type(s)) {
      fail("此文本需要 Android UHID");
      return 0;
    }
    return 1;
  }
  void stop() {
    if (focused == this) focused = nullptr;
    lastMove.clear();
    pendingText.clear();
    if (ready)
      input.reset();
    ready = false;
    if (peer) {
      peer->lost = nullptr;
      peer->close();
      peer = nullptr;
    }
    deadline = retry = 0;
    delay = 1;
    decoder.pending.clear();
  }
  void detach() {
    sync(false);
    heartbeat = input.tapSpace = false;
    literal = false;
    aligned = false;
    stop();
    online = false;
    opening = false;
    pasting = 0;
    if (phone) {
      phone->lost = nullptr;
      phone->close();
      phone = nullptr;
    }
    if (usb) {
      libusb_control_transfer(usb, 0x40, 55, 0, 0, nullptr, 0, 100);
      libusb_close(usb);
      usb = nullptr;
    }
    if (!running || backup.empty()) {
      ble = nullptr;
      backup.clear();
    } else if (ble) {
      online = true;
    }
    state = "离线";
    error.clear();
  }
  void packet(const Bytes &b) {
    if (!peer)
      return;
    auto op = b.substr(0, 4);
    if (b.compare(0, 7, "Synergy") == 0 || b.compare(0, 7, "Barrier") == 0) {
      string name = prefs["host"].empty() || prefs["name"].empty()
                        ? edges[edge]
                        : prefs["name"];
      peer->send(frame(b.substr(0, 7) + word(1) + word(6) + frame(name)));
    } else if (op == "QINF") {
      peer->send(frame("DINF" + word(0) + word(0) + word(width) + word(height) +
                       word(0) + word(0) + word(0)));
    } else if (op == "CALV")
      peer->send(frame("CALV"));
    else if (op == "DSOP" || op == "CIAK") {
      ready = true;
      delay = 1;
      state = "已连接";
      deadline = 0;
    } else if (op == "CBYE" || op[0] == 'E')
      peer->close();
    else if (ready) {
      deliver(b);
    }
  }
  void deliver(const Bytes &b) {
    auto op = b.substr(0, 4);
    // Keep only the newest absolute position per event-loop turn.
    // A button/key boundary always flushes the preceding motion first.
    if (phone && op == "DMMV" && b.size() >= 8 && !input.buttons) {
      lastMove = b;
      return;
    }
    flushMove();
    if (literal && op == "DKRP")
      return;
    if (compose(b))
      return;
    if (op == "COUT" || op == "DMDN" || op == "DKDN") {
      flushText();
      pendingText.clear();
    }
    if (op == "CINN" && phone && b.size() >= 8 && !input.buttons) {
      aligned = false;
      edgeMask = 0;
      int x = std::min(width - 1, u16(b, 4)),
          y = std::min(height - 1, u16(b, 6));
      // Snap the crossed axis, retaining the coordinate along the seam.
      // An explicit edge takes precedence over the saved dock on chained
      // layouts.
      if (prefs["host"].empty() && x > 0 && x < width - 1 && y > 0 &&
          y < height - 1) {
        int face = side < 0 ? edge : side;
        if (face < 2)
          x = face == 0 ? width - 1 : 0;
        else
          y = face == 2 ? height - 1 : 0;
      }
      phone->send(command(8, word(x) + word(y) + word(width) + word(height)));
    }
    input.event(b, direct() && phone ? 1.0 : speed, prefs["invert"] == "1");
    // Only for a verified tablet reporting its display. Bias the relative
    // pointer toward the entry edge, without changing the logical position.
    if (direct() && op == "CINN" && ble && !phone && !pixels.empty() && !input.buttons) {
      int dx = input.x == 0 ? -127 : input.x == width - 1 ? 127 : 0;
      int dy = input.y == 0 ? -127 : input.y == height - 1 ? 127 : 0;
      if (dx || dy) input.event("DMRM" + word(dx * 6) + word(dy * 6), 1.0, false);
    }
  }
  void tick() {
    flushMove();
    if (phone && heartbeat) {
      if (now() - lastReply > (direct() ? 1200 : 8500)) {
        phone->close();
        return;
      }
      if (now() >= pingAt) {
        pingAt = now() + (direct() ? 250 : 2000);
        phone->send(command(9, direct() ? bytes({1}) : Bytes{}));
      }
    }
    if (now() >= flushAt)
      flushText();
    if (pasting && now() > pasting) {
      pasting = 0;
      fail("粘贴超时");
      if (phone)
        phone->close();
    }
    if (!online || !enabled || !running)
      return;
    if (direct()) {
      ready = phone ? heartbeat : (usb || ble);
      state = ready ? "已连接" : "等待心跳";
      if (ready && (phone || ble))
        state += phone ? (wired ? " · USB" : " · Wi-Fi") : " · 蓝牙 HID";
      if (ready) state += pixels;
      return;
    }
    if (peer) {
      if (deadline && now() > deadline)
        peer->close();
      return;
    }
    if (now() < retry)
      return;
    state = "连接中";
    deadline = now() + 10000;
    decoder.pending.clear();
    peer = new TCP;
    peer->lost = [this] {
      peer = nullptr;
      lastMove.clear();
      pendingText.clear();
      if (ready)
        input.reset();
      ready = false;
      state = std::to_string(delay) + " 秒后重连";
      retry = now() + delay * 1000;
      delay = std::min(16, delay * 2);
    };
    peer->receive = [this](const string &b) {
      if (!decoder.feed(b, [this](const Bytes &msg) { packet(msg); }) && peer)
        peer->close();
    };
    bool local = prefs["host"].empty();
    peer->connect(local ? "127.0.0.1" : prefs["host"],
                  local ? 25800 : number("port", 24800, 1, 65535));
  }
  void save() {
    prefs[id + ".anchor"] = anchor;
    prefs[id + ".mm"] = std::to_string(mm);
    prefs[id + ".side"] = std::to_string(side);
    prefs[id + ".offset"] = std::to_string(offset);
    prefs[id + ".manual"] = manualSize ? "1" : "0";
    prefs[id + ".dir"] = std::to_string(edge);
    prefs[id + ".on"] = enabled ? "1" : "0";
    prefs[id + ".w"] = std::to_string(width);
    prefs[id + ".h"] = std::to_string(height);
    prefs[id + ".speed"] = std::to_string(int(std::round(speed * 100)));
    persist();
  }
};
std::vector<std::unique_ptr<Device>> devices;
Device *find(const string &id) {
  for (auto &d : devices)
    if (d->id == id)
      return d.get();
  return nullptr;
}
Device *add(string id) {
  if (auto d = find(id))
    return d;
  if (devices.size() >= 4) {
    auto it = std::find_if(devices.begin(), devices.end(),
                           [](auto &d) { return !d->online && !d->opening; });
    if (it == devices.end()) {
      note("四个位置均已使用");
      return nullptr;
    }
    devices.erase(it);
  }
  auto d = std::make_unique<Device>();
  d->id = id;
  d->edge = number(id + ".dir", 0, 0, 3);
  while (std::any_of(devices.begin(), devices.end(),
                     [&](auto &other) { return other->edge == d->edge; }))
    d->edge = (d->edge + 1) % 4;
  d->enabled = number(id + ".on", 1, 0, 1);
  d->speed = number(id + ".speed", 100, 25, 300) / 100.;
  d->anchor = prefs[id + ".anchor"];
  d->mm = number(id + ".mm", 0, 0, 5000);
  d->side = number(id + ".side", -1, -1, 3);
  d->offset = number(id + ".offset", 0, -32767, 32767);
  d->manualSize = number(id + ".manual", 0, 0, 1);
  d->width = number(id + ".w", 800, 1, 32767);
  d->height = number(id + ".h", 800, 1, 32767);
  auto p = d.get();
  p->input.send = [p](Bytes b) { p->report(b); };
  p->input.paste = [p] {
    if (asyncClipboard) {
      asyncClipboard(p->id.c_str());
      return;
    }
    if (clipboard) {
      auto text = clipboard();
      if (text)
        p->text(text);
    }
  };
  devices.push_back(std::move(d));
  return p;
}
Bytes mapBytes() { return Bytes((const char *)descriptor, sizeof descriptor); }
std::map<TCP *, uint64_t> pending;
void acceptPhone(uv_stream_t *serverSocket, int rc) {
  if (rc < 0)
    return;
  auto s = new TCP;
  if (uv_accept(serverSocket, (uv_stream_t *)&s->socket) < 0) {
    s->close();
    return;
  }
  pending[s] = now() + 5000;
  s->lost = [s] {
    pending.erase(s);
    for (auto &d : devices)
      if (d->phone == s) {
        d->phone = nullptr;
        d->detach();
        nextScan = now() + 250;
      }
  };
  s->receive = [s, data = string(),
                id = string()](const string &chunk) mutable {
    data += chunk;
    if (data.size() > 155000) {
      s->close();
      return;
    }
    size_t nl;
    while ((nl = data.find('\n')) != string::npos) {
      auto line = data.substr(0, nl);
      data.erase(0, nl + 1);
      if (id.empty()) {
        if (line.rfind("device_id:", 0) != 0) {
          s->close();
          return;
        }
        auto tag = line.substr(10);
        id = "ADB " + tag;
        if (prefs["mode"] == "Auto") {
          id.clear();
          for (auto &entry : devices)
            if (!tag.empty() && entry->ticket == tag) id = entry->id;
        }
        auto d = find(id);
        if (!d || !d->opening || d->phone) {
          s->close();
          return;
        }
        if (d->ble) d->stop();
        d->phone = s;
        d->pingAt = 0;
        d->input.tapSpace = true;
        d->failures = 0;
        d->adbRetry = 0;
        pending.erase(s);
        d->opening = false;
        d->online = true;
        d->error.clear();
        s->send(command(1, mapBytes()));
      } else if (auto d = find(id)) {
        if (line == "pong") {
          d->heartbeat = true;
          d->lastReply = now();
        } else if (line.rfind("display:", 0) == 0) {
          int w, h, dpi;
          std::istringstream dims(line.substr(8));
          if ((dims >> w >> h >> dpi) && w > 0 && h > 0 && w <= 32767 &&
              h <= 32767 && dpi >= 80 && dpi <= 1280) {
            d->pixels = " · " + std::to_string(w) + "×" + std::to_string(h);
            if (d->manualSize)
              continue;
            auto logical = [dpi](int px) {
              return std::clamp(int(std::round(px * 160.0 / dpi)), 1, 32767);
            };
            if (d->width != logical(w) || d->height != logical(h)) {
              d->stop();
              d->width = logical(w);
              d->height = logical(h);
              d->save();
            }
          }
        } else if (line == "cursor:ok" || line == "cursor:relative") {
          d->aligned = line == "cursor:ok";
        } else if (line.rfind("clip:", 0) == 0) {
          if (d->phone == s && d->syncing && d->enabled && receiveClip &&
              line.size() > 5 && line.size() <= 87389)
            receiveClip(line.c_str() + 5);
        } else if (line == "clip-error") {
          d->sync(false);
          d->fail("剪贴板权限不可用，同步已停止");
        } else if (line == "paste:ok") {
          d->pasting = 0;
          note("已请求 Android 粘贴");
        } else if (line == "paste:error") {
          d->pasting = 0;
          d->fail("系统拒绝剪贴板或粘贴");
        } else
          d->fail("无法识别 Android 回复");
      }
    }
  };
  s->read();
}
int uhidPort() { return number("uhid", 9945, 1, 65535); }
bool listenPhone() {
  if (listener)
    return true;
  listener = new TCP;
  sockaddr_in addr{};
  uv_ip4_addr("127.0.0.1", uhidPort(), &addr);
  if (uv_tcp_bind(&listener->socket, (sockaddr *)&addr, 0) < 0 ||
      uv_listen((uv_stream_t *)&listener->socket, 8, acceptPhone) < 0) {
    listener->close();
    listener = nullptr;
    note("UHID 本地端口不可用");
    return false;
  }
  return true;
}
void setupADB(string serial, int step, int generation) {
  if (epoch != generation)
    return;
  auto d = find("ADB " + serial);
  if (!d || !d->opening)
    return;
  string jar = "PtrRelay.jar";
  std::vector<string> args = {adb, "-s", d->transport.empty() ? serial : d->transport};
  if (step == -1)
    args.insert(args.end(),
                {"shell", "settings", "get", "global", "device_name"});
  if (step == 0)
    args.insert(args.end(), {"push", base + "/" + jar, "/data/local/tmp/"});
  if (step == 1)
    args.insert(args.end(), {"reverse", "localabstract:ptrrelay",
                             "tcp:" + std::to_string(uhidPort())});
  if (step == 2)
    args.insert(args.end(), {"shell", "CLASSPATH=/data/local/tmp/" + jar,
                             "app_process", "/", "PtrRelay", d->ticket.empty() ? serial : d->ticket});
  Child::start(args, [serial, step, generation,
                      token = d->attempt](int status, string output) {
    if (generation != epoch)
      return;
    auto d = find("ADB " + serial);
    if (!d || !d->opening || d->attempt != token)
      return;
    if (step == -1) {
      auto end = output.find_first_of("\r\n");
      if (end != string::npos)
        output.resize(end);
      if (!status && !output.empty() && output != "null" &&
          output.size() < 256 &&
          std::none_of(output.begin(), output.end(),
                       [](unsigned char c) { return c < 32; }))
        d->name = output;
      setupADB(serial, 0, generation);
      return;
    }
    if (status || step == 2) {
      d->opening = false;
      d->adbRetry = now() + (1000u << std::min(d->failures++, 4));
      nextScan = std::min(nextScan, d->adbRetry);
      if (!d->ble) d->fail("ADB 服务启动失败，将自动重试");
    } else
      setupADB(serial, step + 1, generation);
  });
}
void scanADB() {
  if (!fs::is_regular_file(fs::u8path(base + "/PtrRelay.jar"))) {
    if (logs.find("缺少 Android 服务") == string::npos)
      note("缺少 Android 服务，请配置 runtime 或切换到 AOA");
    return;
  }
  if (scanning || !listenPhone())
    return;
  scanning = true;
  Child::start({adb, "devices", "-l"}, [generation = epoch](int status,
                                                            string out) {
    if (generation != epoch)
      return;
    scanning = false;
    if (status) {
      note("ADB 不可用，请检查 platform-tools");
      return;
    }
    std::istringstream rows(out);
    string line;
    std::set<string> seen;
    while (std::getline(rows, line)) {
      // devices -l pads the serial with spaces, while devices uses a tab.
      std::istringstream row(line);
      string serial, state;
      if (!(row >> serial >> state) ||
          (state != "device" && state != "offline" && state != "unauthorized"))
        continue;
      if (serial.empty() || serial.find_first_not_of(
                                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRST"
                                "UVWXYZ0123456789._:-[]%") != string::npos)
        continue;
#ifndef PTRRELAY_TEST_ADB
      if (auto only = getenv("PTRRELAY_SERIAL");
          only && *only && serial != only)
        continue;
#endif
      auto id = "ADB " + serial;
      seen.insert(id);
      auto d = add(id);
      if (!d)
        continue;
      d->wired = serial.find(':') == string::npos &&
                 serial.find("_adb-tls-connect") == string::npos;
      if (d->name.empty()) {
        string field;
        while (row >> field)
          if (field.rfind("model:", 0) == 0) {
            d->name = field.substr(6);
            std::replace(d->name.begin(), d->name.end(), '_', ' ');
          }
      }
      if (state != "device") {
        d->detach();
        d->state = state == "unauthorized" ? "请在手机上授权调试" : "离线";
        continue;
      }
      if (!d->phone && d->enabled && now() >= d->adbRetry &&
          (!d->opening || now() > d->attempt)) {
        d->state = "启动 Android 服务";
        d->error.clear();
        d->opening = true;
        d->attempt = now() + 15000;
        setupADB(serial, -1, generation);
      }
    }
    for (auto &d : devices)
      if (d->id.rfind("ADB ", 0) == 0 && !seen.count(d->id))
        d->detach();
  });
}
void scanUSB() {
  if (!usbOK) {
    note("libusb 初始化失败");
    return;
  }
  libusb_device **list = nullptr;
  auto count = libusb_get_device_list(nullptr, &list);
  if (count < 0) {
    note("读取 USB 设备失败");
    return;
  }
  std::set<libusb_device *> seen;
  for (int i = 0; i < count; i++) {
    auto dev = list[i];
    seen.insert(dev);
    if (std::any_of(devices.begin(), devices.end(), [dev](auto &d) {
          return d->usb && libusb_get_device(d->usb) == dev;
        }))
      continue;
    libusb_device_descriptor desc{};
    if (libusb_get_device_descriptor(dev, &desc) ||
        desc.bDeviceClass == LIBUSB_CLASS_HUB)
      continue;
    libusb_device_handle *h = nullptr;
    if (libusb_open(dev, &h))
      continue;
    unsigned char buf[256]{};
    // Check Android accessory protocol version before registering an HID.
    if (libusb_control_transfer(h, 0xc0, 51, 0, 0, buf, 2, 100) != 2 ||
        buf[0] < 2) {
      libusb_close(h);
      continue;
    }
    string id = "USB " + std::to_string(desc.idVendor) + "-" +
                std::to_string(desc.idProduct) + "-";
    if (desc.iSerialNumber &&
        libusb_get_string_descriptor_ascii(h, desc.iSerialNumber, buf, 255) > 0)
      id += (char *)buf;
    else
      id += std::to_string(libusb_get_bus_number(dev)) + "." +
            std::to_string(libusb_get_device_address(dev));
    auto d = add(id);
    if (!d || d->usb || !d->enabled) {
      libusb_close(h);
      continue;
    }
    auto map = mapBytes();
    bool ok = libusb_control_transfer(h, 0x40, 54, 0, uint16_t(map.size()),
                                      nullptr, 0, 500) == 0;
    for (size_t off = 0; ok && off < map.size();) {
      int n = int(std::min<size_t>(std::clamp<int>(desc.bMaxPacketSize0, 1, 64),
                                   map.size() - off));
      ok = libusb_control_transfer(h, 0x40, 56, 0, uint16_t(off),
                                   (unsigned char *)map.data() + off, n,
                                   500) == n;
      off += n;
    }
    if (!ok) {
      libusb_close(h);
      d->fail("无法注册 USB 键鼠");
      continue;
    }
    d->usb = h;
    d->online = true;
    d->error.clear();
  }
  for (auto &d : devices)
    if (d->usb && !seen.count(libusb_get_device(d->usb)))
      d->detach();
  libusb_free_device_list(list, 1);
}
std::vector<layout::Dock> docks() {
  std::vector<layout::Dock> result;
  for (auto &d : devices) {
    int side = d->side < 0 ? d->edge : d->side;
    int w = d->width, h = d->height;
    int hostMM = hub_mm(-1);
    if (d->mm > 0 && hostMM > 0 && hostWidth) {
      double ratio = double(std::max(hostWidth, hostHeight)) * d->mm /
                     (double(hostMM) * std::max(w, h));
      w = std::clamp(int(std::round(w * ratio)), 1, 32767);
      h = std::clamp(int(std::round(h * ratio)), 1, 32767);
    }
    int offset = d->side < 0 ? (side < 2 ? hostHeight - h : hostWidth - w) / 2
                             : d->offset;
    int parent = d->anchor.empty() ? 0 : -1;
    if (parent < 0)
      for (size_t i = 0; i < devices.size(); ++i)
        if (devices[i]->id == d->anchor)
          parent = int(i + 1);
    result.push_back({side, offset, w, h, d->online && d->enabled, parent});
  }
  return result;
}
string routing() {
  std::ostringstream f;
  const char *dirNames[] = {"left", "right", "up", "down"};
  if (!hostWidth) {
    for (int i = 0; i < 4; ++i)
      f << "    " << dirNames[i] << " = " << edges[i] << "\n";
    for (int i = 0; i < 4; ++i)
      f << "  " << edges[i] << ":\n    " << dirNames[i ^ 1] << " = PtrRelay\n";
    return f.str();
  }
  auto a = layout::arrange(hostWidth, hostHeight, docks());
  if (!a.valid)
    return "";
  auto name = [](size_t i) {
    return i ? edges[devices[i - 1]->edge] : "PtrRelay";
  };
  for (size_t i = 0; i < a.routes.size(); ++i) {
    if (i && !a.routes[i].empty())
      f << "  " << name(i) << ":\n";
    for (auto &l : a.routes[i])
      f << "    " << dirNames[l.side] << "(" << l.start << "," << l.end
        << ") = " << name(l.to) << "(" << l.targetStart << "," << l.targetEnd
        << ")\n";
  }
  return f.str();
}
void config() {
  std::ofstream f(fs::u8path(dir + "/synergy.conf"));
  f << "section: screens\n  PtrRelay:\n";
  for (auto e : edges)
    f << "  " << e << ":\n";
  f << "end\nsection: links\n  PtrRelay:\n";
  currentLinks = routing();
  f << currentLinks;
  f << "end\nsection: options\n  clipboardSharing = false\n  "
       "relativeMouseMoves = true\n";
  f << "  keystroke(Control+Alt+Home) = lockCursorToScreen(off), "
       "switchToScreen(PtrRelay)\n";
  for (int i = 0; i < 4; i++)
    f << "  keystroke(Control+Alt+" << i + 1
      << ") = lockCursorToScreen(off), switchToScreen(" << edges[i] << ")\n";
  string lock = prefs["lock"];
  if (!lock.empty() &&
      lock.find_first_not_of(
          "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+") ==
          string::npos)
    f << "  keystroke(" << lock << ") = ; lockCursorToScreen(toggle)\n";
  f << "end\n";
}
void startServer() {
  config();
  uv_update_time(&loop);
  serverStarted = now();
  server = Child::start({base + "/synergy-server"
#ifdef _WIN32
                                ".exe"
#endif
                         ,
                         "-c", dir + "/synergy.conf", "-n", "PtrRelay", "-a",
                         "127.0.0.1:25800", "-f", "--no-restart", "--no-tray"},
                        [generation = epoch](int, string out) {
                          if (generation != epoch)
                            return;
                          server = nullptr;
                          if (reloading) {
                            reloading = false;
                            startServer();
                            return;
                          }
                          hub_start(0);
                          note("服务退出，请检查权限和端口 25800 " +
                               out.substr(0, 256));
                        });
}
Device *at(int row) {
  return row >= 0 && size_t(row) < devices.size() ? devices[row].get()
                                                  : nullptr;
}
} // namespace
#ifdef PTRRELAY_TEST_ADB
extern "C" int hub_test_adb_only() { return 1; }
#endif
void hub_init(const char *resources, const char *settings) {
#ifndef _WIN32
  signal(SIGPIPE, SIG_IGN);
#endif
  uv_loop_init(&loop);
  base = resources;
  dir = settings;
  fs::create_directories(fs::u8path(dir));
  std::ifstream in(fs::u8path(dir + "/settings"));
  string k, v;
  while (in >> std::quoted(k) >> std::quoted(v))
    prefs[k] = v;
#ifdef PTRRELAY_TEST_ADB
  // Never discover or execute a real ADB binary in loopback tests.
  adb = base + "/adb";
#elif defined(__APPLE__)
  for (auto path : {"/opt/homebrew/bin/adb", "/usr/local/bin/adb"})
    if (fs::exists(path))
      adb = path;
  if (auto home = getenv("HOME")) {
    string path = string(home) + "/Library/Android/sdk/platform-tools/adb";
    if (fs::exists(path))
      adb = path;
  }
#endif
#ifndef PTRRELAY_TEST_ADB
  if (auto path = getenv("PTRRELAY_ADB"); path && *path)
    adb = path;
#endif
  usbOK = libusb_init(nullptr) == 0;
  note("Ctrl + Alt + Home  ·  返回本机");
  if (!nativeHost && prefs["autostart"] == "1")
    hub_start(1);
}
void hub_start(int on) {
  if (!on) {
    running = false;
    reloading = false;
    ++epoch;
    scanning = false;
    for (auto &d : devices) {
      d->detach();
      d->transport.clear();
      d->ticket.clear();
    }
    if (listener) {
      listener->close();
      listener = nullptr;
    }
    while (!pending.empty())
      pending.begin()->first->close();
    if (server) {
      server->stop();
      server = nullptr;
    }
    note("服务已停止");
    return;
  }
  if (running)
    return;
  ++epoch;
  running = true;
  if (direct()) {
    note("Mac 原生输入 · Control + Option + Esc 紧急停用");
    nextScan = 0;
    return;
  }
  if (prefs["host"].empty()) {
    if (!fs::is_regular_file(fs::u8path(base + "/synergy-server"
#ifdef _WIN32
                                               ".exe"
#endif
                                        ))) {
      running = false;
      note("缺少本地服务，请按 README 配置 runtime 或选择外部服务");
      return;
    }
    startServer();
  } else
    note("外部服务 · " + prefs["host"]);
  nextScan = 0;
}
void hub_refresh() { nextScan = 0; }
void hub_tick() {
  uv_run(&loop, UV_RUN_NOWAIT);
  if (!running)
    return;
  if (now() >= nextScan) {
    bool missing = std::any_of(devices.begin(), devices.end(), [](auto &d) {
      return d->enabled && !d->phone && d->id.rfind("ADB ", 0) == 0;
    });
    nextScan = now() + (missing ? 1500 : 5000);
    if (nativeHost && (prefs["mode"] == "Auto" || prefs["mode"] == "Bluetooth" || prefs["mode"] == "BluetoothADB")) {
      nextScan = UINT64_MAX;
    } else if (prefs["mode"] == "AOA") {
      if (prefs["autoUSB"] == "1")
        scanUSB();
      else {
        scanUSB();
        nextScan = UINT64_MAX;
      }
    } else
      scanADB();
  }
  for (auto i = pending.begin(); i != pending.end();) {
    auto item = *i++;
    if (now() > item.second)
      item.first->close();
  }
  if (server && hostWidth && !reloading && now() >= nextLayoutCheck) {
    nextLayoutCheck = now() + 150;
    if (routing() != currentLinks) {
#if defined(__APPLE__)
      // The bundled server reloads its configuration on HUP, retaining all
      // peers. Avoid signalling during startup before handlers have been
      // installed.
      if (now() - serverStarted < 1000)
        return;
      config();
      if (!server->ended && uv_process_kill(&server->process, SIGHUP) == 0)
        return;
#endif
      reloading = true;
      for (auto &d : devices)
        d->stop();
      server->stop();
    }
  }
  if (!reloading)
    for (auto &d : devices)
      d->tick();
}
void hub_shutdown() {
  hub_start(0);
  if (usbOK)
    libusb_exit(nullptr);
  for (int i = 0; i < 180 && uv_loop_alive(&loop); i++) {
    uv_run(&loop, UV_RUN_NOWAIT);
    uv_sleep(5);
  }
  uv_loop_close(&loop);
}
int hub_running() { return running; }
const char *hub_adb_path() { return adb.c_str(); }
const char *hub_get(const char *k) { return prefs[k].c_str(); }
void hub_set(const char *k, const char *v) {
  if (!running && string(k) == "mode" && prefs[k] != v &&
      (prefs[k] == "Auto" || string(v) == "Auto")) {
    devices.clear();
  }
  prefs[k] = v;
  persist();
}
const char *hub_log() { return logs.c_str(); }
void hub_request_clipboard(void (*request)(const char *id)) {
  asyncClipboard = request;
}
void hub_clear() { logs.clear(); }
int hub_count() { return int(devices.size()); }
const char *hub_id(int r) { return at(r) ? at(r)->id.c_str() : ""; }
const char *hub_name(int r) {
  auto d = at(r);
  return d && !d->name.empty() ? d->name.c_str() : hub_id(r);
}
int hub_edge(int r) { return at(r) ? at(r)->edge : -1; }
int hub_enabled(int r) { return at(r) && at(r)->enabled; }
int hub_online(int r) { return at(r) && at(r)->online; }
int hub_ready(int r) { return at(r) && at(r)->ready; }
const char *hub_status(int r) {
  auto d = at(r);
  if (!d)
    return "";
  if (!d->enabled)
    return "已暂停";
  if (!running)
    return "服务已停止";
  if (d->pasting)
    return "正在发送";
  if (d->online && d->error.empty() && hostWidth && prefs["host"].empty() &&
      !hub_rect(r).attached)
    return "相邻设备离线，拖动以重新连接";
  return d->error.empty() ? d->state.c_str() : d->error.c_str();
}
int hub_width(int r) { return at(r) ? at(r)->width : 0; }
int hub_height(int r) { return at(r) ? at(r)->height : 0; }
double hub_speed(int r) { return at(r) ? at(r)->speed : 1; }
void hub_release() {
  auto d = focused;
  focused = nullptr;
  if (!d) return;
  d->lastMove.clear();
  d->pendingText.clear();
  d->input.reset();
  note("已交还本机");
}
int hub_active() {
  if (focused && running && focused->enabled && focused->online &&
      focused->ready && focused->error.empty()) {
    for (int i = 0; i < hub_count(); ++i)
      if (at(i) == focused) return i;
  }
  hub_release();
  return -1;
}
int hub_focus(int row, int x, int y) {
  hub_release();
  auto d = at(row);
  if (!direct() || !running || !d || !d->ready || !d->enabled ||
      !d->online || !d->error.empty() || !hub_layout_valid() ||
      !hub_rect(row).attached) return 0;
  focused = d;
  x = std::clamp(x, 0, d->width - 1);
  y = std::clamp(y, 0, d->height - 1);
  d->deliver("CINN" + word(x) + word(y));
  if (hub_active() != row) return 0;
  note("原生输入切至设备 " + std::to_string(d->edge + 1));
  return 1;
}
int hub_cross(int side, int offset, int *x, int *y) {
  if (!direct() || !running || !x || !y || side < 0 || side > 3) return -2;
  auto a = layout::arrange(hostWidth, hostHeight, docks());
  if (!a.valid) return -2;
  for (int i = 0; i < hub_count(); ++i) {
    auto &s = a.screens[i + 1];
    auto d = at(i);
    s.active = s.active && d->ready && d->error.empty();
    s.sx = double(d->width) / s.pixelsX;
    s.sy = double(d->height) / s.pixelsY;
    s.pixelsX = d->width;
    s.pixelsY = d->height;
  }
  auto hit = layout::cross(a.screens, hub_active() + 1, layout::Side(side), offset);
  if (!hit) return -2;
  *x = hit->x;
  *y = hit->y;
  return int(hit->index) - 1;
}
const char *hub_channel(int row) {
  auto d = at(row);
  if (!d || !d->online) return "";
  if (d->phone) return d->wired ? "USB" : "Wi-Fi";
  if (d->ble) return "蓝牙 HID";
  return d->usb ? "USB AOA" : "";
}
void hub_bt_display(const char *id, int w, int h, int dpi) {
  auto d = find("BLE " + string(id));
  if (!d || !d->ble || d->phone || w < 1 || h < 1 || w > 32767 ||
      h > 32767 || dpi < 80 || dpi > 1280) return;
  d->pixels = " · " + std::to_string(w) + "×" + std::to_string(h);
  if (d->manualSize) return;
  auto logical = [dpi](int px) {
    return std::clamp(int(std::round(px * 160.0 / dpi)), 1, 32767);
  };
  if (d->width == logical(w) && d->height == logical(h)) return;
  d->stop();
  d->width = logical(w);
  d->height = logical(h);
}
void hub_overflow(int dx, int dy) {
  if (hub_active() >= 0 && focused->ble && !focused->phone)
    focused->deliver("DMRM" + word(std::clamp(dx, -127, 127)) +
                     word(std::clamp(dy, -127, 127)));
}
void hub_motion(int x, int y) {
  if (hub_active() >= 0) focused->deliver("DMMV" + word(x) + word(y));
}
void hub_button(int button, int down) {
  if (hub_active() >= 0 && button >= 1 && button <= 3)
    focused->deliver(Bytes(down ? "DMDN" : "DMUP") + bytes({button}));
}
void hub_caps(int recovery) {
  if (hub_active() < 0 || focused->input.buttons) return;
  auto &d = *focused;
  d.flushMove();
  d.flushText();
  if (recovery) {
    d.input.held.clear();
    if (direct() && d.phone) {
      d.input.keyboard(0);
      d.phone->send(command(11, Bytes{}));
      return;
    }
  }
  if (!d.input.held.empty()) return;
  // One HID usage, one release. Do not infer the destination's lock state.
  d.report(bytes({1, 0, 0, 57, 0, 0, 0, 0, 0}));
  d.input.keyboard(0);
}
void hub_scroll(int ticks) {
  if (hub_active() >= 0) focused->deliver("DMWM" + word(0) + word(ticks));
}
void hub_key(int key, int mods, int physical, int action) {
  if (hub_active() >= 0)
    focused->deliver(Bytes(action == 2 ? "DKRP" : action ? "DKDN" : "DKUP") +
                     word(key) + word(mods) + word(physical));
}
void hub_display(int width, int height) {
  if (width < 1 || height < 1 || width > 32767 || height > 32767)
    return;
  hostWidth = width;
  hostHeight = height;
}
int hub_mm(int r) {
  return r == -1 ? number("hostMM", 0, 0, 5000) : at(r) ? at(r)->mm : 0;
}
int hub_calibrate(int r, int host, int mm) {
  auto d = at(r);
  auto ok = [](int n) { return n == 0 || (n >= 20 && n <= 5000); };
  if (!d || !ok(host) || !ok(mm) || (!host && mm))
    return 0;
  prefs["hostMM"] = std::to_string(host);
  d->mm = mm;
  d->save();
  return 1;
}
int hub_layout_valid() {
  return !hostWidth || layout::arrange(hostWidth, hostHeight, docks()).valid;
}
int hub_side(int r) {
  auto d = at(r);
  return d ? (d->side < 0 ? d->edge : d->side) : -1;
}
int hub_offset(int r) { return at(r) ? docks()[r].offset : 0; }
HubRect hub_rect(int r) {
  if (!at(r))
    return {};
  auto ds = docks();
  auto a = layout::arrange(hostWidth, hostHeight, ds);
  auto s = a.screens[r + 1];
  if (!s.active) {
    // A missing anchor suspends routing. Keep the device draggable for
    // recovery.
    auto d = ds[r];
    d.side = at(r)->edge;
    d.offset = (d.side < 2 ? hostHeight - d.height : hostWidth - d.width) / 2;
    s = layout::place(a.screens.front(), d);
    s.active = false;
  }
  return {int(s.x), int(s.y), s.pixelsX, s.pixelsY, int(s.active)};
}
static int attachScreen(int r, int anchor, int side, int offset) {
  auto d = at(r);
  if (!d || !d->online || !d->enabled || !hostWidth || !prefs["host"].empty() ||
      side < 0 || side > 3 || offset < -32767 || offset > 32767)
    return 0;
  auto ds = docks();
  ds[r].anchor = anchor;
  ds[r].side = side;
  ds[r].offset = offset;
  auto a = layout::arrange(hostWidth, hostHeight, ds);
  if (!a.valid || !a.screens[r + 1].active)
    return 0;
  d->anchor = anchor ? devices[anchor - 1]->id : "";
  d->side = side;
  d->offset = offset;
  d->save();
  return 1;
}
int hub_dock(int r, int side, int offset) {
  return attachScreen(r, 0, side, offset);
}
int hub_center(int r, int side) {
  if (!at(r) || side < 0 || side > 3)
    return 0;
  auto d = docks()[r];
  int gap = side < 2 ? hostHeight - d.height : hostWidth - d.width;
  return hub_dock(r, side, gap / 2);
}
int hub_drop(int r, double x, double y) {
  if (!at(r) || !hostWidth || !std::isfinite(x) || !std::isfinite(y))
    return 0;
  auto ds = docks();
  auto d = ds[r];
  // Temporarily remove the moving subtree so no node can attach to a
  // descendant.
  ds[r].enabled = false;
  auto a = layout::arrange(hostWidth, hostHeight, ds);
  double hw = d.width / 2., hh = d.height / 2., best = 1e9;
  int anchor = -1, side = -1, offset = 0;
  for (size_t i = 0; i < a.screens.size(); ++i) {
    auto &s = a.screens[i];
    if (!s.active)
      continue;
    double gaps[] = {std::abs(x + hw - s.x), std::abs(x - hw - s.right()),
                     std::abs(y + hh - s.y), std::abs(y - hh - s.bottom())};
    int k = int(std::min_element(gaps, gaps + 4) - gaps);
    double start = k < 2 ? y - hh - s.y : x - hw - s.x;
    if (start <= -(k < 2 ? d.height : d.width) ||
        start >= (k < 2 ? s.pixelsY : s.pixelsX) || gaps[k] >= best)
      continue;
    best = gaps[k];
    side = k;
    anchor = int(i);
    offset = int(std::round(start));
  }
  return anchor < 0 ? 0 : attachScreen(r, anchor, side, offset);
}
void hub_reset_layout() {
  for (auto &d : devices) {
    d->anchor.clear();
    d->side = -1;
    d->offset = 0;
    d->save();
  }
}
void hub_place(int r, int edge) {
  auto d = at(r);
  if (!d || edge < 0 || edge > 3 || edge == d->edge)
    return;
  for (auto &other : devices)
    if (other->edge == edge) {
      other->edge = d->edge;
      other->stop();
      other->save();
      break;
    }
  d->edge = edge;
  d->stop();
  d->save();
}
void hub_enable(int r, int enabled) {
  auto d = at(r);
  if (!d)
    return;
  d->stop();
  if (!enabled) {
    d->sync(false);
    d->literal = false;
  }
  d->adbRetry = 0;
  d->failures = 0;
  d->enabled = enabled;
  d->error.clear();
  d->save();
  nextScan = 0;
}
int hub_adjust(int r, int width, int height, double speed) {
  auto d = at(r);
  if (!d || width < 1 || height < 1 || width > 32767 || height > 32767 ||
      !(speed >= .25 && speed <= 3))
    return 0;
  if (width != d->width || height != d->height) {
    d->manualSize = true;
    d->stop();
  }
  d->width = width;
  d->height = height;
  d->speed = speed;
  d->save();
  return 1;
}
int hub_send(int r, const char *text) {
  return at(r) && text ? at(r)->text(text) : 0;
}
void hub_clip_receive(void (*cb)(const char *)) { receiveClip = cb; }
int hub_sync_row() {
  for (int i = 0; i < hub_count(); ++i)
    if (at(i)->syncing)
      return i;
  return -1;
}
int hub_sync(int row, int enabled) {
  auto d = at(row);
  if (!d || (enabled && (!d->phone || !d->enabled || !receiveClip)))
    return 0;
  if (enabled)
    for (auto &other : devices)
      if (other.get() != d)
        other->sync(false);
  d->sync(enabled != 0);
  return 1;
}
int hub_copy(int row, const char *value) {
  auto d = at(row);
  if (!d || !d->syncing || !d->phone || !value || !*value || d->pasting)
    return 0;
  string text(value);
  if (text.size() > 65536)
    return 0;
  d->phone->send(command(7, text));
  return 1;
}
int hub_literal(int row, int enabled) {
  auto d = at(row);
  if (!d || !d->phone || !d->enabled)
    return 0;
  d->literal = enabled != 0;
  d->pendingText.clear();
  return 1;
}
int hub_uhid(int r) { return at(r) && at(r)->phone != nullptr; }
int hub_aligned(int row) { return at(row) && at(row)->aligned; }
int hub_literal_enabled(int row) { return at(row) && at(row)->literal; }
void hub_clipboard(const char *(*cb)()) { clipboard = cb; }
const uint8_t *hub_descriptor(int *size) {
  *size = sizeof descriptor;
  return descriptor;
}
// The macOS discovery worker resolves all transports to one immutable
// hardware ID. Only the main loop changes the live session.
void hub_route(const char *identity, const char *endpoint, int wired) {
  if (!running || prefs["mode"] != "Auto" || !identity || !*identity || !endpoint)
    return;
  auto id = "ADB " + string(identity);
  auto d = *endpoint ? add(id) : find(id);
  if (!d) return;
  if (d->transport != endpoint) {
    if (d->phone || !d->ble) d->detach();
    d->opening = false;
    d->transport = endpoint;
    d->ticket.clear();
    d->adbRetry = 0;
    d->failures = 0;
  }
  if (!*endpoint || !d->enabled || d->phone || now() < d->adbRetry ||
      (d->opening && now() < d->attempt) || !listenPhone()) return;
  d->wired = wired != 0;
  d->opening = true;
  d->error.clear();
  d->state = wired ? "正在连接 USB" : "正在连接 Wi-Fi";
  d->attempt = std::max(d->attempt + 1, now() + 15000);
  d->ticket = string(identity) + "-" + std::to_string(uv_hrtime());
  setupADB(identity, -1, epoch);
}
int hub_route_failed(const char *identity) {
  auto d = find("ADB " + string(identity));
  return d && d->failures > 0 && !d->phone && !d->opening;
}
int hub_backup(const char *identity, const char *key) {
  auto d = find("ADB " + string(identity));
  if (!d || !running || prefs["mode"] != "Auto") return 0;
  d->backup = "BLE " + string(key);
  return 1;
}
int hub_bluetooth_name(const char *id, const char *name) {
  for (auto &entry : devices)
    if (entry->backup == "BLE " + string(id)) return 1;
  auto d = find("BLE " + string(id));
  if (!d || !d->online) return 0;
  d->name = name && *name ? name : "蓝牙设备";
  return 1;
}
void hub_ble(const char *id, int connected,
             void (*send)(const char *, const uint8_t *, int)) {
  for (auto &entry : devices) {
    if (entry->backup != "BLE " + string(id)) continue;
    if (!connected) {
      if (!entry->phone) entry->stop();
      entry->backup.clear();
    }
    entry->ble = connected ? send : nullptr;
    entry->online = entry->phone || entry->ble;
    if (connected) entry->error.clear();
    return;
  }
  if (prefs["mode"] == "Auto") return;
  auto d = connected ? add("BLE " + string(id)) : find("BLE " + string(id));
  if (!d)
    return;
  if (!connected) {
    d->detach();
    return;
  }
  d->pixels.clear();
  d->ble = send;
  d->online = true;
}
