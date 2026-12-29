#include "hub.h"
#include <cstdlib>
#include <filesystem>
#include <gtk/gtk.h>
#include <map>
#include <string>
namespace {
using std::string;
GtkWidget *window, *toggle, *canvas, *clients, *logView, *notice, *editor,
    *details, *settings, *mode, *paste;
GtkWidget *slots[4], *items[4], *speed, *width, *height, *enable;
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
int occupant(int edge) {
  for (int i = 0; i < hub_count(); i++)
    if (hub_edge(i) == edge)
      return i;
  return -1;
}
void selectDevice(int row) {
  if (row < 0)
    return;
  selected = hub_id(row);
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
  gtk_widget_set_visible(canvas, !*hub_get("host"));
  for (int i = 0; i < 4; i++) {
    auto r = occupant(i);
    string t = r < 0 ? string(labels[i]) + "侧空位"
                     : string(hub_id(r)) + "\n" + hub_status(r);
    gtk_button_set_label(GTK_BUTTON(slots[i]), t.c_str());
    gtk_widget_set_visible(items[i], i < hub_count());
    if (i < hub_count())
      gtk_button_set_label(
          GTK_BUTTON(items[i]),
          (string(hub_id(i)) + "  ·  " + hub_status(i)).c_str());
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
  gtk_window_set_title(GTK_WINDOW(window), "UniControlHub");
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
  canvas = append(root, gtk_grid_new());
  auto grid = GTK_GRID(canvas);
  gtk_grid_set_column_spacing(grid, 10);
  gtk_grid_set_row_spacing(grid, 10);
  gtk_widget_set_halign(canvas, GTK_ALIGN_CENTER);
  gtk_grid_attach(grid, gtk_label_new("这台电脑"), 1, 1, 1, 1);
  int xs[] = {0, 2, 1, 1}, ys[] = {1, 1, 0, 2};
  clients = box(root);
  for (int i = 0; i < 4; i++) {
    slots[i] = gtk_button_new();
    gtk_widget_set_size_request(slots[i], 205, 84);
    gtk_grid_attach(grid, slots[i], xs[i], ys[i], 1, 1);
    g_signal_connect(slots[i], "clicked",
                     G_CALLBACK(+[](GtkButton *, gpointer data) {
                       selectDevice(occupant(GPOINTER_TO_INT(data)));
                       refresh();
                     }),
                     GINT_TO_POINTER(i));
    auto drag = gtk_drag_source_new();
    gtk_drag_source_set_actions(drag, GDK_ACTION_MOVE);
    g_signal_connect(drag, "prepare",
                     G_CALLBACK(+[](GtkDragSource *, double, double,
                                    gpointer data) -> GdkContentProvider * {
                       auto r = occupant(GPOINTER_TO_INT(data));
                       return r < 0 ? nullptr
                                    : gdk_content_provider_new_typed(
                                          G_TYPE_STRING, hub_id(r));
                     }),
                     GINT_TO_POINTER(i));
    gtk_widget_add_controller(slots[i], GTK_EVENT_CONTROLLER(drag));
    auto drop = gtk_drop_target_new(G_TYPE_STRING, GDK_ACTION_MOVE);
    g_signal_connect(drop, "drop",
                     G_CALLBACK(+[](GtkDropTarget *, const GValue *v, double,
                                    double, gpointer data) -> gboolean {
                       for (int r = 0; r < hub_count(); r++)
                         if (string(hub_id(r)) == g_value_get_string(v)) {
                           hub_place(r, GPOINTER_TO_INT(data));
                           refresh();
                           return true;
                         }
                       return false;
                     }),
                     GINT_TO_POINTER(i));
    gtk_widget_add_controller(slots[i], GTK_EVENT_CONTROLLER(drop));
    items[i] = append(clients, gtk_button_new());
    g_signal_connect(items[i], "clicked",
                     G_CALLBACK(+[](GtkButton *, gpointer data) {
                       selectDevice(GPOINTER_TO_INT(data));
                       refresh();
                     }),
                     GINT_TO_POINTER(i));
  }
  label(root,
        "Ctrl + Alt + Home   返回本机      1 / 2 / 3 / 4   左 / 右 / 上 / 下");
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
    auto b = append(actions, gtk_button_new_with_label(labels[i]));
    g_signal_connect(b, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
                       hub_place(current(), GPOINTER_TO_INT(data));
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
           (string(g_get_user_config_dir()) + "/UniControlHub").c_str());
  auto app =
      gtk_application_new("app.unicontrolhub.native", G_APPLICATION_FLAGS_NONE);
  g_signal_connect(app, "activate", G_CALLBACK(activate), nullptr);
  int status = g_application_run(G_APPLICATION(app), argc, argv);
  hub_shutdown();
  g_object_unref(app);
  return status;
}
