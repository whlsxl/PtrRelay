#include "board.hpp"
#include <windows.h>

#include <commctrl.h>
#include <filesystem>
#include <map>
#include <string>
#include <windowsx.h>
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
uch::layout::Board board;
int hostW, hostH;
void displaySize() {
  // This Win32 application uses Windows' 96-DPI logical coordinate space.
  hostW = GetSystemMetrics(SM_CXSCREEN);
  hostH = GetSystemMetrics(SM_CYSCREEN);
  board.cancel();
  hub_display(hostW, hostH);
}
void choose(int r) {
  if (r < 0)
    return;
  selected = hub_id(r);
  set(64, to_wstring(hub_mm(-1)));
  set(65, to_wstring(hub_mm(r)));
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
  bool local = !*hub_get("host");
  ShowWindow(controls[20], local ? SW_SHOW : SW_HIDE);
  ShowWindow(controls[21], local ? SW_SHOW : SW_HIDE);
  if (local)
    InvalidateRect(controls[20], nullptr, FALSE);
  set(104, !local ? L"外部服务管理屏幕排列与快捷键"
           : !hub_layout_valid()
               ? L"布局冲突，边缘切换已暂停。请还原排列或调整尺寸。"
               : L"拖动屏幕靠边 · 落点近似 · Ctrl + Alt + Home 返回，1–4 切换");
  for (int e = 0; e < 4; ++e) {
    ShowWindow(controls[30 + e], e < hub_count() ? SW_SHOW : SW_HIDE);
    if (e < hub_count())
      set(30 + e, L"#" + to_wstring(hub_edge(e) + 1) + L"  " +
                      wide(hub_name(e)) + L"  ·  " + wide(hub_status(e)));
  }
  int r = current();
  set(50, r < 0 ? L"选择设备查看属性" : wide(selected));
  for (int i : {51, 52, 53, 54, 55, 56, 57, 58, 60, 61, 62, 63})
    EnableWindow(controls[i], r >= 0);
  for (int i = 60; i <= 63; ++i)
    EnableWindow(controls[i],
                 local && r >= 0 && hub_online(r) && hub_enabled(r));
  for (int i : {64, 65, 66})
    EnableWindow(controls[i], local && r >= 0);
  set(54, hub_enabled(r) ? L"暂停" : L"恢复");
  bool paste = r >= 0 && selected.rfind("ADB ", 0) == 0;
  for (int i : {56, 57, 59})
    ShowWindow(controls[i], paste ? SW_SHOW : SW_HIDE);
  EnableWindow(controls[57], paste && hub_ready(r));
}
void placementError() {
  MessageBox(root, L"设备不可用、位置重叠或接缝太短。请重新排列。", L"无法移动",
             MB_OK);
}
void paintBoard(HWND h) {
  PAINTSTRUCT ps;
  HDC screen = BeginPaint(h, &ps);
  RECT area;
  GetClientRect(h, &area);
  HDC dc = CreateCompatibleDC(screen);
  HBITMAP buffer = CreateCompatibleBitmap(screen, area.right, area.bottom);
  auto oldBitmap = SelectObject(dc, buffer);
  auto oldFont = SelectObject(dc, font);
  auto oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
  auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
  SetDCBrushColor(dc, RGB(237, 241, 246));
  FillRect(dc, &area, (HBRUSH)GetStockObject(DC_BRUSH));
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, RGB(255, 255, 255));
  board.fit(area.right, area.bottom, hostW, hostH);
  for (int layer = 0; layer <= 1; ++layer)
    for (auto &tile : board.tiles) {
      bool moving = board.dragging() && tile.row == board.dragRow;
      if (moving != (layer == 1))
        continue;
      auto t = board.preview(tile);
      RECT rect{lround(t.x), lround(t.y), lround(t.x + t.width),
                lround(t.y + t.height)};
      SetDCBrushColor(dc, t.row < 0          ? RGB(12, 116, 120)
                          : t.id == selected ? RGB(40, 79, 176)
                                             : RGB(85, 92, 165));
      RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, 12, 12);
      auto caption = t.row < 0 ? to_wstring(hostW) + L" × " + to_wstring(hostH)
                               : L"#" + to_wstring(t.number) + L" " +
                                     wide(hub_name(t.row));
      DrawTextW(dc, caption.c_str(), -1, &rect,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                    DT_END_ELLIPSIS);
    }
  BitBlt(screen, 0, 0, area.right, area.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldPen);
  SelectObject(dc, oldBrush);
  SelectObject(dc, oldFont);
  SelectObject(dc, oldBitmap);
  DeleteObject(buffer);
  DeleteDC(dc);
  EndPaint(h, &ps);
}
LRESULT CALLBACK tile(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR,
                      DWORD_PTR) {
  if (msg == WM_PAINT) {
    paintBoard(h);
    return 0;
  }
  if (msg == WM_ERASEBKGND)
    return 1;
  if (msg == WM_LBUTTONDOWN) {
    int r = board.begin(GET_X_LPARAM(l), GET_Y_LPARAM(l));
    if (r >= 0) {
      if (current() != r)
        choose(r);
      SetCapture(h);
      refresh();
    }
    return 0;
  }
  if (msg == WM_MOUSEMOVE && board.dragging()) {
    board.dx = GET_X_LPARAM(l) - board.startX;
    board.dy = GET_Y_LPARAM(l) - board.startY;
    InvalidateRect(h, nullptr, FALSE);
    return 0;
  }
  if (msg == WM_LBUTTONUP && GetCapture() == h) {
    bool ok = board.finish(GET_X_LPARAM(l) - board.startX,
                           GET_Y_LPARAM(l) - board.startY);
    ReleaseCapture();
    refresh();
    if (!ok)
      placementError();
    return 0;
  }
  if (msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) {
    board.cancel();
    InvalidateRect(h, nullptr, FALSE);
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
  displaySize();
  auto panel = widget(20, L"STATIC", L"屏幕排列", 260, 58, 528, 310, SS_NOTIFY);
  SetWindowSubclass(panel, tile, 1, 0);
  button(21, L"还原排列", 677, 12);
  for (int i = 0; i < 4; i++) {
    button(30 + i, L"", 260, 422 + i * 42, 528, 38);
    button(60 + i, names[i], 820 + i * 64, 105, 60);
  }
  label(104, L"", 260, 379, 540, 40);
  label(50, L"", 820, 56, 263, 44);
  label(105, L"宽                 高                速度 ×", 820, 150, 275);
  for (int i = 0; i < 3; i++)
    widget(51 + i, L"EDIT", L"", 820 + i * 88, 179, 80, 30);
  button(54, L"暂停", 820, 225, 122);
  button(55, L"重试", 953, 225, 122);
  button(58, L"应用尺寸和速度", 820, 269, 255);
  label(106, L"主屏 / 设备长边 mm（0 关闭）", 820, 312, 272);
  widget(64, L"EDIT", L"", 820, 340, 70, 29, ES_NUMBER);
  widget(65, L"EDIT", L"", 899, 340, 70, 29, ES_NUMBER);
  button(66, L"校准", 979, 340, 96, 29);
  label(59, L"发送文字将覆盖 Android 剪贴板", 820, 382, 270, 30);
  widget(56, L"EDIT", L"", 820, 414, 255, 88,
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
  if (id == 66) {
    auto mm = [](const wstring &s) {
      return s.empty() || s.size() > 4 ||
                     s.find_first_not_of(L"0123456789") != wstring::npos
                 ? -1
                 : _wtoi(s.c_str());
    };
    if (!hub_calibrate(r, mm(text(64)), mm(text(65))))
      MessageBox(root, L"请输入主屏和设备长边 20–5000 mm，或均填 0",
                 L"检查校准参数", MB_OK);
  }
  if (id == 21)
    hub_reset_layout();
  if (id >= 30 && id < 34)
    choose(id - 30);
  if (id == 54 || id == 55)
    hub_enable(r, id == 55 || !hub_enabled(r));
  if (id == 57 && hub_send(r, utf(text(56).c_str()).c_str()))
    set(56, L"");
  if (id == 58 && !hub_adjust(r, _wtoi(text(51).c_str()),
                              _wtoi(text(52).c_str()), _wtof(text(53).c_str())))
    MessageBox(root, L"宽高 1–32767，速度 0.25–3.00", L"检查参数", MB_OK);
  if (id >= 60 && id < 64 && !hub_center(r, id - 60))
    placementError();
  refresh();
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
  case WM_CREATE:
    root = h;
    build();
    return 0;
  case WM_DISPLAYCHANGE:
  case WM_SETTINGCHANGE:
    displaySize();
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
           (utf(_wgetenv(L"LOCALAPPDATA")) + "\\PtrRelay").c_str());
  hub_clipboard(clipboard);
  WNDCLASS c{};
  c.hInstance = instance;
  c.lpfnWndProc = proc;
  c.lpszClassName = L"PtrRelay";
  c.hCursor = LoadCursor(nullptr, IDC_ARROW);
  c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
  RegisterClass(&c);
  auto h = CreateWindow(
      c.lpszClassName, L"PtrRelay",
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
