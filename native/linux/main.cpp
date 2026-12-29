#include "board.hpp"
#include <cstdlib>
#include <filesystem>
#include <gtk/gtk.h>
#ifdef GDK_WINDOWING_X11
#include <gdk/x11/gdkx.h>
#endif
#include <map>
#include <string>
namespace {
using std::string;
GtkWidget *window, *toggle, *canvas, *clients, *logView, *notice, *editor,
    *details, *settings, *mode, *paste;
GtkWidget *hostMM, *deviceMM;
GtkWidget *drawing, *placement, *direction[4], *items[4], *speed, *width,
    *height, *enable;
std::map<string, GtkWidget *> fields, checks;
const char *labels[] = {"左", "右", "上", "下"};
string selected, lastLog;
int current() {
  for (int i = 0; i < hub_count(); i++)
    if (selected == hub_id(i))
      return i;
  return -1;
}
GtkWidget *box(GtkWidget *parent, bool horizontal = false) {
  auto w = gtk_box_new(
      horizontal ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL, 10);
  if (parent)
    gtk_box_append(GTK_BOX(parent), w);
  return w;
}
GtkWidget *append(GtkWidget *b, GtkWidget *w) {
  gtk_box_append(GTK_BOX(b), w);
  return w;
}
void label(GtkWidget *b, const char *t) {
  auto w = append(b, gtk_label_new(t));
  gtk_widget_set_halign(w, GTK_ALIGN_START);
}
GtkWidget *button(GtkWidget *b, const char *t, void (*action)()) {
  auto w = gtk_button_new_with_label(t);
  g_signal_connect_swapped(w, "clicked", G_CALLBACK(action), nullptr);
  if (b)
    append(b, w);
  return w;
}
GtkWidget *field(GtkWidget *b, const char *t, const char *v) {
  auto row = box(b, true);
  label(row, t);
  auto w = append(row, gtk_entry_new());
  gtk_editable_set_text(GTK_EDITABLE(w), v);
  gtk_widget_set_hexpand(w, true);
  return w;
}
const char *value(GtkWidget *w) {
  return gtk_editable_get_text(GTK_EDITABLE(w));
}
uch::layout::Board board;
int hostW = 0, hostH = 0;
void displaySize() {
  auto display = gtk_widget_get_display(window);
  GdkMonitor *monitor = nullptr;
#ifdef GDK_WINDOWING_X11
  if (GDK_IS_X11_DISPLAY(display))
    monitor = gdk_x11_display_get_primary_monitor(display);
#endif
  auto first =
      monitor ? nullptr
              : g_list_model_get_item(gdk_display_get_monitors(display), 0);
  if (first)
    monitor = GDK_MONITOR(first);
  if (!monitor)
    return;
  GdkRectangle geometry{};
  gdk_monitor_get_geometry(monitor, &geometry);
  if (first)
    g_object_unref(first);
  if (hostW != geometry.width || hostH != geometry.height) {
    board.cancel();
    hostW = geometry.width;
    hostH = geometry.height;
    hub_display(hostW, hostH);
  }
}
void paint(GtkDrawingArea *, cairo_t *cr, int w, int h, gpointer) {
  board.fit(w, h, hostW, hostH);
  cairo_set_source_rgba(cr, 0.45, 0.50, 0.60, 0.12);
  cairo_paint(cr);
  for (int layer = 0; layer <= 1; ++layer)
    for (auto &tile : board.tiles) {
      bool moving = board.dragging() && tile.row == board.dragRow;
      if (moving != (layer == 1))
        continue;
      auto t = board.preview(tile);
      cairo_save(cr);
      cairo_rectangle(cr, t.x, t.y, t.width, t.height);
      cairo_clip(cr);
      if (t.row < 0)
        cairo_set_source_rgb(cr, 0.05, 0.45, 0.47);
      else if (t.id == selected)
        cairo_set_source_rgb(cr, 0.16, 0.31, 0.69);
      else
        cairo_set_source_rgb(cr, 0.33, 0.36, 0.65);
      cairo_paint(cr);
      auto caption =
          t.row < 0 ? std::to_string(hostW) + " × " + std::to_string(hostH)
                    : "#" + std::to_string(t.number) + " " + hub_name(t.row);
      auto layout = gtk_widget_create_pango_layout(drawing, caption.c_str());
      pango_layout_set_width(layout, int(t.width * PANGO_SCALE));
      pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
      pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
      int tw, th;
      pango_layout_get_pixel_size(layout, &tw, &th);
      cairo_move_to(cr, t.x + (t.width - tw) / 2, t.y + (t.height - th) / 2);
      cairo_set_source_rgb(cr, 1, 1, 1);
      pango_cairo_show_layout(cr, layout);
      g_object_unref(layout);
      cairo_restore(cr);
    }
}
void moveResult(bool ok) {
  gtk_label_set_text(GTK_LABEL(placement),
                     ok ? "拖动屏幕靠边 · 相对鼠标模式下落点近似"
                        : "设备不可用、位置重叠或接缝太短，请重新排列。");
  gtk_widget_queue_draw(drawing);
}
void selectDevice(int row) {
  if (row < 0)
    return;
  selected = hub_id(row);
  gtk_editable_set_text(GTK_EDITABLE(hostMM),
                        std::to_string(hub_mm(-1)).c_str());
  gtk_editable_set_text(GTK_EDITABLE(deviceMM),
                        std::to_string(hub_mm(row)).c_str());
  gtk_editable_set_text(GTK_EDITABLE(width),
                        std::to_string(hub_width(row)).c_str());
  gtk_editable_set_text(GTK_EDITABLE(height),
                        std::to_string(hub_height(row)).c_str());
  gtk_range_set_value(GTK_RANGE(speed), hub_speed(row));
  gtk_widget_set_visible(paste, selected.rfind("ADB ", 0) == 0);
  gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(editor)), "",
                           -1);
}
void refresh() {
  gtk_button_set_label(GTK_BUTTON(toggle),
                       hub_running() ? "停止服务" : "启动服务");
  gtk_widget_set_sensitive(settings, !hub_running());
  bool local = !*hub_get("host");
  gtk_widget_set_visible(canvas, local);
  if (local) {
    displaySize();
    static bool previousValid = true;
    bool valid = hub_layout_valid();
    if (!valid)
      gtk_label_set_text(GTK_LABEL(placement),
                         "位置冲突，边缘切换暂停。请还原排列或调整尺寸。");
    else if (!previousValid)
      moveResult(true);
    previousValid = valid;
    gtk_widget_queue_draw(drawing);
  }
  for (int i = 0; i < 4; i++) {
    gtk_widget_set_visible(direction[i], local);
    gtk_widget_set_sensitive(direction[i],
                             hub_online(current()) && hub_enabled(current()));
    gtk_widget_set_visible(items[i], i < hub_count());
    if (i < hub_count())
      gtk_button_set_label(GTK_BUTTON(items[i]),
                           ("#" + std::to_string(hub_edge(i) + 1) + "  " +
                            hub_name(i) + "  ·  " + hub_status(i))
                               .c_str());
  }
  auto r = current();
  gtk_widget_set_visible(details, r >= 0);
  if (r >= 0) {
    gtk_button_set_label(GTK_BUTTON(enable), hub_enabled(r) ? "暂停" : "恢复");
    gtk_frame_set_label(GTK_FRAME(details), selected.c_str());
  }
  if (lastLog != hub_log()) {
    lastLog = hub_log();
    gtk_label_set_text(GTK_LABEL(notice),
                       lastLog.substr(0, lastLog.find('\n')).c_str());
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(logView)),
                             lastLog.c_str(), -1);
  }
}
void activate(GtkApplication *app, gpointer) {
  if (window) {
    gtk_window_present(GTK_WINDOW(window));
    return;
  }
  window = gtk_application_window_new(app);
  hub_request_clipboard([](const char *id) {
    gdk_clipboard_read_text_async(
        gtk_widget_get_clipboard(window), nullptr,
        [](GObject *object, GAsyncResult *result, gpointer data) {
          auto target = static_cast<string *>(data);
          auto text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(object),
                                                     result, nullptr);
          if (text) {
            for (int i = 0; i < hub_count(); ++i)
              if (*target == hub_id(i) && hub_ready(i))
                hub_send(i, text);
            g_free(text);
          }
          delete target;
        },
        new string(id));
  });
  gtk_window_set_title(GTK_WINDOW(window), "PtrRelay");
  gtk_window_set_default_size(GTK_WINDOW(window), 1000, 720);
  auto header = gtk_header_bar_new();
  gtk_window_set_titlebar(GTK_WINDOW(window), header);
  toggle = button(nullptr, "启动服务", [] {
    hub_start(!hub_running());
    refresh();
  });
  gtk_widget_add_css_class(toggle, "suggested-action");
  gtk_header_bar_pack_end(GTK_HEADER_BAR(header), toggle);
  gtk_header_bar_pack_start(GTK_HEADER_BAR(header),
                            button(nullptr, "刷新", [] { hub_refresh(); }));
  auto scroll = gtk_scrolled_window_new();
  gtk_window_set_child(GTK_WINDOW(window), scroll);
  auto root = box(nullptr);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), root);
  gtk_widget_set_halign(root, GTK_ALIGN_CENTER);
  gtk_widget_set_margin_top(root, 22);
  gtk_widget_set_margin_bottom(root, 22);
  notice = append(root, gtk_label_new(""));
  gtk_label_set_wrap(GTK_LABEL(notice), true);
  canvas = box(root);
  auto toolbar = box(canvas, true);
  placement =
      append(toolbar, gtk_label_new("拖动屏幕靠边 · 相对鼠标模式下落点近似"));
  gtk_widget_set_hexpand(placement, true);
  gtk_widget_set_halign(placement, GTK_ALIGN_START);
  button(toolbar, "还原排列", [] {
    board.cancel();
    hub_reset_layout();
    moveResult(true);
  });
  drawing = append(canvas, gtk_drawing_area_new());
  gtk_widget_set_size_request(drawing, 650, 280);
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(drawing), paint, nullptr,
                                 nullptr);
  auto drag = gtk_gesture_drag_new();
  g_signal_connect(
      drag, "drag-begin",
      G_CALLBACK(+[](GtkGestureDrag *, double x, double y, gpointer) {
        int r = board.begin(x, y);
        if (r >= 0 && r != current())
          selectDevice(r);
        gtk_widget_queue_draw(drawing);
      }),
      nullptr);
  g_signal_connect(
      drag, "drag-update",
      G_CALLBACK(+[](GtkGestureDrag *, double x, double y, gpointer) {
        if (!board.dragging())
          return;
        board.dx = x;
        board.dy = y;
        gtk_widget_queue_draw(drawing);
      }),
      nullptr);
  g_signal_connect(
      drag, "drag-end",
      G_CALLBACK(+[](GtkGestureDrag *, double x, double y, gpointer) {
        if (board.dragging())
          moveResult(board.finish(x, y));
      }),
      nullptr);
  g_signal_connect(drag, "cancel",
                   G_CALLBACK(+[](GtkGesture *, GdkEventSequence *, gpointer) {
                     board.cancel();
                     gtk_widget_queue_draw(drawing);
                   }),
                   nullptr);
  gtk_widget_add_controller(drawing, GTK_EVENT_CONTROLLER(drag));
  label(canvas,
        "Ctrl + Alt + Home 返回本机　　Ctrl + Alt + 1–4 按设备编号切换");
  clients = box(root);
  for (int i = 0; i < 4; i++) {
    items[i] = append(clients, gtk_button_new());
    g_signal_connect(items[i], "clicked",
                     G_CALLBACK(+[](GtkButton *, gpointer data) {
                       selectDevice(GPOINTER_TO_INT(data));
                       refresh();
                     }),
                     GINT_TO_POINTER(i));
  }

  details = append(root, gtk_frame_new("设备"));
  auto panel = box(nullptr);
  gtk_frame_set_child(GTK_FRAME(details), panel);
  auto actions = box(panel, true);
  enable = button(actions, "暂停", [] {
    auto r = current();
    hub_enable(r, !hub_enabled(r));
  });
  button(actions, "立即重试", [] { hub_enable(current(), 1); });
  for (int i = 0; i < 4; i++) {
    auto b = direction[i] =
        append(actions, gtk_button_new_with_label(labels[i]));
    g_signal_connect(b, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
                       moveResult(hub_center(current(), GPOINTER_TO_INT(data)));
                     }),
                     GINT_TO_POINTER(i));
  }
  auto size = box(panel, true);
  width = field(size, "宽", "");
  height = field(size, "高", "");
  speed = append(panel, gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL,
                                                 0.25, 3, 0.25));
  gtk_scale_set_draw_value(GTK_SCALE(speed), true);
  button(size, "应用尺寸与速度", [] {
    if (!hub_adjust(current(), atoi(value(width)), atoi(value(height)),
                    gtk_range_get_value(GTK_RANGE(speed))))
      gtk_label_set_text(GTK_LABEL(notice), "宽高应为 1–32767");
  });
  auto calibration = box(panel, true);
  hostMM = field(calibration, "主屏长边 mm", "0");
  deviceMM = field(calibration, "设备长边 mm", "0");
  button(calibration, "校准（0 关闭）", [] {
    auto mm = [](string s) {
      return s.empty() || s.size() > 4 ||
                     s.find_first_not_of("0123456789") != string::npos
                 ? -1
                 : atoi(s.c_str());
    };
    bool ok = hub_calibrate(current(), mm(value(hostMM)), mm(value(deviceMM)));
    gtk_label_set_text(GTK_LABEL(notice),
                       ok ? "已更新校准" : "请填写两项 20–5000 mm 或均填 0");
  });
  paste = box(panel);
  editor = append(paste, gtk_text_view_new());
  gtk_widget_set_size_request(editor, -1, 62);
  button(paste, "发送到 Android · 将覆盖剪贴板（最多 64 KiB）", [] {
    auto buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(editor));
    GtkTextIter a, b;
    gtk_text_buffer_get_bounds(buf, &a, &b);
    auto text = gtk_text_buffer_get_text(buf, &a, &b, false);
    if (hub_send(current(), text))
      gtk_text_buffer_set_text(buf, "", -1);
    g_free(text);
  });
  auto exp = append(root, gtk_expander_new("连接设置 · 停止服务后可修改"));
  settings = box(nullptr);
  gtk_expander_set_child(GTK_EXPANDER(exp), settings);
  const char *modes[] = {"UHID · ADB", "AOA · USB", nullptr};
  mode = append(settings, gtk_drop_down_new_from_strings(modes));
  gtk_drop_down_set_selected(GTK_DROP_DOWN(mode),
                             string(hub_get("mode")) == "AOA");
  for (auto &[k, title] :
       std::map<string, string>{{"host", "外部 IPv4（留空使用内置服务）"},
                                {"port", "服务端口"},
                                {"name", "客户端名"},
                                {"uhid", "UHID 端口"},
                                {"lock", "锁鼠快捷键"}})
    fields[k] = field(settings, title.c_str(), hub_get(k.c_str()));
  for (auto &[k, title] :
       std::map<string, string>{{"invert", "反向滚动"},
                                {"autoUSB", "自动检测 USB"},
                                {"autostart", "启动时开启服务"}}) {
    auto c = checks[k] =
        append(settings, gtk_check_button_new_with_label(title.c_str()));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(c),
                                *hub_get(k.c_str()) == '1');
  }
  button(settings, "保存设置", [] {
    for (auto &[k, w] : fields)
      hub_set(k.c_str(), value(w));
    for (auto &[k, w] : checks)
      hub_set(k.c_str(),
              gtk_check_button_get_active(GTK_CHECK_BUTTON(w)) ? "1" : "0");
    hub_set("mode",
            gtk_drop_down_get_selected(GTK_DROP_DOWN(mode)) ? "AOA" : "UHID");
    gtk_label_set_text(GTK_LABEL(notice), "设置已保存");
  });
  auto logs = append(root, gtk_expander_new("诊断日志"));
  auto logBox = box(nullptr);
  gtk_expander_set_child(GTK_EXPANDER(logs), logBox);
  logView = append(logBox, gtk_text_view_new());
  gtk_text_view_set_editable(GTK_TEXT_VIEW(logView), false);
  button(logBox, "复制日志", [] {
    gdk_clipboard_set_text(gtk_widget_get_clipboard(window), hub_log());
  });
  button(logBox, "清空日志", [] { hub_clear(); });
  refresh();
  gtk_window_present(GTK_WINDOW(window));
  g_timeout_add(
      8,
      +[](gpointer) -> gboolean {
        static unsigned n = 0;
        hub_tick();
        if (++n % 32 == 0)
          refresh();
        return G_SOURCE_CONTINUE;
      },
      nullptr);
}
} // namespace
int main(int argc, char **argv) {
  auto dir = std::filesystem::canonical("/proc/self/exe").parent_path();
  hub_init(dir.c_str(),
           (string(g_get_user_config_dir()) + "/PtrRelay").c_str());
  auto app = gtk_application_new("io.github.whlsxl.ptrrelay",
                                 G_APPLICATION_FLAGS_NONE);
  g_signal_connect(app, "activate", G_CALLBACK(activate), nullptr);
  int status = g_application_run(G_APPLICATION(app), argc, argv);
  hub_shutdown();
  g_object_unref(app);
  return status;
}
