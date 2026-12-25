/* wm.c - window manager checks for BX: wm.exe [l|B]
 *
 * An X client that sets hints and sends the EWMH messages, and looks at both
 * sides: the X properties and events, and the Win32 windows of its own
 * process (BX runs in it). Mouse input is made with mouse_event, so the
 * native move and size loops run as with a real mouse. BX only.
 *
 * Two things depend on whether Wine's own display has a window manager
 * (BX_TEST_WM=1 says it has): with one, Wine hands the move and size loops to
 * it, where mouse_event does not reach; without one, Wine takes a window that
 * leaves fullscreen out of the maximized state by itself. */
#include "xproto.h"

typedef void *HWND_;
typedef struct { int left, top, right, bottom; } RECT_;
typedef struct { int x, y; } POINT_;
HWND_ __stdcall FindWindowW(const uint16_t *cls, const uint16_t *title);
int __stdcall IsZoomed(HWND_);
int __stdcall IsIconic(HWND_);
int __stdcall IsWindowVisible(HWND_);
HWND_ __stdcall GetForegroundWindow(void);
HWND_ __stdcall GetWindow(HWND_, unsigned);
int __stdcall GetWindowRect(HWND_, RECT_ *);
int __stdcall GetClientRect(HWND_, RECT_ *);
int __stdcall ClientToScreen(HWND_, POINT_ *);
long long __stdcall GetWindowLongPtrW(HWND_, int);
int __stdcall SetCursorPos(int, int);
void __stdcall mouse_event(unsigned, unsigned, unsigned, unsigned, unsigned long long);
int __stdcall ShowWindow(HWND_, int);
int __stdcall PostMessageW(HWND_, unsigned, unsigned long long, long long);
int __stdcall GetLayeredWindowAttributes(HWND_, unsigned *, uint8_t *, unsigned *);
long long __stdcall SendMessageW(HWND_, unsigned, unsigned long long, long long);

static int npass, nfail, has_wm;
#define CHECK(name, cond, ...)                 \
  do {                                         \
    if (cond) {                                \
      npass++;                                 \
    } else {                                   \
      nfail++;                                 \
      printf("FAIL %s: ", name);               \
      printf(__VA_ARGS__);                     \
      printf("\n");                            \
    }                                          \
  } while (0)

static uint32_t at(xc *c, const char *n) { return xc_intern(c, n, 0); }

/* a property as 32-bit items; the count, -1 if it does not exist */
static int prop(xc *c, uint32_t w, const char *name, uint32_t *v, int max) {
  uint32_t a = at(c, name);
  rq_begin(c, 20, 0);
  rq32(c, w);
  rq32(c, a);
  rq32(c, 0);
  rq32(c, 0);
  rq32(c, 1000);
  unsigned char *r = xc_reply(c, rq_send(c));
  if (!r)
    return -1;
  int n = x32(c, r + 8) ? (int)x32(c, r + 16) : -1;
  for (int i = 0; i < n && i < max; i++)
    v[i] = x32(c, r + 32 + 4 * i);
  free(r);
  return n;
}
static int has_atom(xc *c, uint32_t w, const char *name, const char *atom) {
  uint32_t v[128], a = at(c, atom);
  int n = prop(c, w, name, v, 128);
  for (int i = 0; i < n && i < 128; i++)
    if (v[i] == a)
      return 1;
  return 0;
}
static int state(xc *c, uint32_t w, const char *s) {
  char b[64];
  snprintf(b, sizeof b, "_NET_WM_STATE_%s", s);
  return has_atom(c, w, "_NET_WM_STATE", b);
}

static void message(xc *c, uint32_t w, const char *type, uint32_t a, uint32_t b, uint32_t d, uint32_t e, uint32_t f) {
  uint32_t t = at(c, type);
  rq_begin(c, 25, 0);
  rq32(c, c->root);
  rq32(c, 0x180000);
  rq8(c, 33);
  rq8(c, 32);
  rq16(c, 0);
  rq32(c, w);
  rq32(c, t);
  rq32(c, a);
  rq32(c, b);
  rq32(c, d);
  rq32(c, e);
  rq32(c, f);
  rq_send(c);
  xc_sync(c);
}
static void wmstate(xc *c, uint32_t w, int action, const char *s1, const char *s2) {
  char b[64];
  snprintf(b, sizeof b, "_NET_WM_STATE_%s", s1);
  uint32_t a1 = at(c, b), a2 = 0;
  if (s2) {
    snprintf(b, sizeof b, "_NET_WM_STATE_%s", s2);
    a2 = at(c, b);
  }
  message(c, w, "_NET_WM_STATE", (uint32_t)action, a1, a2, 1, 0);
}

static HWND_ hwnd_of(const char *title) {
  uint16_t t[64];
  int i = 0;
  for (; title[i] && i < 63; i++)
    t[i] = (uint16_t)title[i];
  t[i] = 0;
  return FindWindowW((const uint16_t *)u"AndoCBXWindow", t);
}
/* the client area in X coordinates (the virtual screen starts at 0,0 here) */
static RECT_ client(HWND_ h) {
  RECT_ r = {0, 0, 0, 0};
  POINT_ o = {0, 0};
  GetClientRect(h, &r);
  ClientToScreen(h, &o);
  r.left += o.x;
  r.right += o.x;
  r.top += o.y;
  r.bottom += o.y;
  return r;
}

typedef struct win {
  uint32_t id;
  HWND_ h;
  const char *title;
} win;

static win newwin(xc *c, const char *title, int x, int y, int w, int h, int override) {
  win k = {xc_id(c), NULL, title};
  uint32_t v[] = {0x406080, (uint32_t)override, 0x420000 | 0x8000 | 0x4c | 0x3};
  xc_create_window(c, k.id, c->root, x, y, w, h, 0, 1, 0x2 | 0x200 | 0x800, v);
  xc_change_property(c, 0, k.id, 39, 31, 8, title, (uint32_t)strlen(title));
  return k;
}
static void settle(xc *c) {
  for (int i = 0; i < 6; i++) {
    xc_sync(c);
    usleep(15000);
  }
}
/* A window manager takes its time on a busy machine: waits up to 3 s for cond. */
#define SETTLE_UNTIL(cond)                   \
  for (int tries = 0; tries < 30; tries++) { \
    settle(c);                               \
    geometry(c, k.id, g);                    \
    if (cond)                                \
      break;                                 \
  }
static void map(xc *c, win *k) {
  xc_simple(c, 8, k->id);
  settle(c);
  k->h = hwnd_of(k->title);
}
static void setp(xc *c, uint32_t w, const char *p, const char *type, const uint32_t *v, int n) {
  xc_change_property(c, 0, w, at(c, p), at(c, type), 32, v, (uint32_t)n);
}
static void geometry(xc *c, uint32_t w, int g[4]) {
  unsigned char *r = xc_reply(c, xc_simple(c, 14, w));
  for (int i = 0; i < 4; i++)
    g[i] = r ? (int16_t)x16(c, r + 12 + 2 * i) : -1;
  free(r);
}
static void size_hints(xc *c, uint32_t w, const uint32_t v[18]) { xc_change_property(c, 0, w, 40, 41, 32, v, 18); }

static void t_root(xc *c) {
  uint32_t v[128], w[4];
  int n = prop(c, c->root, "_NET_SUPPORTED", v, 128);
  CHECK("root.supported", n > 40 && has_atom(c, c->root, "_NET_SUPPORTED", "_NET_WM_STATE_FULLSCREEN") &&
                              has_atom(c, c->root, "_NET_SUPPORTED", "_NET_WM_MOVERESIZE"), "%d atoms", n);
  n = prop(c, c->root, "_NET_SUPPORTING_WM_CHECK", w, 4);
  uint32_t self = 0;
  CHECK("root.check", n == 1 && prop(c, w[0], "_NET_SUPPORTING_WM_CHECK", &self, 1) == 1 && self == w[0], "no check window");
  n = prop(c, c->root, "_NET_WORKAREA", w, 4);
  CHECK("root.workarea", n == 4 && w[2] > 100 && w[3] > 100 && w[2] <= c->sw && w[3] <= c->sh, "%d: %u %u %u %u", n, w[0],
        w[1], w[2], w[3]);
}

/* RESOURCE_MANAGER: there, right, and following a change of DPI */
static char *resources(xc *c) {
  rq_begin(c, 20, 0);
  rq32(c, c->root);
  rq32(c, 23);
  rq32(c, 0);
  rq32(c, 0);
  rq32(c, 1000);
  unsigned char *r = xc_reply(c, rq_send(c));
  char *s = calloc(1, 4001);
  if (r)
    memcpy(s, r + 32, x32(c, r + 16));
  free(r);
  return s;
}
static void t_desktop(xc *c) {
  char *s = resources(c);
  CHECK("desktop.resources", strstr(s, "Xft.dpi:\t96\n") && strstr(s, "Xft.antialias:") && strstr(s, "Xft.rgba:") &&
                                 strstr(s, "Xcursor.size:\t24\n"), "[%s]", s);
  uint32_t mask = 0x400000 | 0x80000;
  uint32_t mm = x16(c, c->setup + 40 + ((x16(c, c->setup + 24) + 3u) & ~3u) + 8 * c->setup[29] + 24);
  CHECK("desktop.millimetres", mm > 100 && c->sw * 254 / (mm * 10) > 60 && c->sw * 254 / (mm * 10) < 200, "%u mm", mm);
  /* a client's own setting stays, BX's follow */
  size_t n = strlen(s);
  s = realloc(s, n + 40);
  strcpy(s + n, "XTerm*foreground:\tred\n");
  xc_change_property(c, 0, c->root, 23, 31, 8, s, (uint32_t)strlen(s));
  win k = newwin(c, "dpi", 100, 100, 200, 150, 0);
  map(c, &k);
  rq_begin(c, 2, 0);
  rq32(c, c->root);
  rq32(c, 0x800);
  rq32(c, mask);
  rq_send(c);
  xc_sync(c);
  xc_drop_events(c);
  RECT_ r = {0, 0, 200, 200};
  SendMessageW(k.h, 0x02e0, 144 << 16 | 144, (long long)&r);
  unsigned char ev[32];
  int got = 0;
  while (xc_event(c, 28, ev, 500))
    got |= x32(c, ev + 8) == 23;
  free(s);
  s = resources(c);
  int g[4];
  geometry(c, k.id, g);
  CHECK("desktop.dpi_change", got && strstr(s, "Xft.dpi:\t144\n") && !strstr(s, "Xft.dpi:\t96") && strstr(s, "XTerm*foreground:\tred\n") &&
                                  g[2] == 200, "notify %d [%s]", got, s);
  SendMessageW(k.h, 0x02e0, 96 << 16 | 96, (long long)&r);
  free(s);
  mask = 0;
  rq_begin(c, 2, 0);
  rq32(c, c->root);
  rq32(c, 0x800);
  rq32(c, mask);
  rq_send(c);
  xc_simple(c, 4, k.id);
  settle(c);
}

static void t_states(xc *c) {
  win k = newwin(c, "states", 100, 80, 300, 200, 0);
  uint32_t hints[18] = {4 | 512, 100, 80};   /* PPosition, NorthWest */
  hints[17] = 1;
  size_hints(c, k.id, hints);
  uint32_t pre[2] = {at(c, "_NET_WM_STATE_ABOVE"), at(c, "_NET_WM_STATE_SKIP_TASKBAR")};
  setp(c, k.id, "_NET_WM_STATE", "ATOM", pre, 2);
  map(c, &k);
  CHECK("map.hwnd", k.h && IsWindowVisible(k.h), "no window");
  uint32_t v[8], f[4] = {0};
  CHECK("map.wm_state", prop(c, k.id, "WM_STATE", v, 8) == 2 && v[0] == 1, "WM_STATE %u", v[0]);
  int fr = prop(c, k.id, "_NET_FRAME_EXTENTS", f, 4);
  RECT_ cr = client(k.h), wr;
  GetWindowRect(k.h, &wr);
  CHECK("map.frame", fr == 4 && f[2] > 0 && cr.left - wr.left == (int)f[0] && cr.top - wr.top == (int)f[2] &&
                         wr.right - cr.right == (int)f[1] && wr.bottom - cr.bottom == (int)f[3],
        "extents %u %u %u %u", f[0], f[1], f[2], f[3]);
  CHECK("map.gravity", wr.left == 100 && wr.top == 80, "the frame is at %d,%d", wr.left, wr.top);
  int g[4];
  geometry(c, k.id, g);
  CHECK("map.geometry", g[0] == cr.left && g[1] == cr.top && g[2] == 300 && g[3] == 200, "%d,%d %dx%d", g[0], g[1], g[2], g[3]);
  CHECK("initial.above", state(c, k.id, "ABOVE") && (GetWindowLongPtrW(k.h, -20) & 8), "not topmost");
  CHECK("initial.skip_taskbar", state(c, k.id, "SKIP_TASKBAR") && !(GetWindowLongPtrW(k.h, -20) & 0x40000) &&
                                    GetWindowLongPtrW(k.h, -8), "has a taskbar button");
  wmstate(c, k.id, 0, "ABOVE", "SKIP_TASKBAR");
  CHECK("above.off", !state(c, k.id, "ABOVE") && !(GetWindowLongPtrW(k.h, -20) & 8), "still topmost");
  CHECK("skip_taskbar.off", (GetWindowLongPtrW(k.h, -20) & 0x40000) && !GetWindowLongPtrW(k.h, -8), "no taskbar button");
  uint32_t list[16];
  int n = prop(c, c->root, "_NET_CLIENT_LIST", list, 16);
  CHECK("client_list", n >= 1 && list[n - 1] == k.id, "%d windows", n);
  /* focus */
  CHECK("focused", state(c, k.id, "FOCUSED") && prop(c, c->root, "_NET_ACTIVE_WINDOW", v, 1) == 1 && v[0] == k.id,
        "active window %x", v[0]);
  /* maximize both ways and back */
  uint32_t wa[4];
  prop(c, c->root, "_NET_WORKAREA", wa, 4);
  xc_drop_events(c);
  wmstate(c, k.id, 1, "MAXIMIZED_VERT", "MAXIMIZED_HORZ");
  SETTLE_UNTIL(IsZoomed(k.h) && state(c, k.id, "MAXIMIZED_HORZ") && g[2] + 40 > (int)wa[2]);
  CHECK("maximize", IsZoomed(k.h) && state(c, k.id, "MAXIMIZED_VERT") && state(c, k.id, "MAXIMIZED_HORZ") &&
                        g[2] + 40 > (int)wa[2] && g[3] + 80 > (int)wa[3], "zoomed %d, %dx%d", IsZoomed(k.h), g[2], g[3]);
  unsigned char ev[32];
  int cfg = 0;
  while (xc_event(c, 22, ev, 50))
    cfg = x16(c, ev + 20);
  CHECK("maximize.configurenotify", cfg == g[2], "width %d", cfg);
  wmstate(c, k.id, 2, "MAXIMIZED_VERT", "MAXIMIZED_HORZ");
  SETTLE_UNTIL(!IsZoomed(k.h) && !state(c, k.id, "MAXIMIZED_VERT") && g[2] == 300 && g[3] == 200 && g[0] == cr.left);
  CHECK("restore", !IsZoomed(k.h) && !state(c, k.id, "MAXIMIZED_VERT") && g[2] == 300 && g[3] == 200 && g[0] == cr.left,
        "%d,%d %dx%d", g[0], g[1], g[2], g[3]);
  /* one direction */
  wmstate(c, k.id, 1, "MAXIMIZED_VERT", NULL);
  SETTLE_UNTIL(state(c, k.id, "MAXIMIZED_VERT") && g[3] == (int)(wa[3] - f[2] - f[3]));
  CHECK("maximize.vert", !IsZoomed(k.h) && state(c, k.id, "MAXIMIZED_VERT") && !state(c, k.id, "MAXIMIZED_HORZ") &&
                             g[2] == 300 && g[3] == (int)(wa[3] - f[2] - f[3]), "%dx%d", g[2], g[3]);
  wmstate(c, k.id, 0, "MAXIMIZED_VERT", NULL);
  SETTLE_UNTIL(g[2] == 300 && g[3] == 200 && g[1] == cr.top);
  CHECK("restore.vert", g[2] == 300 && g[3] == 200 && g[1] == cr.top, "%d,%d %dx%d", g[0], g[1], g[2], g[3]);
  /* the user maximizes (Win32) */
  ShowWindow(k.h, 3);
  SETTLE_UNTIL(state(c, k.id, "MAXIMIZED_VERT") && g[2] + 40 > (int)wa[2]);
  CHECK("user.maximize", state(c, k.id, "MAXIMIZED_VERT"), "property not updated");
  /* fullscreen from maximized, and back to maximized */
  wmstate(c, k.id, 1, "FULLSCREEN", NULL);
  SETTLE_UNTIL(state(c, k.id, "FULLSCREEN") && g[2] == c->sw && g[3] == c->sh);
  prop(c, k.id, "_NET_FRAME_EXTENTS", v, 4);
  CHECK("fullscreen", state(c, k.id, "FULLSCREEN") && g[0] == 0 && g[1] == 0 && g[2] == c->sw && g[3] == c->sh && v[2] == 0,
        "%d,%d %dx%d, top frame %u", g[0], g[1], g[2], g[3], v[2]);
  wmstate(c, k.id, 0, "FULLSCREEN", NULL);
  SETTLE_UNTIL(!state(c, k.id, "FULLSCREEN") && (!has_wm || (IsZoomed(k.h) && state(c, k.id, "MAXIMIZED_HORZ"))));
  CHECK("fullscreen.off", !state(c, k.id, "FULLSCREEN") &&
                              (!has_wm || (IsZoomed(k.h) && state(c, k.id, "MAXIMIZED_HORZ"))), "not maximized");
  wmstate(c, k.id, 0, "MAXIMIZED_VERT", "MAXIMIZED_HORZ");
  SETTLE_UNTIL(g[0] == cr.left && g[1] == cr.top && g[2] == 300 && g[3] == 200);
  CHECK("all.off", g[0] == cr.left && g[1] == cr.top && g[2] == 300 && g[3] == 200, "%d,%d %dx%d", g[0], g[1], g[2], g[3]);
  /* iconify, and back through MapWindow and _NET_ACTIVE_WINDOW */
  message(c, k.id, "WM_CHANGE_STATE", 3, 0, 0, 0, 0);
  settle(c);
  CHECK("iconify", IsIconic(k.h) && state(c, k.id, "HIDDEN") && prop(c, k.id, "WM_STATE", v, 8) == 2 && v[0] == 3,
        "iconic %d", IsIconic(k.h));
  xc_simple(c, 8, k.id);
  settle(c);
  CHECK("deiconify.map", !IsIconic(k.h) && !state(c, k.id, "HIDDEN"), "still minimized");
  message(c, k.id, "WM_CHANGE_STATE", 3, 0, 0, 0, 0);
  settle(c);
  message(c, k.id, "_NET_ACTIVE_WINDOW", 1, 0, 0, 0, 0);
  settle(c);
  CHECK("deiconify.activate", !IsIconic(k.h) && GetForegroundWindow() == k.h, "still minimized");
  /* a configure request: gravity again */
  rq_begin(c, 12, 0);
  rq32(c, k.id);
  rq16(c, 0xf);
  rq16(c, 0);
  rq32(c, 60);
  rq32(c, 50);
  rq32(c, 320);
  rq32(c, 220);
  rq_send(c);
  settle(c);
  GetWindowRect(k.h, &wr);
  cr = client(k.h);
  CHECK("configure", wr.left == 60 && wr.top == 50 && cr.right - cr.left == 320 && cr.bottom - cr.top == 220, "%d,%d %dx%d",
        wr.left, wr.top, cr.right - cr.left, cr.bottom - cr.top);
  message(c, k.id, "_NET_MOVERESIZE_WINDOW", 10 | 0xf00, 200, 150, 310, 210);   /* StaticGravity */
  settle(c);
  geometry(c, k.id, g);
  CHECK("moveresize_window", g[0] == 200 && g[1] == 150 && g[2] == 310 && g[3] == 210, "%d,%d %dx%d", g[0], g[1], g[2], g[3]);
  /* unmap: withdrawn */
  xc_simple(c, 10, k.id);
  settle(c);
  CHECK("withdraw", prop(c, k.id, "_NET_WM_STATE", v, 8) == -1 && prop(c, k.id, "WM_STATE", v, 8) == 2 && v[0] == 0 &&
                        prop(c, c->root, "_NET_CLIENT_LIST", list, 16) == n - 1, "properties left");
  map(c, &k);
  geometry(c, k.id, g);
  CHECK("remap", g[0] == 200 && g[1] == 150, "moved to %d,%d", g[0], g[1]);
  xc_simple(c, 4, k.id);
  settle(c);
}

static void t_hints(xc *c) {
  /* Motif: no decorations; still resizable */
  win k = newwin(c, "borderless", 120, 90, 200, 150, 0);
  uint32_t mw[5] = {2, 0, 0, 0, 0};
  setp(c, k.id, "_MOTIF_WM_HINTS", "_MOTIF_WM_HINTS", mw, 5);
  map(c, &k);
  RECT_ w, r = client(k.h);
  GetWindowRect(k.h, &w);
  uint32_t v[8];
  CHECK("motif.borderless", w.left == 120 && w.top == 90 && w.right == 320 && w.bottom == 240 && r.left == w.left &&
                                r.bottom == w.bottom, "window %d,%d-%d,%d client %d,%d", w.left, w.top, w.right, w.bottom,
        r.left, r.top);
  CHECK("motif.extents", prop(c, k.id, "_NET_FRAME_EXTENTS", v, 8) == 4 && !v[0] && !v[1] && !v[2] && !v[3], "not 0");
  wmstate(c, k.id, 1, "MAXIMIZED_VERT", "MAXIMIZED_HORZ");
  settle(c);
  uint32_t wa[4];
  prop(c, c->root, "_NET_WORKAREA", wa, 4);
  int g[4];
  geometry(c, k.id, g);
  CHECK("motif.maximize", g[0] == (int)wa[0] && g[1] == (int)wa[1] && g[2] == (int)wa[2] && g[3] == (int)wa[3],
        "%d,%d %dx%d", g[0], g[1], g[2], g[3]);
  wmstate(c, k.id, 0, "MAXIMIZED_VERT", "MAXIMIZED_HORZ");
  /* decorations come back when the hint changes */
  mw[2] = 1;
  setp(c, k.id, "_MOTIF_WM_HINTS", "_MOTIF_WM_HINTS", mw, 5);
  settle(c);
  geometry(c, k.id, g);
  CHECK("motif.redecorate", prop(c, k.id, "_NET_FRAME_EXTENTS", v, 8) == 4 && v[2] > 0 && g[2] == 200 && g[3] == 150,
        "top %u, %dx%d", v[2], g[2], g[3]);
  /* a transient dialog: owned, centred, no maximize button */
  win d = newwin(c, "dialog", 0, 0, 100, 60, 0);
  xc_change_property(c, 0, d.id, 68, 33, 32, &k.id, 1);
  map(c, &d);
  int dg[4];
  geometry(c, d.id, dg);
  geometry(c, k.id, g);
  long long st = GetWindowLongPtrW(d.h, -16);
  CHECK("dialog.owner", GetWindow(d.h, 4) == k.h, "owner is not the parent");
  CHECK("dialog.style", !(st & 0x30000), "style %llx", st);
  CHECK("dialog.centred", abs(dg[0] - (g[0] + 50)) <= 1 && abs(dg[1] - (g[1] + 45)) <= 30, "at %d,%d", dg[0], dg[1]);
  xc_simple(c, 4, d.id);
  /* a menu: no frame, does not take the focus */
  win m = newwin(c, "menu", 300, 300, 80, 90, 0);
  uint32_t ty = at(c, "_NET_WM_WINDOW_TYPE_POPUP_MENU");
  setp(c, m.id, "_NET_WM_WINDOW_TYPE", "ATOM", &ty, 1);
  message(c, k.id, "_NET_ACTIVE_WINDOW", 1, 0, 0, 0, 0);
  map(c, &m);
  GetWindowRect(m.h, &w);
  CHECK("menu", w.left == 300 && w.top == 300 && w.right == 380 && w.bottom == 390 && GetForegroundWindow() == k.h,
        "%d,%d-%d,%d, foreground %d", w.left, w.top, w.right, w.bottom, GetForegroundWindow() == m.h);
  xc_simple(c, 4, m.id);
  /* the same for override-redirect */
  m = newwin(c, "override", 310, 310, 80, 90, 1);
  map(c, &m);
  CHECK("override", m.h && GetForegroundWindow() == k.h && prop(c, m.id, "WM_STATE", v, 8) == -1, "took the focus");
  xc_simple(c, 4, m.id);
  /* opacity */
  uint32_t op = 0x80000000u;
  setp(c, k.id, "_NET_WM_WINDOW_OPACITY", "CARDINAL", &op, 1);
  settle(c);
  uint8_t al = 0;
  unsigned fl = 0;
  CHECK("opacity", GetLayeredWindowAttributes(k.h, NULL, &al, &fl) && al == 0x80 && (fl & 2), "alpha %d", al);
  /* initially iconic, with an icon pixmap */
  win i = newwin(c, "iconic", 10, 10, 100, 100, 0);
  uint32_t pm = xc_id(c);
  rq_begin(c, 53, 24);
  rq32(c, pm);
  rq32(c, c->root);
  rq16(c, 32);
  rq16(c, 32);
  rq_send(c);
  uint32_t wh[9] = {2 | 4, 0, 3, pm, 0, 0, 0, 0, 0};
  xc_change_property(c, 0, i.id, 35, 35, 32, wh, 9);
  map(c, &i);
  CHECK("initial.iconic", IsIconic(i.h) && state(c, i.id, "HIDDEN"), "not minimized");
  CHECK("icon.pixmap", SendMessageW(i.h, 0x7f, 1, 0) != 0, "no icon");
  xc_simple(c, 4, i.id);
  xc_simple(c, 4, k.id);
  settle(c);
}

static int client_message(xc *c, const char *proto, unsigned char ev[32], int ms) {
  uint32_t a = at(c, proto);
  while (xc_event(c, 33, ev, ms))
    if (x32(c, ev + 12) == a)
      return 1;
  return 0;
}

static void t_protocols(xc *c) {
  win k = newwin(c, "protocols", 200, 200, 150, 100, 0);
  uint32_t p[3] = {at(c, "WM_DELETE_WINDOW"), at(c, "WM_TAKE_FOCUS"), at(c, "_NET_WM_PING")};
  setp(c, k.id, "WM_PROTOCOLS", "ATOM", p, 3);
  uint32_t wh[9] = {1, 0};   /* InputHint: False (globally active) */
  xc_change_property(c, 0, k.id, 35, 35, 32, wh, 9);
  xc_drop_events(c);
  map(c, &k);
  unsigned char ev[32];
  CHECK("take_focus", client_message(c, "WM_TAKE_FOCUS", ev, 1000), "no message");
  unsigned char *r = xc_reply(c, (rq_begin(c, 43, 0), rq_send(c)));
  CHECK("take_focus.model", r && x32(c, r + 8) != k.id, "the focus was set");
  free(r);
  xc_drop_events(c);
  message(c, k.id, "_NET_CLOSE_WINDOW", 0, 1, 0, 0, 0);
  int ping = client_message(c, "_NET_WM_PING", ev, 1000);
  CHECK("ping", ping && x32(c, ev + 20) == k.id, "no ping");
  if (ping) {   /* answer it */
    uint32_t v[5];
    for (int i = 0; i < 5; i++)
      v[i] = x32(c, ev + 12 + 4 * i);
    message(c, c->root, "WM_PROTOCOLS", v[0], v[1], v[2], v[3], v[4]);
  }
  CHECK("close", client_message(c, "WM_DELETE_WINDOW", ev, 1000), "no WM_DELETE_WINDOW");
  xc_simple(c, 4, k.id);
  settle(c);
}

static void drag(int x1, int y1, int x2, int y2) {
  for (int i = 1; i <= 8; i++) {
    SetCursorPos(x1 + (x2 - x1) * i / 8, y1 + (y2 - y1) * i / 8);
    mouse_event(1, 0, 0, 0, 0);
    usleep(20000);
  }
}

/* _NET_WM_MOVERESIZE after a press, as client-side decorations do it */
static void t_moveresize(xc *c) {
  win k = newwin(c, "csd", 200, 200, 200, 150, 0);
  uint32_t mw[5] = {2, 0, 0, 0, 0};
  setp(c, k.id, "_MOTIF_WM_HINTS", "_MOTIF_WM_HINTS", mw, 5);
  uint32_t hints[18] = {4 | 64 | 256 | 16};   /* PPosition, increments, base, minimum */
  hints[5] = hints[6] = 100;
  hints[9] = 10;
  hints[10] = 20;
  hints[15] = 100;
  hints[16] = 50;
  size_hints(c, k.id, hints);
  map(c, &k);
  unsigned char ev[32];
  int g[4];
  for (int pass = 0; pass < 2; pass++) {
    int px = pass ? 398 : 250, py = pass ? 347 : 210;
    if (pass) {
      geometry(c, k.id, g);
      px = g[0] + g[2] - 2;
      py = g[1] + g[3] - 3;
    }
    SetCursorPos(px, py);
    mouse_event(1, 0, 0, 0, 0);
    usleep(50000);
    xc_drop_events(c);
    mouse_event(2, 0, 0, 0, 0);
    int got = xc_event(c, 4, ev, 2000);
    CHECK("moveresize.press", got, "no ButtonPress");
    rq_begin(c, 27, 0);   /* UngrabPointer */
    rq32(c, 0);
    rq_send(c);
    message(c, k.id, "_NET_WM_MOVERESIZE", (uint32_t)px, (uint32_t)py, pass ? 4 : 8, 1, 1);
    usleep(150000);
    /* the client keeps being served while the loop runs */
    double t0 = xc_now();
    int alive = xc_sync(c) == 0;
    CHECK("moveresize.served", alive && xc_now() - t0 < 1.0, "blocked for %.1f s", xc_now() - t0);
    drag(px, py, px + 64, py + 47);
    mouse_event(4, 0, 0, 0, 0);
    usleep(200000);
    settle(c);
    geometry(c, k.id, g);
    if (!pass)
      CHECK("moveresize.move", g[0] == 264 && g[1] == 247 && g[2] == 200 && g[3] == 150, "%d,%d %dx%d", g[0], g[1], g[2], g[3]);
    else   /* 264x197 in steps of 10 from 100 and of 20 from 50 */
      CHECK("moveresize.size", g[0] == 264 && g[1] == 247 && g[2] == 260 && g[3] == 190, "%d,%d %dx%d", g[0], g[1], g[2], g[3]);
  }
  xc_drop_events(c);
  mouse_event(1, 1, 1, 0, 0);
  int stuck = 0;
  while (xc_event(c, 6, ev, 200))
    stuck = x16(c, ev + 28) & 0x100;
  CHECK("moveresize.released", !stuck, "button 1 still down");
  xc_simple(c, 4, k.id);
  settle(c);
}

static uint32_t visual32(xc *c) {
  unsigned char *p = c->setup, *d = p + 40 + ((x16(c, p + 24) + 3u) & ~3u) + 8 * p[29];
  int nd = d[39];
  d += 40;
  for (int i = 0; i < nd; i++, d += 8 + 24 * x16(c, d + 2))
    if (d[0] == 32 && x16(c, d + 2))
      return x32(c, d + 8);
  return 0;
}
static void fill(xc *c, uint32_t w, uint32_t px, int x, int y, int ww, int h) {
  uint32_t gc = xc_id(c);
  xc_create_gc(c, gc, w, 4, &px);
  rq_begin(c, 70, 0);
  rq32(c, w);
  rq32(c, gc);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rq16(c, (uint32_t)ww);
  rq16(c, (uint32_t)h);
  rq_send(c);
  xc_simple(c, 60, gc);
}
static win argbwin(xc *c, const char *title, int x, int y, int w, int h, int override) {
  win k = {xc_id(c), NULL, title};
  uint32_t vis = visual32(c), cm = xc_id(c);
  rq_begin(c, 78, 0);
  rq32(c, cm);
  rq32(c, c->root);
  rq32(c, vis);
  rq_send(c);
  rq_begin(c, 1, 32);
  rq32(c, k.id);
  rq32(c, c->root);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq16(c, 0);
  rq16(c, 1);
  rq32(c, vis);
  rq32(c, 0x2 | 0x8 | 0x200 | 0x800 | 0x2000);
  rq32(c, 0);   /* background: transparent */
  rq32(c, 0);
  rq32(c, (uint32_t)override);
  rq32(c, 0x20000 | 0x8000 | 0x4);
  rq32(c, cm);
  rq_send(c);
  xc_change_property(c, 0, k.id, 39, 31, 8, title, (uint32_t)strlen(title));
  return k;
}

static void t_argb(xc *c, int show) {
  win under = newwin(c, "under", 100, 100, 400, 300, 0);
  map(c, &under);
  fill(c, under.id, 0x0000ff, 0, 0, 200, 300);
  fill(c, under.id, 0xffffff, 200, 0, 200, 300);
  win k = argbwin(c, "argb", 150, 150, 300, 200, 0);
  uint32_t mw[5] = {2, 0, 0, 0, 0};
  setp(c, k.id, "_MOTIF_WM_HINTS", "_MOTIF_WM_HINTS", mw, 5);
  map(c, &k);
  fill(c, k.id, 0x80800000, 0, 0, 300, 100);   /* half red, premultiplied; the rest stays clear */
  fill(c, k.id, 0xff00ff00, 10, 10, 30, 30);
  settle(c);
  uint8_t al;
  unsigned fl;
  CHECK("argb.layered", k.h && (GetWindowLongPtrW(k.h, -20) & 0x80000) && !GetLayeredWindowAttributes(k.h, NULL, &al, &fl),
        "ex style %llx", k.h ? GetWindowLongPtrW(k.h, -20) : 0);
  uint32_t cm = 0;
  unsigned char *r = xc_reply(c, xc_simple(c, 23, at(c, "_NET_WM_CM_S0")));
  cm = r ? x32(c, r + 8) : 0;
  free(r);
  CHECK("argb.compositor", cm != 0, "_NET_WM_CM_S0 has no owner");
  if (show) {
    printf("shown\n");
    for (int i = 0; i < 100; i++) {
      xc_sync(c);
      usleep(50000);
    }
  }
  unsigned char ev[32];
  xc_drop_events(c);
  SetCursorPos(300, 300);   /* over the clear half */
  mouse_event(1, 0, 0, 0, 0);
  mouse_event(2, 0, 0, 0, 0);
  mouse_event(4, 0, 0, 0, 0);
  CHECK("argb.input", xc_event(c, 4, ev, 2000) && (int16_t)x16(c, ev + 24) == 150 && (int16_t)x16(c, ev + 26) == 150,
        "no press where the window is clear");
  rq_begin(c, 12, 0);
  rq32(c, k.id);
  rq16(c, 0xc);
  rq16(c, 0);
  rq32(c, 350);
  rq32(c, 120);
  rq_send(c);
  settle(c);
  RECT_ w;
  GetWindowRect(k.h, &w);
  CHECK("argb.resize", w.right - w.left == 350 && w.bottom - w.top == 120, "%dx%d", w.right - w.left, w.bottom - w.top);
  /* an override-redirect one, and one with a frame */
  win o = argbwin(c, "argbpop", 200, 200, 50, 40, 1);
  map(c, &o);
  CHECK("argb.popup", o.h && (GetWindowLongPtrW(o.h, -20) & 0x80000), "not layered");
  mw[2] = 1;
  setp(c, k.id, "_MOTIF_WM_HINTS", "_MOTIF_WM_HINTS", mw, 5);
  settle(c);
  int g[4];
  geometry(c, k.id, g);
  CHECK("argb.framed", !(GetWindowLongPtrW(k.h, -20) & 0x80000) && g[2] == 350 && g[3] == 120, "%dx%d", g[2], g[3]);
  xc_simple(c, 4, o.id);
  xc_simple(c, 4, k.id);
  xc_simple(c, 4, under.id);
  settle(c);
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  has_wm = getenv("BX_TEST_WM") != NULL;
  xc *c = calloc(1, sizeof *c);
  if (!c || xc_open(c, argc > 1 && argv[1][0] == 'B') != 0) {
    printf("FAIL connect\n");
    return 1;
  }
  if (argc > 2) {   /* wm.exe l show: holds the ARGB window for a look */
    t_argb(c, 1);
    return 0;
  }
  t_root(c);
  t_desktop(c);
  t_argb(c, 0);
  t_states(c);
  t_hints(c);
  t_protocols(c);
  if (!has_wm)
    t_moveresize(c);
  xerr e;
  CHECK("no.errors", !xc_take_error(c, 0, &e), "error %d (request %d) left", e.code, e.major);
  printf("wm: %d passed, %d failed\n", npass, nfail);
  return nfail ? 1 : 0;
}
