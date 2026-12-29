#include "hub.h"
#include <windows.h>

#include <commctrl.h>
#include <filesystem>
#include <map>
#include <string>
#pragma comment(                                                               \
    linker,                                                                    \
    "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
using namespace std;
void radio_start(bool);
wstring radio_state();
void radio_init();
namespace {
HWND root;
HFONT font;
map<int, HWND> controls;
wstring wide(string s) {
  wstring w(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), int(w.size()));
  w.pop_back();
  return w;
}
string utf(const wchar_t *w) {
  string s(WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr),
           0);
  WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), int(s.size()), nullptr,
                      nullptr);
  s.pop_back();
  return s;
}
const char *clipboard() {
  static string result;
  result.clear();
  if (OpenClipboard(root)) {
    auto h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
      if (auto p = GlobalLock(h)) {
        result = utf((wchar_t *)p);
        GlobalUnlock(h);
      }
    }
    CloseClipboard();
  }
  return result.c_str();
}
wstring text(int id) {
  auto w = controls.at(id);
  wstring s(GetWindowTextLength(w) + 1, 0);
  GetWindowText(w, s.data(), int(s.size()));
  s.pop_back();
  return s;
}
void set(int id, wstring s) {
  if (text(id) != s)
    SetWindowText(controls.at(id), s.c_str());
}
HWND widget(int id, const wchar_t *cls, const wchar_t *t, int x, int y, int w,
            int h, DWORD flags = 0) {
  auto handle = CreateWindowEx(
      wcscmp(cls, L"EDIT") == 0 ? WS_EX_CLIENTEDGE : 0, cls, t,
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | flags, x, y, w, h, root,
      (HMENU)(intptr_t)id, GetModuleHandle(nullptr), nullptr);
  SendMessage(handle, WM_SETFONT, (WPARAM)font, TRUE);
  controls[id] = handle;
  return handle;
}
HWND button(int i, const wchar_t *t, int x, int y, int w = 110, int h = 32) {
  return widget(i, L"BUTTON", t, x, y, w, h, BS_MULTILINE);
}
void label(int i, const wchar_t *t, int x, int y, int w = 175, int h = 24) {
  widget(i, L"STATIC", t, x, y, w, h);
}
void check(int id, bool on) {
  SendMessage(controls[id], BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
}
bool checked(int i) {
  return SendMessage(controls[i], BM_GETCHECK, 0, 0) == BST_CHECKED;
}
string selected;
int current() {
  for (int i = 0; i < hub_count(); i++)
    if (hub_id(i) == selected)
      return i;
  return -1;
}
int occupant(int edge) {
  for (int i = 0; i < hub_count(); i++)
    if (hub_edge(i) == edge)
      return i;
  return -1;
}
void choose(int r) {
  if (r < 0)
    return;
  selected = hub_id(r);
  set(51, to_wstring(hub_width(r)));
  set(52, to_wstring(hub_height(r)));
  set(53, to_wstring(hub_speed(r)).substr(0, 4));
  set(56, L"");
}
const wchar_t *names[] = {L"左", L"右", L"上", L"下"};
const char *keys[] = {"host", "port",   "name",    "uhid",
                      "lock", "invert", "autoUSB", "autostart"};
void refresh() {
  bool live = hub_running();
  set(1, live ? L"停止服务" : L"启动服务");
  for (int i = 10; i <= 18; i++)
    EnableWindow(controls[i], !live);
  set(3, radio_state());
  set(4, wide(hub_log()));
  for (int e = 0; e < 4; e++) {
    int i = occupant(e);
    set(20 + e, i < 0 ? wstring(names[e]) + L"侧空位"
                      : wide(hub_id(i)) + L"\n" + wide(hub_status(i)));
    ShowWindow(controls[30 + e], e < hub_count() ? SW_SHOW : SW_HIDE);
    if (e < hub_count())
      set(30 + e, wide(hub_id(e)) + L"     ·     " + wide(hub_status(e)));
  }
  int r = current();
  set(50, r < 0 ? L"选择设备查看属性" : wide(selected));
  for (int i : {51, 52, 53, 54, 55, 56, 57, 58, 60, 61, 62, 63})
    EnableWindow(controls[i], r >= 0);
  set(54, hub_enabled(r) ? L"暂停" : L"恢复");
  bool paste = r >= 0 && selected.rfind("ADB ", 0) == 0;
  for (int i : {56, 57, 59})
    ShowWindow(controls[i], paste ? SW_SHOW : SW_HIDE);
  EnableWindow(controls[57], paste && hub_ready(r));
}
LRESULT CALLBACK tile(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR,
                      DWORD_PTR e) {
  if (msg == WM_LBUTTONDOWN) {
    SetCapture(h);
    return 0;
  }
  if (msg == WM_LBUTTONUP && GetCapture() == h) {
    ReleaseCapture();
    POINT p;
    GetCursorPos(&p);
    ScreenToClient(root, &p);
    int target = GetDlgCtrlID(ChildWindowFromPoint(root, p)) - 20;
    int r = occupant(int(e));
    if (r >= 0) {
      choose(r);
      hub_place(r, target);
      refresh();
    }
    return 0;
  }
  return DefSubclassProc(h, msg, w, l);
}
void build() {
  font = CreateFont(-17, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                    CLEARTYPE_QUALITY, 0, L"Segoe UI");
  label(100, L"连接设置", 20, 20);
  label(101, L"设备布局", 265, 20);
  label(102, L"设备属性", 820, 20);
  button(1, L"启动服务", 20, 57, 130);
  button(2, L"刷新", 160, 57, 70);
  const wchar_t *titles[] = {L"外部 IPv4（空为内置）",
                             L"服务端口",
                             L"客户端名",
                             L"UHID 端口",
                             L"锁鼠快捷键",
                             L"反向滚动",
                             L"自动检测 USB",
                             L"启动时开启服务"};
  for (int i = 0; i < 5; i++) {
    label(110 + i, titles[i], 20, 145 + i * 61, 211);
    widget(10 + i, L"EDIT", wide(hub_get(keys[i])).c_str(), 20, 168 + i * 61,
           206, 29, ES_AUTOHSCROLL);
  }
  for (int i = 5; i <= 8; i++) {
    widget(i + 10, L"BUTTON", i == 8 ? L"使用 USB AOA（免调试）" : titles[i],
           20, i == 8 ? 103 : 454 + 31 * (i - 5), 220, 27, BS_AUTOCHECKBOX);
    check(i + 10,
          i == 8 ? string(hub_get("mode")) == "AOA" : *hub_get(keys[i]) == '1');
  }
  widget(19, L"BUTTON", L"蓝牙广播", 20, 555, 185, 28, BS_AUTOCHECKBOX);
  label(3, L"", 20, 592, 215, 65);
  int x[] = {254, 620, 437, 437}, y[] = {165, 165, 60, 270};
  for (int i = 0; i < 4; i++) {
    auto b = button(20 + i, L"", x[i], y[i], 172, 94);
    SetWindowSubclass(b, tile, 1, i);
    button(30 + i, L"", 260, 422 + i * 42, 528, 38);
    button(60 + i, names[i], 820 + i * 64, 105, 60);
  }
  label(103, L"这台电脑", 482, 200);
  label(104, L"Ctrl + Alt + Home 返回本机     1 / 2 / 3 / 4 切换方向", 265, 382,
        526);
  label(50, L"", 820, 56, 263, 44);
  label(105, L"宽                 高                速度 ×", 820, 150, 275);
  for (int i = 0; i < 3; i++)
    widget(51 + i, L"EDIT", L"", 820 + i * 88, 179, 80, 30);
  button(54, L"暂停", 820, 225, 122);
  button(55, L"重试", 953, 225, 122);
  button(58, L"应用尺寸和速度", 820, 269, 255);
  label(59, L"发送文字将覆盖 Android 剪贴板", 820, 321, 270, 45);
  widget(56, L"EDIT", L"", 820, 370, 255, 130,
         ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL);
  button(57, L"发送文字（最多 64 KiB）", 820, 515, 255);
  widget(4, L"EDIT", L"", 260, 604, 528, 75,
         ES_MULTILINE | ES_READONLY | WS_VSCROLL);
  button(6, L"清空日志", 820, 604);
  button(7, L"复制日志", 956, 604);
  refresh();
  SetTimer(root, 1, 8, nullptr);
}
void action(int id) {
  int r = current();
  if (id == 1) {
    if (hub_running()) {
      check(19, false);
      radio_start(false);
      hub_start(0);
    } else {
      for (int i = 0; i < 5; i++)
        hub_set(keys[i], utf(text(10 + i).c_str()).c_str());
      for (int i = 5; i < 8; i++)
        hub_set(keys[i], checked(10 + i) ? "1" : "0");
      hub_set("mode", checked(18) ? "AOA" : "UHID");
      hub_start(1);
    }
  }
  if (id == 2)
    hub_refresh();
  if (id == 6)
    hub_clear();
  if (id == 7) {
    SendMessage(controls[4], EM_SETSEL, 0, -1);
    SendMessage(controls[4], WM_COPY, 0, 0);
  }
  if (id == 19)
    radio_start(checked(19));
  if (id >= 20 && id < 24)
    choose(occupant(id - 20));
  if (id >= 30 && id < 34)
    choose(id - 30);
  if (id == 54 || id == 55)
    hub_enable(r, id == 55 || !hub_enabled(r));
  if (id == 57 && hub_send(r, utf(text(56).c_str()).c_str()))
    set(56, L"");
  if (id == 58 && !hub_adjust(r, _wtoi(text(51).c_str()),
                              _wtoi(text(52).c_str()), _wtof(text(53).c_str())))
    MessageBox(root, L"宽高 1–32767，速度 0.25–3.00", L"检查参数", MB_OK);
  if (id >= 60 && id < 64)
    hub_place(r, id - 60);
  refresh();
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
  case WM_CREATE:
    root = h;
    build();
    return 0;
  case WM_TIMER: {
    static int n = 0;
    hub_tick();
    if (++n % 15 == 0)
      refresh();
    return 0;
  }
  case WM_COMMAND:
    if (HIWORD(w) == BN_CLICKED)
      action(LOWORD(w));
    return 0;
  case WM_DESTROY:
    radio_start(false);
    hub_shutdown();
    DeleteObject(font);
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProc(h, m, w, l);
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
  radio_init();
  wchar_t path[32768];
  GetModuleFileName(nullptr, path, 32768);
  hub_init(filesystem::path(path).parent_path().u8string().c_str(),
           (utf(_wgetenv(L"LOCALAPPDATA")) + "\\UniControlHub").c_str());
  hub_clipboard(clipboard);
  WNDCLASS c{};
  c.hInstance = instance;
  c.lpfnWndProc = proc;
  c.lpszClassName = L"UniControlHub";
  c.hCursor = LoadCursor(nullptr, IDC_ARROW);
  c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
  RegisterClass(&c);
  auto h = CreateWindow(
      c.lpszClassName, L"UniControlHub",
      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT,
      CW_USEDEFAULT, 1120, 760, nullptr, nullptr, instance, nullptr);
  ShowWindow(h, show);
  MSG msg;
  while (GetMessage(&msg, nullptr, 0, 0) > 0) {
    if (!IsDialogMessage(h, &msg)) {
      TranslateMessage(&msg);
      DispatchMessage(&msg);
    }
  }
  return 0;
}
