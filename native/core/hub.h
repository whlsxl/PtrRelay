#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// All functions and callbacks run on the platform UI thread.
void hub_init(const char *resources, const char *settings);
void hub_tick(void);
// Local macOS capture. -1 is the host, -2 means no crossing.
int hub_focus(int row, int x, int y);
int hub_active(void);
void hub_release(void);
int hub_cross(int side, int offset, int *x, int *y);
void hub_overflow(int dx, int dy);
void hub_bt_display(const char *id, int w, int h, int dpi);
const char *hub_channel(int row);
void hub_motion(int x, int y);
void hub_button(int button, int down);
void hub_scroll(int ticks);
void hub_caps(int recovery);
void hub_key(int key, int mods, int physical, int action);
void hub_shutdown(void);
int hub_running(void);
void hub_start(int enabled);
void hub_refresh(void);
const char *hub_adb_path(void);
const char *hub_get(const char *key);
void hub_set(const char *key, const char *value);
const char *hub_log(void);
void hub_clear(void);
int hub_count(void);
const char *hub_id(int row);
const char *hub_name(int row);
const char *hub_status(int row);
int hub_edge(int row);
int hub_enabled(int row);
int hub_ready(int row);
int hub_online(int row);
int hub_width(int row);
int hub_height(int row);
double hub_speed(int row);
// A dock is a host side (left, right, top, bottom) and logical offset.
void hub_display(int width, int height);
int hub_layout_valid(void);
typedef struct {
  int x, y, width, height, attached;
} HubRect;
HubRect hub_rect(int row);
// Long edge of visible area in millimetres. Zero selects logical sizing.
int hub_mm(int row); // -1 = host
int hub_calibrate(int row, int host_mm, int device_mm);
int hub_side(int row);
int hub_offset(int row);
int hub_dock(int row, int side, int offset);
// Drop center in logical units, relative to the host top-left.
int hub_drop(int row, double centerX, double centerY);
int hub_center(int row, int side);
void hub_reset_layout(void);
void hub_place(int row, int edge);
void hub_enable(int row, int enabled);
int hub_adjust(int row, int width, int height, double speed);
int hub_send(int row, const char *text);
void hub_request_clipboard(void (*request)(const char *id));
// Opt-in for a single connected ADB session. No text is persisted.
void hub_clip_receive(void (*receive)(const char *base64));
int hub_sync(int row, int enabled);
int hub_sync_row(void);
int hub_copy(int row, const char *text);
int hub_literal(int row, int enabled);
int hub_aligned(int row);
int hub_uhid(int row);
int hub_literal_enabled(int row);
void hub_clipboard(const char *(*readText)(void));
void hub_route(const char *identity, const char *endpoint, int wired);
int hub_route_failed(const char *identity);
int hub_backup(const char *identity, const char *key);
int hub_bluetooth_name(const char *id, const char *name);
void hub_ble(const char *id, int connected,
             void (*send)(const char *, const uint8_t *, int));
const uint8_t *hub_descriptor(int *length);
#ifdef __cplusplus
}
#endif
