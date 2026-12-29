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
uint64_t nextScan = 0, nextLayoutCheck = 0;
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
struct Device {
  string id, state = "等待设备", error;
  int edge = 0, width = 800, height = 800, delay = 1;
  int side = -1, offset = 0;
  bool manualSize = false;
  double speed = 1;
  bool enabled = true, ready = false, online = false, opening = false;
  uint64_t retry = 0, deadline = 0, attempt = 0, pasting = 0;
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
      ble(id.c_str(), (const uint8_t *)b.data(), int(b.size()));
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
    ble = nullptr;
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
    else if (ready)
      input.event(b, speed, prefs["invert"] == "1");
  }
  void tick() {
    if (pasting && now() > pasting) {
      pasting = 0;
      fail("粘贴超时");
      if (phone)
        phone->close();
    }
    if (!online || !enabled || !running)
      return;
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
      }
  };
  s->receive = [s, data = string(),
                id = string()](const string &chunk) mutable {
    data += chunk;
    if (data.size() > 8192) {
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
        id = "ADB " + line.substr(10);
        auto d = find(id);
        if (!d || !d->opening || d->phone) {
          s->close();
          return;
        }
        d->phone = s;
        pending.erase(s);
        d->opening = false;
        d->online = true;
        d->error.clear();
        s->send(command(1, mapBytes()));
      } else if (auto d = find(id)) {
        if (line.rfind("display:", 0) == 0) {
          int w, h, dpi;
          std::istringstream dims(line.substr(8));
          if (!d->manualSize && (dims >> w >> h >> dpi) && w > 0 && h > 0 &&
              w <= 32767 && h <= 32767 && dpi >= 80 && dpi <= 1280) {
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
        } else if (line == "paste:ok") {
          d->pasting = 0;
          note("已请求 Android 粘贴");
        } else if (line == "paste:error") {
          d->pasting = 0;
          d->fail("系统拒绝剪贴板或粘贴");
        } else
          d->fail(line);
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
  std::vector<string> args = {adb, "-s", serial};
  if (step == 0)
    args.insert(args.end(), {"push", base + "/" + jar, "/data/local/tmp/"});
  if (step == 1)
    args.insert(args.end(), {"reverse", "localabstract:ptrrelay",
                             "tcp:" + std::to_string(uhidPort())});
  if (step == 2)
    args.insert(args.end(), {"shell", "CLASSPATH=/data/local/tmp/" + jar,
                             "app_process", "/", "PtrRelay", serial});
  Child::start(args, [serial, step, generation](int status, string) {
    if (generation != epoch)
      return;
    auto d = find("ADB " + serial);
    if (!d || !d->opening)
      return;
    if (status || step == 2) {
      d->opening = false;
      d->fail("ADB 服务启动失败，请检查调试授权");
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
  Child::start({adb, "devices"}, [generation = epoch](int status, string out) {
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
      if (line.find('\t') == string::npos)
        continue;
      std::istringstream row(line);
      string serial, state;
      row >> serial >> state;
      if (serial.empty() || serial.find_first_not_of(
                                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRST"
                                "UVWXYZ0123456789._:-[]%") != string::npos)
        continue;
      auto id = "ADB " + serial;
      seen.insert(id);
      auto d = add(id);
      if (!d)
        continue;
      if (state != "device") {
        d->detach();
        d->state = state == "unauthorized" ? "请在手机上授权调试" : "离线";
        continue;
      }
      if (!d->phone && d->enabled && (!d->opening || now() > d->attempt)) {
        d->state = "启动 Android 服务";
        d->error.clear();
        d->opening = true;
        d->attempt = now() + 15000;
        setupADB(serial, 0, generation);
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
    int offset =
        d->side < 0
            ? (side < 2 ? hostHeight - d->height : hostWidth - d->width) / 2
            : d->offset;
    result.push_back(
        {side, offset, d->width, d->height, d->online && d->enabled});
  }
  return result;
}
string routing() {
  std::ostringstream f;
  const char *dirNames[] = {"left", "right", "up", "down"};
  auto segments = layout::links(hostWidth, hostHeight, docks());
  if (hostWidth && !segments)
    return ""; // Invalid after a display change: keep shortcuts but disable
               // seams.
  if (!hostWidth) {
    for (int i = 0; i < 4; ++i)
      f << "    " << dirNames[i] << " = " << edges[i] << "\n";
    for (int i = 0; i < 4; ++i)
      f << "  " << edges[i] << ":\n    " << dirNames[i ^ 1] << " = PtrRelay\n";
    return f.str();
  }
  std::ostringstream back;
  for (size_t i = 0; i < segments->size(); ++i) {
    const auto &a = (*segments)[i];
    if (a.side < 0)
      continue;
    auto name = edges[devices[i]->edge];
    string source =
        "(" + std::to_string(a.start) + "," + std::to_string(a.end) + ")";
    string dest = "(" + std::to_string(a.targetStart) + "," +
                  std::to_string(a.targetEnd) + ")";
    f << "    " << dirNames[a.side] << source << " = " << name << dest << "\n";
    back << "  " << name << ":\n    " << dirNames[a.side ^ 1] << dest
         << " = PtrRelay" << source << "\n";
  }
  return f.str() + back.str();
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
  usbOK = libusb_init(nullptr) == 0;
  note("Ctrl + Alt + Home  ·  返回本机");
  if (prefs["autostart"] == "1")
    hub_start(1);
}
void hub_start(int on) {
  if (!on) {
    running = false;
    reloading = false;
    ++epoch;
    scanning = false;
    for (auto &d : devices)
      d->detach();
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
    nextScan = now() + 5000;
    if (prefs["mode"] == "AOA") {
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
  for (int i = 0; i < 50 && uv_loop_alive(&loop); i++) {
    uv_run(&loop, UV_RUN_NOWAIT);
    uv_sleep(5);
  }
  uv_loop_close(&loop);
}
int hub_running() { return running; }
const char *hub_get(const char *k) { return prefs[k].c_str(); }
void hub_set(const char *k, const char *v) {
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
  return d->error.empty() ? d->state.c_str() : d->error.c_str();
}
int hub_width(int r) { return at(r) ? at(r)->width : 0; }
int hub_height(int r) { return at(r) ? at(r)->height : 0; }
double hub_speed(int r) { return at(r) ? at(r)->speed : 1; }
void hub_display(int width, int height) {
  if (width < 1 || height < 1 || width > 32767 || height > 32767)
    return;
  hostWidth = width;
  hostHeight = height;
}
int hub_layout_valid() {
  return layout::links(hostWidth, hostHeight, docks()).has_value();
}
int hub_side(int r) {
  if (!at(r))
    return -1;
  auto positions = docks();
  return layout::links(hostWidth, hostHeight, positions) ? positions[r].side
                                                         : at(r)->edge;
}
int hub_offset(int r) {
  if (!at(r))
    return 0;
  auto positions = docks();
  if (layout::links(hostWidth, hostHeight, positions))
    return positions[r].offset;
  auto d = at(r);
  return (d->edge < 2 ? hostHeight - d->height : hostWidth - d->width) / 2;
}
int hub_dock(int r, int side, int offset) {
  auto d = at(r);
  if (!d || !d->online || !d->enabled || !hostWidth || !prefs["host"].empty() ||
      side < 0 || side > 3 || offset < -32767 || offset > 32767)
    return 0;
  auto positions = docks();
  positions[r].side = side;
  positions[r].offset = offset;
  if (!layout::links(hostWidth, hostHeight, positions))
    return 0;
  d->side = side;
  d->offset = offset;
  d->save();
  return 1;
}
int hub_center(int r, int side) {
  auto d = at(r);
  if (!d || side < 0 || side > 3)
    return 0;
  int gap = side < 2 ? hostHeight - d->height : hostWidth - d->width;
  return hub_dock(r, side, gap / 2);
}
int hub_drop(int r, double x, double y) {
  auto d = at(r);
  if (!d || !hostWidth || !std::isfinite(x) || !std::isfinite(y))
    return 0;
  double hw = d->width / 2., hh = d->height / 2.;
  double gaps[] = {std::abs(x + hw), std::abs(x - hostWidth - hw),
                   std::abs(y + hh), std::abs(y - hostHeight - hh)};
  int side = int(std::min_element(gaps, gaps + 4) - gaps);
  double start = side < 2 ? y - hh : x - hw;
  int length = side < 2 ? d->height : d->width;
  int span = side < 2 ? hostHeight : hostWidth;
  if (start <= -length || start >= span)
    return 0;
  return hub_dock(r, side, int(std::round(start)));
}
void hub_reset_layout() {
  for (auto &d : devices) {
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
void hub_clipboard(const char *(*cb)()) { clipboard = cb; }
const uint8_t *hub_descriptor(int *size) {
  *size = sizeof descriptor;
  return descriptor;
}
void hub_ble(const char *id, int connected,
             void (*send)(const char *, const uint8_t *, int)) {
  auto d = connected ? add("BLE " + string(id)) : find("BLE " + string(id));
  if (!d)
    return;
  if (!connected) {
    d->detach();
    return;
  }
  d->ble = send;
  d->online = true;
}
