/* bx_wm.c - BX: the built-in window manager.
 *
 * Windows' own window management shows and decorates the top-levels; this
 * file translates between it and the X conventions (ICCCM and EWMH): the
 * hints a client puts on its windows choose the Win32 style, owner and show
 * state, client messages to the root (maximize, activate, move/resize, ...)
 * become Win32 operations, and what the user does with the window is
 * reported in the properties a window manager keeps (_NET_WM_STATE,
 * WM_STATE, _NET_FRAME_EXTENTS, _NET_ACTIVE_WINDOW, _NET_CLIENT_LIST, ...).
 *
 * bx_host.c owns the HWND and calls in here for its style, before and after
 * mapping, and for the window messages in __bx_wm_msg. */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

/* ---- Win32 declarations ---- */

#define WM_SIZING_ 0x0214
#define WM_NCLBUTTONDOWN_ 0x00A1
#define WM_ACTIVATEAPP_ 0x001C
#define WM_NCPAINT_ 0x0085
#define WM_NCACTIVATE_ 0x0086
#define WM_SETTINGCHANGE_ 0x001A
#define WM_BX_MOVERESIZE (WM_APP + 1)
#define WS_EX_NOACTIVATE_ 0x08000000u
#define WS_EX_LAYERED_ 0x00080000u
#define SWP_FRAMECHANGED_ 0x0020
#define SC_SIZE_ 0xF000
#define SC_MOVE_ 0xF010
#define GWLP_HWNDPARENT_ (-8)
#define LWA_ALPHA_ 2
#define SPI_GETWORKAREA_ 0x0030

typedef struct bx_placement {
  UINT length, flags, show;
  POINT min, max;
  RECT normal;
} bx_placement;
typedef struct bx_monitorinfo {
  DWORD size;
  RECT monitor, work;
  DWORD flags;
} bx_monitorinfo;
typedef struct bx_flash {
  UINT size;
  HWND hwnd;
  DWORD flags;
  UINT count;
  DWORD timeout;
} bx_flash;

BOOL GetWindowPlacement(HWND h, bx_placement *p);
BOOL SetWindowPlacement(HWND h, const bx_placement *p);
HANDLE MonitorFromWindow(HWND h, DWORD flags);
BOOL GetMonitorInfoW(HANDLE mon, bx_monitorinfo *mi);
BOOL IsZoomed(HWND h);
BOOL FlashWindowEx(bx_flash *f);
short GetAsyncKeyState(int vk);
HANDLE GetSystemMenu(HWND h, BOOL revert);
BOOL EnableMenuItem(HANDLE menu, UINT id, UINT flags);
BOOL SetLayeredWindowAttributes(HWND h, COLORREF key, BYTE alpha, DWORD flags);
BOOL ReleaseCapture(void);
HRGN CreateRectRgn(int x1, int y1, int x2, int y2);

/* ---- atoms ---- */

#define WM_ATOMS(X)                                                                                               \
  X(NET_SUPPORTED, "_NET_SUPPORTED") X(NET_SUPPORTING_WM_CHECK, "_NET_SUPPORTING_WM_CHECK")                       \
  X(NET_CLIENT_LIST, "_NET_CLIENT_LIST") X(NET_CLIENT_LIST_STACKING, "_NET_CLIENT_LIST_STACKING")                 \
  X(NET_NUMBER_OF_DESKTOPS, "_NET_NUMBER_OF_DESKTOPS") X(NET_CURRENT_DESKTOP, "_NET_CURRENT_DESKTOP")             \
  X(NET_DESKTOP_GEOMETRY, "_NET_DESKTOP_GEOMETRY") X(NET_DESKTOP_VIEWPORT, "_NET_DESKTOP_VIEWPORT")               \
  X(NET_WORKAREA, "_NET_WORKAREA") X(NET_ACTIVE_WINDOW, "_NET_ACTIVE_WINDOW")                                     \
  X(NET_CLOSE_WINDOW, "_NET_CLOSE_WINDOW") X(NET_WM_MOVERESIZE, "_NET_WM_MOVERESIZE")                             \
  X(NET_MOVERESIZE_WINDOW, "_NET_MOVERESIZE_WINDOW") X(NET_REQUEST_FRAME_EXTENTS, "_NET_REQUEST_FRAME_EXTENTS")   \
  X(NET_FRAME_EXTENTS, "_NET_FRAME_EXTENTS") X(NET_WM_NAME, "_NET_WM_NAME") X(NET_WM_ICON, "_NET_WM_ICON")        \
  X(NET_WM_DESKTOP, "_NET_WM_DESKTOP") X(NET_WM_PID, "_NET_WM_PID") X(NET_WM_PING, "_NET_WM_PING")                \
  X(NET_WM_USER_TIME, "_NET_WM_USER_TIME") X(NET_WM_WINDOW_OPACITY, "_NET_WM_WINDOW_OPACITY")                     \
  X(NET_WM_ALLOWED_ACTIONS, "_NET_WM_ALLOWED_ACTIONS")                                                            \
  X(ACT_MOVE, "_NET_WM_ACTION_MOVE") X(ACT_RESIZE, "_NET_WM_ACTION_RESIZE")                                       \
  X(ACT_MINIMIZE, "_NET_WM_ACTION_MINIMIZE") X(ACT_MAX_H, "_NET_WM_ACTION_MAXIMIZE_HORZ")                         \
  X(ACT_MAX_V, "_NET_WM_ACTION_MAXIMIZE_VERT") X(ACT_FULLSCREEN, "_NET_WM_ACTION_FULLSCREEN")                     \
  X(ACT_CLOSE, "_NET_WM_ACTION_CLOSE")                                                                            \
  X(NET_WM_STATE, "_NET_WM_STATE")                                                                                \
  X(ST_MODAL, "_NET_WM_STATE_MODAL") X(ST_MAX_V, "_NET_WM_STATE_MAXIMIZED_VERT")                                  \
  X(ST_MAX_H, "_NET_WM_STATE_MAXIMIZED_HORZ") X(ST_SKIP_TASKBAR, "_NET_WM_STATE_SKIP_TASKBAR")                    \
  X(ST_SKIP_PAGER, "_NET_WM_STATE_SKIP_PAGER") X(ST_HIDDEN, "_NET_WM_STATE_HIDDEN")                               \
  X(ST_FULLSCREEN, "_NET_WM_STATE_FULLSCREEN") X(ST_ABOVE, "_NET_WM_STATE_ABOVE")                                 \
  X(ST_BELOW, "_NET_WM_STATE_BELOW") X(ST_ATTENTION, "_NET_WM_STATE_DEMANDS_ATTENTION")                           \
  X(ST_FOCUSED, "_NET_WM_STATE_FOCUSED")                                                                          \
  X(NET_WM_WINDOW_TYPE, "_NET_WM_WINDOW_TYPE")                                                                    \
  X(TY_NORMAL, "_NET_WM_WINDOW_TYPE_NORMAL") X(TY_DIALOG, "_NET_WM_WINDOW_TYPE_DIALOG")                           \
  X(TY_UTILITY, "_NET_WM_WINDOW_TYPE_UTILITY") X(TY_TOOLBAR, "_NET_WM_WINDOW_TYPE_TOOLBAR")                       \
  X(TY_SPLASH, "_NET_WM_WINDOW_TYPE_SPLASH") X(TY_MENU, "_NET_WM_WINDOW_TYPE_MENU")                               \
  X(TY_DROPDOWN, "_NET_WM_WINDOW_TYPE_DROPDOWN_MENU") X(TY_POPUP, "_NET_WM_WINDOW_TYPE_POPUP_MENU")               \
  X(TY_TOOLTIP, "_NET_WM_WINDOW_TYPE_TOOLTIP") X(TY_NOTIFICATION, "_NET_WM_WINDOW_TYPE_NOTIFICATION")             \
  X(TY_COMBO, "_NET_WM_WINDOW_TYPE_COMBO") X(TY_DND, "_NET_WM_WINDOW_TYPE_DND")                                   \
  X(TY_DOCK, "_NET_WM_WINDOW_TYPE_DOCK") X(TY_DESKTOP, "_NET_WM_WINDOW_TYPE_DESKTOP")                             \
  /* from here on: not in _NET_SUPPORTED */                                                                       \
  X(MOTIF_HINTS, "_MOTIF_WM_HINTS") X(WM_STATE, "WM_STATE") X(WM_CHANGE_STATE, "WM_CHANGE_STATE")                 \
  X(WM_PROTOCOLS, "WM_PROTOCOLS") X(WM_DELETE_WINDOW, "WM_DELETE_WINDOW") X(WM_TAKE_FOCUS, "WM_TAKE_FOCUS")       \
  X(UTF8_STRING, "UTF8_STRING")

enum {
#define X(id, name) A_##id,
  WM_ATOMS(X)
#undef X
  NATOMS
};
static const char *const atom_names[NATOMS] = {
#define X(id, name) name,
    WM_ATOMS(X)
#undef X
};
static uint32_t atoms[NATOMS];
#define A(id) atoms[A_##id]

/* state bits, in the order of the ST_ atoms */
enum {
  ST_MODAL = 1, ST_MAX_V = 2, ST_MAX_H = 4, ST_SKIP_TASKBAR = 8, ST_SKIP_PAGER = 16, ST_HIDDEN = 32,
  ST_FULLSCREEN = 64, ST_ABOVE = 128, ST_BELOW = 256, ST_ATTENTION = 512, ST_FOCUSED = 1024
};
#define NSTATES 11
#define ST_MAX (ST_MAX_V | ST_MAX_H)

enum { T_NORMAL, T_DIALOG, T_UTILITY, T_SPLASH, T_POPUP, T_DOCK, T_DESKTOP };

/* ---- small helpers ---- */

static bx_window *check_win;   /* _NET_SUPPORTING_WM_CHECK: not in the tree */
#define CHECK_WIN_ID 0x202u
static uint32_t next_order;

static uint32_t prop32(bx_window *w, uint32_t name, uint32_t i, int *ok) {
  bx_prop *p = __bx_prop_find(w, name);
  if (!p || p->format != 32 || p->nbytes / 4 <= i) {
    *ok = 0;
    return 0;
  }
  *ok = 1;
  return bx_le32(p->data + 4 * i);
}

static void set32(bx_window *w, uint32_t name, uint32_t type, const uint32_t *v, int n) {
  /* only when it changes: a property that is set again notifies again */
  bx_prop *p = __bx_prop_find(w, name);
  if (p && p->format == 32 && p->type == type && p->nbytes == (uint32_t)n * 4 && !memcmp(p->data, v, (size_t)n * 4))
    return;
  __bx_prop_set(w, name, type, 32, v, (uint32_t)n, 1);   /* BX and its properties are little-endian */
}

static int has_protocol(bx_window *w, uint32_t proto) {
  bx_prop *p = __bx_prop_find(w, A(WM_PROTOCOLS));
  if (p && p->format == 32)
    for (uint32_t i = 0; i + 4 <= p->nbytes; i += 4)
      if (bx_le32(p->data + i) == proto)
        return 1;
  return 0;
}

static void protocol_message(bx_window *w, uint32_t proto, uint32_t time, uint32_t extra) {
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_ClientMessage | 0x80;
  ev[1] = 32;
  bx_put32le(ev + 4, w->d.r.id);
  bx_put32le(ev + 8, A(WM_PROTOCOLS));
  bx_put32le(ev + 12, proto);
  bx_put32le(ev + 16, time);
  bx_put32le(ev + 20, extra);
  if (w->d.r.owner)
    __bx_event(w->d.r.owner, ev);
}

static int managed(const bx_window *w) { return w && w->host && w->host->wm.managed; }

static void monitor_of(HWND h, RECT *mon, RECT *work) {
  bx_monitorinfo mi;
  memset(&mi, 0, sizeof mi);
  mi.size = sizeof mi;
  HANDLE m = MonitorFromWindow(h, 2);   /* MONITOR_DEFAULTTONEAREST */
  if (!m || !GetMonitorInfoW(m, &mi)) {
    mi.monitor.left = __bx.vx;
    mi.monitor.top = __bx.vy;
    mi.monitor.right = __bx.vx + __bx.sw;
    mi.monitor.bottom = __bx.vy + __bx.sh;
    mi.work = mi.monitor;
  }
  *mon = mi.monitor;
  *work = mi.work;
}

/* ---- the root's properties ---- */

static void set_workarea(void) {
  RECT r;
  if (!SystemParametersInfoW(SPI_GETWORKAREA_, 0, &r, 0) || r.right <= r.left) {
    r.left = __bx.vx;
    r.top = __bx.vy;
    r.right = __bx.vx + __bx.sw;
    r.bottom = __bx.vy + __bx.sh;
  }
  uint32_t v[4] = {(uint32_t)(r.left - __bx.vx), (uint32_t)(r.top - __bx.vy), (uint32_t)(r.right - r.left),
                   (uint32_t)(r.bottom - r.top)};
  set32(__bx.root, A(NET_WORKAREA), BX_ATOM_CARDINAL, v, 4);
  uint32_t g[2] = {(uint32_t)__bx.sw, (uint32_t)__bx.sh};
  set32(__bx.root, A(NET_DESKTOP_GEOMETRY), BX_ATOM_CARDINAL, g, 2);
}

void __bx_wm_init(void) {
  for (int i = 0; i < NATOMS; i++)
    atoms[i] = __bx_atom(atom_names[i], (int)strlen(atom_names[i]), 0);
  bx_window *w = calloc(1, sizeof *w);
  if (w) {
    w->d.r.id = CHECK_WIN_ID;
    w->d.r.type = BX_RES_WINDOW;
    w->d.is_window = 1;
    w->d.width = w->d.height = 1;
    w->x = w->y = -1;
    w->cls = 2;
    w->visual = __bx.root_visual;
    w->parent = __bx.root;   /* but not among its children */
    w->override_redirect = 1;
    w->win_gravity = 1;
    if (__bx_add(&w->d.r) < 0) {
      free(w);
      return;
    }
    check_win = w;
    uint32_t id = CHECK_WIN_ID;
    set32(w, A(NET_SUPPORTING_WM_CHECK), BX_ATOM_WINDOW, &id, 1);
    __bx_prop_set(w, A(NET_WM_NAME), A(UTF8_STRING), 8, "BX", 2, 0);
    set32(__bx.root, A(NET_SUPPORTING_WM_CHECK), BX_ATOM_WINDOW, &id, 1);
  }
  /* the screen is composited: toolkits look for this before they use the
   * depth-32 visual */
  __bx_selection_own(__bx_atom("_NET_WM_CM_S0", 13, 0), CHECK_WIN_ID);
  set32(__bx.root, A(NET_SUPPORTED), BX_ATOM_ATOM, atoms, A_MOTIF_HINTS);
  uint32_t v[2] = {1, 0};
  set32(__bx.root, A(NET_NUMBER_OF_DESKTOPS), BX_ATOM_CARDINAL, v, 1);
  set32(__bx.root, A(NET_CURRENT_DESKTOP), BX_ATOM_CARDINAL, v + 1, 1);
  uint32_t z[2] = {0, 0};
  set32(__bx.root, A(NET_DESKTOP_VIEWPORT), BX_ATOM_CARDINAL, z, 2);
  set32(__bx.root, A(NET_ACTIVE_WINDOW), BX_ATOM_WINDOW, z, 1);
  set32(__bx.root, A(NET_CLIENT_LIST), BX_ATOM_WINDOW, z, 0);
  set32(__bx.root, A(NET_CLIENT_LIST_STACKING), BX_ATOM_WINDOW, z, 0);
  set_workarea();
}

static int cmp_order(const void *a, const void *b) {
  uint32_t x = (*(bx_window *const *)a)->host->wm.order, y = (*(bx_window *const *)b)->host->wm.order;
  return x < y ? -1 : x > y;
}

void __bx_wm_client_list(void) {
  int n = 0, k = 0;
  for (bx_window *w = __bx.root->first; w; w = w->next)
    n += managed(w);
  bx_window **list = malloc(sizeof *list * (size_t)(n + 1));
  uint32_t *ids = malloc(sizeof *ids * (size_t)(n + 1));
  if (list && ids) {
    for (bx_window *w = __bx.root->first; w; w = w->next)
      if (managed(w)) {
        ids[k] = w->d.r.id;
        list[k++] = w;
      }
    set32(__bx.root, A(NET_CLIENT_LIST_STACKING), BX_ATOM_WINDOW, ids, n);
    qsort(list, (size_t)n, sizeof *list, cmp_order);
    for (int i = 0; i < n; i++)
      ids[i] = list[i]->d.r.id;
    set32(__bx.root, A(NET_CLIENT_LIST), BX_ATOM_WINDOW, ids, n);
  }
  free(list);
  free(ids);
}

/* ---- the properties on a client's window ---- */

static void put_state(bx_window *w) {
  bx_wm *m = &w->host->wm;
  if (!m->managed)
    return;
  uint32_t v[NSTATES];
  int n = 0;
  for (int i = 0; i < NSTATES; i++)
    if (m->state >> i & 1)
      v[n++] = atoms[A_ST_MODAL + i];
  set32(w, A(NET_WM_STATE), BX_ATOM_ATOM, v, n);
  uint32_t s[2] = {m->state & ST_HIDDEN ? 3 : 1, 0};   /* IconicState / NormalState, no icon window */
  set32(w, A(WM_STATE), A(WM_STATE), s, 2);
}

static void put_extents(bx_window *w) {
  bx_host *h = w->host;
  DWORD style, ex;
  __bx_wm_styles(w, &style, &ex);
  RECT r = {0, 0, 100, 100};
  if (!h->wm.borderless)
    AdjustWindowRectEx(&r, style, FALSE, ex);
  h->wm.frame[0] = -r.left;
  h->wm.frame[1] = r.right - 100;
  h->wm.frame[2] = -r.top;
  h->wm.frame[3] = r.bottom - 100;
  uint32_t v[4];
  for (int i = 0; i < 4; i++)
    v[i] = (uint32_t)h->wm.frame[i];
  set32(w, A(NET_FRAME_EXTENTS), BX_ATOM_CARDINAL, v, 4);
}

static void put_actions(bx_window *w) {
  bx_wm *m = &w->host->wm;
  int fixed = m->no_resize;
  uint32_t v[8];
  int n = 0;
  v[n++] = A(ACT_MOVE);
  if (!fixed)
    v[n++] = A(ACT_RESIZE);
  if (!m->no_min)
    v[n++] = A(ACT_MINIMIZE);
  if (!m->no_max && !fixed) {
    v[n++] = A(ACT_MAX_H);
    v[n++] = A(ACT_MAX_V);
  }
  v[n++] = A(ACT_FULLSCREEN);
  if (!m->no_close)
    v[n++] = A(ACT_CLOSE);
  set32(w, A(NET_WM_ALLOWED_ACTIONS), BX_ATOM_ATOM, v, n);
}

/* reads everything that decides the style into h->wm */
static void read_hints(bx_window *w) {
  bx_host *h = w->host;
  bx_wm *m = &h->wm;
  int ok;
  /* the type: the first one known */
  int type = -1;
  bx_prop *p = __bx_prop_find(w, A(NET_WM_WINDOW_TYPE));
  if (p && p->format == 32)
    for (uint32_t i = 0; type < 0 && i + 4 <= p->nbytes; i += 4) {
      uint32_t a = bx_le32(p->data + i);
      if (a == A(TY_NORMAL))
        type = T_NORMAL;
      else if (a == A(TY_DIALOG))
        type = T_DIALOG;
      else if (a == A(TY_UTILITY) || a == A(TY_TOOLBAR))
        type = T_UTILITY;
      else if (a == A(TY_SPLASH))
        type = T_SPLASH;
      else if (a == A(TY_DOCK))
        type = T_DOCK;
      else if (a == A(TY_DESKTOP))
        type = T_DESKTOP;
      else if (a == A(TY_MENU) || a == A(TY_DROPDOWN) || a == A(TY_POPUP) || a == A(TY_TOOLTIP) ||
               a == A(TY_NOTIFICATION) || a == A(TY_COMBO) || a == A(TY_DND))
        type = T_POPUP;
    }
  uint32_t owner = prop32(w, BX_ATOM_WM_TRANSIENT_FOR, 0, &ok);
  if (type < 0)
    type = ok && owner ? T_DIALOG : T_NORMAL;
  m->type = (uint8_t)type;
  m->undecorated = type >= T_SPLASH;
  m->no_resize = m->no_min = m->no_max = m->no_close = 0;
  if (h->min_w && h->min_w == h->max_w && h->min_h && h->min_h == h->max_h)
    m->no_resize = 1;
  if (type == T_DIALOG || type == T_UTILITY)
    m->no_min = m->no_max = 1;
  if (type >= T_SPLASH)
    m->no_resize = 1;
  uint32_t mf = prop32(w, A(MOTIF_HINTS), 0, &ok);
  if (ok && (mf & 1)) {
    uint32_t f = prop32(w, A(MOTIF_HINTS), 1, &ok);
    if (f & 1)   /* All, except the ones listed */
      f = ~f;
    if (!(f & 2))
      m->no_resize = 1;
    if (!(f & 8))
      m->no_min = 1;
    if (!(f & 16))
      m->no_max = 1;
    if (!(f & 32))
      m->no_close = 1;
  }
  if (ok && (mf & 2)) {
    uint32_t d = prop32(w, A(MOTIF_HINTS), 2, &ok);
    if (d & 1)
      d = ~d;
    if (ok && !(d & 8))   /* no title: Windows has no frame worth having without one */
      m->undecorated = 1;
  }
  /* WM_HINTS */
  uint32_t wh = prop32(w, BX_ATOM_WM_HINTS, 0, &ok);
  if (!ok)
    wh = 0;
  m->input = !(wh & 1) || prop32(w, BX_ATOM_WM_HINTS, 1, &ok) != 0;
  m->iconic = (wh & 2) && prop32(w, BX_ATOM_WM_HINTS, 2, &ok) == 3;
  m->urgent = (wh & 256) != 0;
  uint32_t op = prop32(w, A(NET_WM_WINDOW_OPACITY), 0, &ok);
  m->opacity = ok ? (uint8_t)(op >> 24) : 255;
}

/* ---- styles ---- */

/* The Win32 style of a window in its present state; sets h->wm.borderless
 * when the client area is to be the whole window. */
void __bx_wm_styles(bx_window *w, DWORD *style, DWORD *ex) {
  bx_host *h = w->host;
  *ex = 0;
  if (w->override_redirect) {
    h->wm.borderless = 1;
    *style = WS_POPUP | WS_CLIPCHILDREN;
    *ex = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE_;
  } else {
    bx_wm *m = &h->wm;
    int full = (m->state & ST_FULLSCREEN) != 0;
    m->borderless = m->undecorated || full;
    if (m->type >= T_SPLASH) {
      *style = WS_POPUP | WS_CLIPCHILDREN;
      *ex = WS_EX_TOOLWINDOW;
      if (m->type == T_POPUP)
        *ex |= WS_EX_TOPMOST | WS_EX_NOACTIVATE_;
      if (m->type == T_DOCK)
        *ex |= WS_EX_TOPMOST;
    } else if (full) {
      *style = WS_POPUP | WS_CLIPCHILDREN | WS_SYSMENU | WS_MINIMIZEBOX;
    } else {
      *style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
      if (m->undecorated)
        *style &= ~(DWORD)WS_CAPTION;   /* the rest of the frame is taken away by WM_NCCALCSIZE */
      if (m->no_resize)
        *style &= ~(DWORD)(WS_THICKFRAME | WS_MAXIMIZEBOX);
      if (m->no_min)
        *style &= ~(DWORD)WS_MINIMIZEBOX;
      if (m->no_max)
        *style &= ~(DWORD)WS_MAXIMIZEBOX;
      if (m->type == T_UTILITY)
        *ex |= WS_EX_TOOLWINDOW;
    }
    if (m->state & ST_ABOVE)
      *ex |= WS_EX_TOPMOST;
    if (!m->owned && !(*ex & WS_EX_TOOLWINDOW) && !(m->state & ST_SKIP_TASKBAR))
      *ex |= WS_EX_APPWINDOW;
  }
  h->wm.argb = w->d.depth == 32 && h->wm.borderless;
  if (h->wm.argb || h->wm.opacity < 255)
    *ex |= WS_EX_LAYERED_;
}

/* the window rectangle around a client rectangle */
void __bx_wm_adjust(bx_host *h, RECT *r, DWORD style, DWORD ex) {
  if (!h->wm.borderless)
    AdjustWindowRectEx(r, style, FALSE, ex);
}

/* A framed depth-32 window: the compositor honours the alpha GDI copies into
 * a window that has "blur behind" with an empty blur region. dwmapi is looked
 * up at run time to keep it out of every program's imports. */
static void see_through(bx_host *h) {
  struct {
    DWORD flags;
    BOOL enable;
    HRGN region;
    BOOL maximized;
  } bb = {1 | 2, TRUE, NULL, FALSE};
  static long (*enable)(HWND, const void *);
  static int looked;
  if (!looked) {
    looked = 1;
    HMODULE m = LoadLibraryA("dwmapi.dll");
    if (m)
      enable = (long (*)(HWND, const void *))GetProcAddress(m, "DwmEnableBlurBehindWindow");
  }
  if (!enable)
    return;
  bb.region = CreateRectRgn(0, 0, -1, -1);
  enable(h->hwnd, &bb);
  if (bb.region)
    DeleteObject(bb.region);
}

static void set_opacity(bx_host *h) {
  if (!h->hwnd)
    return;
  if (h->wm.argb)
    __bx_host_present(h);
  else if ((DWORD)GetWindowLongPtrW(h->hwnd, GWL_EXSTYLE) & WS_EX_LAYERED_)
    SetLayeredWindowAttributes(h->hwnd, 0, h->wm.opacity, LWA_ALPHA_);
}

/* after a hint or state change: the HWND's style follows, the client area
 * stays where it is */
static void restyle(bx_window *w) {
  bx_host *h = w->host;
  if (!h->hwnd)
    return;
  DWORD style, ex, keep = WS_VISIBLE | WS_MINIMIZE | WS_MAXIMIZE | WS_DISABLED | WS_CLIPSIBLINGS;
  __bx_wm_styles(w, &style, &ex);
  DWORD cs = (DWORD)GetWindowLongPtrW(h->hwnd, GWL_STYLE), ce = (DWORD)GetWindowLongPtrW(h->hwnd, GWL_EXSTYLE);
  style |= cs & keep;
  DWORD exmask = WS_EX_TOOLWINDOW | WS_EX_APPWINDOW | WS_EX_LAYERED_ | WS_EX_NOACTIVATE_;
  DWORD nex = (ce & ~exmask) | (ex & exmask);   /* TOPMOST is changed with SetWindowPos only */
  int layered = (nex ^ ce) & WS_EX_LAYERED_ ? 1 : 0;
  if (h->wm.argb != h->wm.was_argb && (nex & ce & WS_EX_LAYERED_)) {
    /* between constant and per-pixel alpha only through no layering */
    SetWindowLongPtrW(h->hwnd, GWL_EXSTYLE, (LONG_PTR)(int)(ce & ~WS_EX_LAYERED_));
    SetWindowLongPtrW(h->hwnd, GWL_EXSTYLE, (LONG_PTR)(int)ce);
  }
  int solid = h->wm.was_argb && !h->wm.argb;
  h->wm.was_argb = h->wm.argb;
  if (style != cs || nex != ce || h->wm.was_borderless != h->wm.borderless) {
    h->wm.was_borderless = h->wm.borderless;
    SetWindowLongPtrW(h->hwnd, GWL_STYLE, (LONG_PTR)(int)style);
    SetWindowLongPtrW(h->hwnd, GWL_EXSTYLE, (LONG_PTR)(int)nex);
    UINT fl = SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED_;
    RECT r = {0, 0, 0, 0};
    if (IsIconic(h->hwnd) || IsZoomed(h->hwnd) || (h->wm.state & ST_FULLSCREEN)) {
      fl |= SWP_NOMOVE | SWP_NOSIZE;
    } else {
      r.left = w->x + w->bw + __bx.vx;
      r.top = w->y + w->bw + __bx.vy;
      r.right = r.left + w->d.width;
      r.bottom = r.top + w->d.height;
      __bx_wm_adjust(h, &r, style, nex);
    }
    h->updating++;
    SetWindowPos(h->hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, fl);
    h->updating--;
  }
  if (layered || (nex & WS_EX_LAYERED_))
    set_opacity(h);
  if (solid) {
    see_through(h);
    InvalidateRect(h->hwnd, NULL, FALSE);
  }
  HANDLE menu = GetSystemMenu(h->hwnd, FALSE);
  if (menu)
    EnableMenuItem(menu, SC_CLOSE, h->wm.no_close ? 1 : 0);   /* MF_GRAYED */
  put_extents(w);
  put_actions(w);
}

/* ---- owner windows ---- */

static HWND hidden_owner(void) {
  /* a window owned by this one (never shown) has no taskbar button */
  static HWND hw;
  if (!hw)
    hw = CreateWindowExW(WS_EX_TOOLWINDOW, (LPCWSTR)u"Static", (LPCWSTR)u"", WS_POPUP, 0, 0, 0, 0, NULL, NULL,
                         GetModuleHandleW(NULL), NULL);
  return hw;
}

HWND __bx_wm_owner(bx_window *w) {
  bx_wm *m = &w->host->wm;
  int ok;
  uint32_t id = prop32(w, BX_ATOM_WM_TRANSIENT_FOR, 0, &ok);
  m->owned = 0;
  if (ok && id) {
    bx_window *o = __bx_lookup(id, BX_RES_WINDOW);
    o = o ? __bx_toplevel(o) : NULL;
    if (o && o != w && o->host && o->host->hwnd) {
      /* no cycles: Windows would refuse or hang */
      for (HWND k = o->host->hwnd; k; k = (HWND)GetWindowLongPtrW(k, GWLP_HWNDPARENT_))
        if (k == w->host->hwnd)
          return NULL;
      m->owned = 1;
      return o->host->hwnd;
    }
  }
  if (!w->override_redirect && (m->state & ST_SKIP_TASKBAR)) {
    m->owned = 1;
    return hidden_owner();
  }
  return NULL;
}

static void reown(bx_window *w) {
  if (!w->host->hwnd)
    return;
  HWND o = __bx_wm_owner(w);
  if ((HWND)GetWindowLongPtrW(w->host->hwnd, GWLP_HWNDPARENT_) != o)
    SetWindowLongPtrW(w->host->hwnd, GWLP_HWNDPARENT_, (LONG_PTR)o);
}

/* ---- state changes ---- */

static void flash(bx_host *h, int on) {
  bx_flash f = {sizeof f, h->hwnd, on ? 3u | 12u : 0u, 0, 0};   /* caption and taskbar, until foreground */
  if (h->hwnd && (!on || GetForegroundWindow() != h->hwnd))
    FlashWindowEx(&f);
}

/* only one direction maximized: a plain window as high or wide as the work area */
static void one_way(bx_window *w, uint32_t old) {
  bx_host *h = w->host;
  bx_wm *m = &h->wm;
  RECT mon, work;
  monitor_of(h->hwnd, &mon, &work);
  int x = w->x, y = w->y, ww = w->d.width, hh = w->d.height;
  if ((m->state & ST_MAX) && !(old & ST_MAX)) {
    m->restore = (bx_rect){x, y, x + ww, y + hh};
  }
  if (!(m->state & ST_MAX_H) && (old & ST_MAX_H)) {
    x = m->restore.x1;
    ww = m->restore.x2 - m->restore.x1;
  }
  if (!(m->state & ST_MAX_V) && (old & ST_MAX_V)) {
    y = m->restore.y1;
    hh = m->restore.y2 - m->restore.y1;
  }
  if (m->state & ST_MAX_H) {
    x = work.left - __bx.vx + m->frame[0] - w->bw;
    ww = work.right - work.left - m->frame[0] - m->frame[1];
  }
  if (m->state & ST_MAX_V) {
    y = work.top - __bx.vy + m->frame[2] - w->bw;
    hh = work.bottom - work.top - m->frame[2] - m->frame[3];
  }
  if (ww < 1 || hh < 1)
    return;
  RECT r = {x + w->bw + __bx.vx, y + w->bw + __bx.vy, 0, 0};
  r.right = r.left + ww;
  r.bottom = r.top + hh;
  __bx_wm_adjust(h, &r, (DWORD)GetWindowLongPtrW(h->hwnd, GWL_STYLE), (DWORD)GetWindowLongPtrW(h->hwnd, GWL_EXSTYLE));
  SetWindowPos(h->hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void fullscreen(bx_window *w, int on) {
  bx_host *h = w->host;
  bx_wm *m = &h->wm;
  m->applying++;
  if (on) {
    m->fs_zoomed = (uint8_t)(IsZoomed(h->hwnd) != 0);
    h->updating++;
    if (m->fs_zoomed)
      ShowWindow(h->hwnd, SW_RESTORE);
    h->updating--;
    RECT wr;
    GetWindowRect(h->hwnd, &wr);
    m->fs_rect = (bx_rect){wr.left, wr.top, wr.right, wr.bottom};
    m->state |= ST_FULLSCREEN;
    restyle(w);
    RECT mon, work;
    monitor_of(h->hwnd, &mon, &work);
    SetWindowPos(h->hwnd, HWND_TOP, mon.left, mon.top, mon.right - mon.left, mon.bottom - mon.top, SWP_FRAMECHANGED_);
  } else {
    m->state &= ~(uint32_t)ST_FULLSCREEN;
    restyle(w);
    bx_rect r = m->fs_rect;
    if (m->fs_zoomed) {
      /* straight to maximized, with the old normal rectangle */
      bx_placement pl;
      memset(&pl, 0, sizeof pl);
      pl.length = sizeof pl;
      GetWindowPlacement(h->hwnd, &pl);
      RECT mon, work;
      monitor_of(h->hwnd, &mon, &work);   /* placements are in work area coordinates */
      int ox = work.left - mon.left, oy = work.top - mon.top;
      pl.normal = (RECT){r.x1 - ox, r.y1 - oy, r.x2 - ox, r.y2 - oy};
      pl.show = SW_MAXIMIZE;
      SetWindowPlacement(h->hwnd, &pl);
    } else {
      SetWindowPos(h->hwnd, NULL, r.x1, r.y1, r.x2 - r.x1, r.y2 - r.y1, SWP_NOZORDER | SWP_FRAMECHANGED_);
    }
  }
  m->applying--;
  __bx_host_sync(h);
}

/* brings the HWND from the old state to m->state (hwnd exists) */
static void apply_state(bx_window *w, uint32_t want) {
  bx_host *h = w->host;
  bx_wm *m = &h->wm;
  uint32_t old = m->state, diff = old ^ want;
  if ((diff & ST_FULLSCREEN) && (old & ST_FULLSCREEN))
    fullscreen(w, 0);
  m->state = (want & ~(uint32_t)(ST_FULLSCREEN | ST_HIDDEN)) | (m->state & (ST_FULLSCREEN | ST_HIDDEN));
  if (diff & ST_MAX) {
    int both = (want & ST_MAX) == ST_MAX, was = (old & ST_MAX) == ST_MAX;
    m->applying++;
    if (m->state & ST_FULLSCREEN) {
      m->fs_zoomed = (uint8_t)both;
    } else if (both) {
      ShowWindow(h->hwnd, SW_MAXIMIZE);
    } else {
      if (was)
        ShowWindow(h->hwnd, SW_RESTORE);
      __bx_host_sync(h);
      if ((want | old) & ST_MAX && !(was && !(want & ST_MAX)))
        one_way(w, was ? 0 : old);
    }
    m->applying--;
  }
  if (diff & (ST_ABOVE | ST_BELOW)) {
    UINT fl = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    if (want & ST_ABOVE) {
      SetWindowPos(h->hwnd, HWND_TOPMOST, 0, 0, 0, 0, fl);
    } else {
      SetWindowPos(h->hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, fl);
      if ((DWORD)GetWindowLongPtrW(h->hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) {
        /* Wine keeps an owned window topmost that is right above its owner */
        LONG_PTR o = GetWindowLongPtrW(h->hwnd, GWLP_HWNDPARENT_);
        SetWindowLongPtrW(h->hwnd, GWLP_HWNDPARENT_, 0);
        SetWindowPos(h->hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, fl);
        SetWindowLongPtrW(h->hwnd, GWLP_HWNDPARENT_, o);
      }
      if (want & ST_BELOW)
        SetWindowPos(h->hwnd, HWND_BOTTOM, 0, 0, 0, 0, fl);
    }
  }
  if (diff & ST_SKIP_TASKBAR) {
    /* the taskbar looks at the owner when the window is shown */
    int front = GetForegroundWindow() == h->hwnd;
    h->updating++;
    ShowWindow(h->hwnd, SW_HIDE);
    reown(w);
    restyle(w);
    ShowWindow(h->hwnd, front ? SW_SHOW : SW_SHOWNA);
    h->updating--;
  }
  if (diff & ST_ATTENTION)
    flash(h, (want & ST_ATTENTION) != 0);
  if ((diff & ST_FULLSCREEN) && (want & ST_FULLSCREEN))
    fullscreen(w, 1);
  __bx_host_sync(h);
  put_state(w);
}

static void size_start(bx_host *h);

/* the user (or Windows) may have changed the show state */
void __bx_wm_sync(bx_host *h) {
  bx_wm *m = &h->wm;
  if (!m->managed || !h->hwnd || !h->shown || h->updating || m->applying)
    return;
  uint32_t s = m->state;
  if (IsIconic(h->hwnd)) {
    s |= ST_HIDDEN;
  } else {
    s &= ~(uint32_t)ST_HIDDEN;
    if (!(s & ST_FULLSCREEN)) {
      if (IsZoomed(h->hwnd))
        s |= ST_MAX;
      else if ((s & ST_MAX) == ST_MAX)
        s &= ~(uint32_t)ST_MAX;
    }
  }
  if (s != m->state) {
    m->state = s;
    put_state(h->w);
  }
}

/* ---- mapping ---- */

/* the shift from the position a client asks for to its window's, for a
 * frame of the present extents (ICCCM 4.1.2.3) */
static void gravity_shift(bx_window *w, int *dx, int *dy) {
  const int *f = w->host->wm.frame;   /* left, right, top, bottom */
  int g = w->host->wm.gravity;
  if (g < 1 || g > 10)
    g = 1;
  *dx = *dy = 0;
  if (g == 10)
    return;   /* Static: the window itself stays */
  static const uint8_t col[10] = {0, 0, 1, 2, 0, 1, 2, 0, 1, 2}, row[10] = {0, 0, 0, 0, 1, 1, 1, 2, 2, 2};
  *dx = col[g] == 0 ? f[0] : col[g] == 1 ? (f[0] - f[1]) / 2 : -f[1];
  *dy = row[g] == 0 ? f[2] : row[g] == 1 ? (f[2] - f[3]) / 2 : -f[3];
}

/* before the HWND is created or shown: hints, initial state and place */
void __bx_wm_premap(bx_window *w) {
  bx_host *h = w->host;
  bx_wm *m = &h->wm;
  int ok;
  read_hints(w);
  if (w->override_redirect)
    return;
  m->state = 0;
  bx_prop *p = __bx_prop_find(w, A(NET_WM_STATE));
  if (p && p->format == 32)
    for (uint32_t i = 0; i + 4 <= p->nbytes; i += 4)
      for (int k = 0; k < NSTATES; k++)
        if (bx_le32(p->data + i) == atoms[A_ST_MODAL + k])
          m->state |= 1u << k;
  m->state &= ~(uint32_t)(ST_HIDDEN | ST_FOCUSED);
  if (!m->order)
    m->order = ++next_order;
  m->managed = 1;
  m->want = m->state;
  /* maximizing and the like happen on the shown window */
  m->state &= ST_ABOVE | ST_SKIP_TASKBAR | ST_SKIP_PAGER | ST_MODAL;
  __bx_wm_owner(w);
  put_extents(w);
  put_actions(w);
  uint32_t zero = 0;
  set32(w, A(NET_WM_DESKTOP), BX_ATOM_CARDINAL, &zero, 1);
  m->noactivate = prop32(w, A(NET_WM_USER_TIME), 0, &ok) == 0 && ok;
  if (!m->placed || m->moved_unmapped) {
    m->placed = 1;
    m->moved_unmapped = 0;
    int dx, dy;
    m->no_place = !h->user_pos && w->x == 0 && w->y == 0;
    if (m->no_place) {
      /* nothing asked for: a dialog goes over its parent, the rest where
       * Windows puts it */
      uint32_t id = prop32(w, BX_ATOM_WM_TRANSIENT_FOR, 0, &ok);
      bx_window *o = ok && id ? __bx_lookup(id, BX_RES_WINDOW) : NULL;
      o = o ? __bx_toplevel(o) : NULL;
      if (o && o != w && o->mapped) {
        w->x = o->x + (o->d.width - w->d.width) / 2;
        w->y = o->y + (o->d.height - w->d.height) / 2;
        if (w->y < m->frame[2])
          w->y = m->frame[2];
        m->no_place = 0;
      } else if (m->type == T_SPLASH) {
        w->x = (__bx.sw - w->d.width) / 2;
        w->y = (__bx.sh - w->d.height) / 2;
        m->no_place = 0;
      }
    } else {
      gravity_shift(w, &dx, &dy);
      w->x += dx;
      w->y += dy;
    }
  }
}

int __bx_wm_showcmd(bx_window *w) {
  bx_wm *m = &w->host->wm;
  if (w->override_redirect || m->type == T_POPUP)
    return SW_SHOWNOACTIVATE;
  if (m->iconic)
    return SW_SHOWMINNOACTIVE;
  return m->noactivate ? SW_SHOWNA : SW_SHOW;
}

/* the HWND is on the screen */
void __bx_wm_mapped(bx_window *w) {
  bx_host *h = w->host;
  bx_wm *m = &h->wm;
  m->was_borderless = m->borderless;
  m->was_argb = m->argb;
  if (h->wm.argb || h->wm.opacity < 255)
    set_opacity(h);
  if (w->d.depth == 32 && !h->wm.argb)
    see_through(h);
  if (!m->managed)
    return;
  if (IsIconic(h->hwnd))
    m->state |= ST_HIDDEN;
  uint32_t want = m->want | (m->state & ST_HIDDEN);
  m->iconic = 0;
  if (m->type == T_DESKTOP)
    want |= ST_BELOW;
  if (GetForegroundWindow() == h->hwnd)
    m->state |= ST_FOCUSED, want |= ST_FOCUSED;
  if (want != m->state)
    apply_state(w, want);
  else
    put_state(w);
  if (m->urgent)
    flash(h, 1);
  __bx_wm_client_list();
}

void __bx_wm_unmapped(bx_window *w) {
  bx_host *h = w->host;
  if (!h->wm.managed)
    return;
  if (h->wm.state & ST_FULLSCREEN) {
    h->updating++;
    fullscreen(w, 0);
    h->updating--;
  }
  h->wm.managed = 0;
  /* withdrawn: the window manager's properties go */
  __bx_prop_delete(w, A(NET_WM_STATE));
  __bx_prop_delete(w, A(NET_WM_DESKTOP));
  uint32_t s[2] = {0, 0};
  set32(w, A(WM_STATE), A(WM_STATE), s, 2);
  h->wm.state = 0;
  __bx_wm_client_list();
}

/* MapWindow of a window that is mapped but minimized */
void __bx_wm_remap(bx_window *w) {
  bx_host *h = w->host;
  if (h && h->hwnd && h->wm.managed && IsIconic(h->hwnd)) {
    ShowWindow(h->hwnd, SW_RESTORE);
    __bx_wm_sync(h);
  }
}

/* A ConfigureWindow request by a client: gravity, and the sizes a window
 * manager does not let it change. mask: the request's value mask. */
void __bx_wm_configure(bx_window *w, uint32_t mask, int *x, int *y, int *ww, int *hh) {
  bx_host *h = w->host;
  if (!h || w->override_redirect || !(mask & 15))
    return;
  if (!h->wm.managed || !w->mapped) {
    if (mask & 3)
      h->wm.moved_unmapped = 1;
    return;
  }
  if ((h->wm.state & ST_FULLSCREEN) || (h->wm.state & ST_MAX) == ST_MAX) {
    *x = w->x;
    *y = w->y;
    *ww = w->d.width;
    *hh = w->d.height;
    return;
  }
  int dx, dy;
  gravity_shift(w, &dx, &dy);
  if (mask & 1)
    *x += dx;
  if (mask & 2)
    *y += dy;
}

/* ---- property changes ---- */

/* an icon from WM_HINTS, for clients without _NET_WM_ICON */
static void hints_icon(bx_window *w) {
  int ok;
  bx_prop *p = __bx_prop_find(w, A(NET_WM_ICON));
  if (p && p->nbytes)
    return;
  uint32_t f = prop32(w, BX_ATOM_WM_HINTS, 0, &ok);
  if (!ok || !(f & 4))
    return;
  bx_pixmap *pm = __bx_lookup(prop32(w, BX_ATOM_WM_HINTS, 3, &ok), BX_RES_PIXMAP);
  bx_pixmap *mk = f & 32 ? __bx_lookup(prop32(w, BX_ATOM_WM_HINTS, 7, &ok), BX_RES_PIXMAP) : NULL;
  if (!pm || pm->d.width > 1024 || pm->d.height > 1024)
    return;
  if (mk && (mk->d.width != pm->d.width || mk->d.height != pm->d.height || mk->d.depth != 1))
    mk = NULL;
  size_t n = (size_t)pm->d.width * pm->d.height;
  uint32_t *argb = malloc(n * 4);
  if (!argb)
    return;
  for (size_t i = 0; i < n; i++) {
    uint32_t v = pm->px[i];
    if (pm->d.depth == 1)
      v = v & 1 ? 0 : 0xffffff;
    argb[i] = mk && !(mk->px[i] & 1) ? 0 : 0xff000000u | v;
  }
  __bx_host_set_icon(w, argb, pm->d.width, pm->d.height);
  free(argb);
}

void __bx_wm_property(bx_window *w, uint32_t name) {
  bx_host *h = w->host;
  if (!h || !atoms[0])
    return;
  if (name == BX_ATOM_WM_HINTS)
    hints_icon(w);
  if (!h->hwnd)
    return;   /* everything is read at the first map */
  bx_wm *m = &h->wm;
  if (name == BX_ATOM_WM_HINTS) {
    int was = m->urgent, iconic = m->iconic;
    read_hints(w);
    m->iconic = (uint8_t)iconic;
    if (m->urgent != was && m->managed && h->shown)
      flash(h, m->urgent);
  } else if (name == A(NET_WM_WINDOW_OPACITY)) {
    read_hints(w);
    restyle(w);
  } else if (w->override_redirect) {
    return;
  } else if (name == A(MOTIF_HINTS) || name == A(NET_WM_WINDOW_TYPE) || name == BX_ATOM_WM_NORMAL_HINTS) {
    read_hints(w);
    restyle(w);
  } else if (name == BX_ATOM_WM_TRANSIENT_FOR) {
    read_hints(w);
    reown(w);
    restyle(w);
  }
}

/* ---- client messages ---- */

static void begin_moveresize(bx_window *w, int dir) {
  bx_host *h = w->host;
  if (!h || !h->hwnd || !h->shown || IsIconic(h->hwnd))
    return;
  /* the modal loop must not run inside a request: post it */
  PostMessageW(h->hwnd, WM_BX_MOVERESIZE, (WPARAM)dir, 0);
}

static void run_moveresize(bx_host *h, int dir) {
  bx_window *w = h->w;
  /* _NET_WM_MOVERESIZE's directions as WMSZ_ codes */
  static const uint8_t wmsz[8] = {4, 3, 5, 2, 8, 6, 7, 1};
  if (dir <= 8 && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000) && !(GetAsyncKeyState(VK_RBUTTON) & 0x8000) &&
      !(GetAsyncKeyState(VK_MBUTTON) & 0x8000))
    return;   /* the button is already up */
  if (dir <= 7 && (h->wm.no_resize || (h->wm.state & ST_FULLSCREEN)))
    return;
  if (dir == 8 && (h->wm.state & ST_FULLSCREEN))
    return;
  __bx_input_cancel_grab();   /* the window manager takes the pointer */
  ReleaseCapture();
  POINT pt = {0, 0};
  GetCursorPos(&pt);
  LPARAM lp = (LPARAM)((pt.x & 0xffff) | (pt.y & 0xffff) << 16);
  uint32_t id = w->d.r.id;
  size_start(h);
  h->wm.in_moveresize = 1;
  if (dir <= 7)
    SendMessageW(h->hwnd, WM_SYSCOMMAND, (WPARAM)(SC_SIZE_ | wmsz[dir]), lp);
  else if (dir == 8)
    SendMessageW(h->hwnd, WM_SYSCOMMAND, (WPARAM)(SC_MOVE_ | HTCAPTION), lp);
  else
    SendMessageW(h->hwnd, WM_SYSCOMMAND, (WPARAM)(dir == 9 ? SC_SIZE_ : SC_MOVE_), 0);
  w = __bx_lookup(id, BX_RES_WINDOW);
  if (w && w->host)
    w->host->wm.in_moveresize = 0;
  __bx.buttons = 0;   /* the loop consumed the release */
}

/* a ClientMessage (format 32) sent to the root */
void __bx_wm_client_message(const unsigned char *ev) {
  uint32_t type = bx_le32(ev + 8), d[5];
  for (int i = 0; i < 5; i++)
    d[i] = bx_le32(ev + 12 + 4 * i);
  bx_window *w = __bx_lookup(bx_le32(ev + 4), BX_RES_WINDOW);
  if (type == A(WM_PROTOCOLS) && d[0] == A(NET_WM_PING)) {
    w = __bx_lookup(d[2], BX_RES_WINDOW);   /* the pong names the window in data[2] */
    if (w && w->host)
      w->host->wm.ping_time = 0;
    return;
  }
  if (!w || w == __bx.root || w->parent != __bx.root || !w->host)
    return;
  bx_host *h = w->host;
  bx_wm *m = &h->wm;
  if (type == A(NET_REQUEST_FRAME_EXTENTS)) {
    read_hints(w);
    put_extents(w);
    return;
  }
  if (!m->managed || !h->hwnd)
    return;
  if (type == A(NET_WM_STATE)) {
    uint32_t want = m->state;
    for (int k = 1; k <= 2; k++)
      for (int i = 0; i < NSTATES; i++)
        if (d[k] && d[k] == atoms[A_ST_MODAL + i] && !((1u << i) & (ST_HIDDEN | ST_FOCUSED))) {
          uint32_t bit = 1u << i;
          want = d[0] == 0 ? want & ~bit : d[0] == 1 ? want | bit : want ^ bit;
        }
    if (want != m->state)
      apply_state(w, want);
  } else if (type == A(NET_ACTIVE_WINDOW)) {
    if (IsIconic(h->hwnd))
      ShowWindow(h->hwnd, SW_RESTORE);
    SetForegroundWindow(h->hwnd);
    SetFocus(h->hwnd);
    __bx_wm_sync(h);
  } else if (type == A(NET_CLOSE_WINDOW)) {
    PostMessageW(h->hwnd, WM_CLOSE, 0, 0);
  } else if (type == A(NET_WM_MOVERESIZE)) {
    if (d[2] <= 10)
      begin_moveresize(w, (int)d[2]);
    else if (d[2] == 11 && m->in_moveresize)
      PostMessageW(h->hwnd, 0x001F, 0, 0);   /* WM_CANCELMODE */
  } else if (type == A(NET_MOVERESIZE_WINDOW)) {
    int g = m->gravity, x = w->x, y = w->y, ww = w->d.width, hh = w->d.height;
    uint32_t mask = d[0] >> 8 & 15;
    if (mask & 1)
      x = (int)d[1];
    if (mask & 2)
      y = (int)d[2];
    if (mask & 4)
      ww = (int)d[3];
    if (mask & 8)
      hh = (int)d[4];
    if (d[0] & 0xff)
      m->gravity = (uint8_t)(d[0] & 0xff);
    if (ww > 0 && hh > 0 && ww < 32768 && hh < 32768) {
      __bx_wm_configure(w, mask, &x, &y, &ww, &hh);
      __bx_configure_top(w, x, y, ww, hh);
    }
    m->gravity = (uint8_t)g;
  } else if (type == A(WM_CHANGE_STATE)) {
    if (d[0] == 3 && !IsIconic(h->hwnd)) {
      ShowWindow(h->hwnd, SW_MINIMIZE);
      __bx_wm_sync(h);
    }
  }
}

/* ---- focus and closing ---- */

/* the HWND got (lost) the keyboard focus */
void __bx_wm_focus(bx_host *h, int in) {
  bx_window *w = h->w;
  bx_wm *m = &h->wm;
  if (m->managed) {
    uint32_t s = m->state;
    if (in)
      s = (s | ST_FOCUSED) & ~(uint32_t)ST_ATTENTION;
    else
      s &= ~(uint32_t)ST_FOCUSED;
    if (s != m->state) {
      m->state = s;
      put_state(w);
    }
  }
  uint32_t id = in ? w->d.r.id : 0;
  if (m->managed)
    set32(__bx.root, A(NET_ACTIVE_WINDOW), BX_ATOM_WINDOW, &id, 1);
  if (!in) {
    __bx_input_focus(w, 0);
    return;
  }
  /* ICCCM input models: the input hint says whether the window manager sets
   * the focus, WM_TAKE_FOCUS whether the client wants to be told */
  if (m->input || w->override_redirect)
    __bx_input_focus(w, 1);
  if (m->managed && has_protocol(w, A(WM_TAKE_FOCUS)))
    protocol_message(w, A(WM_TAKE_FOCUS), __bx_time(), 0);
}

void __bx_wm_close(bx_host *h) {
  bx_window *w = h->w;
  if (h->wm.no_close)
    return;
  uint32_t now = __bx_time();
  if (h->wm.ping_time && now - h->wm.ping_time > 5000 && w->d.r.owner) {
    /* it was asked to close more than 5 seconds ago and does not answer */
    __bx_kill_client(w->d.r.owner);
    return;
  }
  if (has_protocol(w, A(NET_WM_PING)) && has_protocol(w, A(WM_DELETE_WINDOW)) && !h->wm.ping_time) {
    h->wm.ping_time = now;
    protocol_message(w, A(NET_WM_PING), now, w->d.r.id);
  }
  __bx_host_close(w);
}

/* ---- window messages ---- */

/* where a sizing drag began: the pointer and the window */
static void size_start(bx_host *h) {
  POINT pt = {0, 0};
  RECT r = {0, 0, 0, 0};
  GetCursorPos(&pt);
  GetWindowRect(h->hwnd, &r);
  h->wm.drag_x = pt.x;
  h->wm.drag_y = pt.y;
  h->wm.drag_rect = (bx_rect){r.left, r.top, r.right, r.bottom};
}

static void constrain(bx_host *h, int edge, RECT *r) {
  const bx_wm *m = &h->wm;
  int stepped = m->inc_w > 1 || m->inc_h > 1 || (m->asp[0] > 0 && m->asp[1] > 0);
  if (!stepped)
    return;   /* the size limits are in WM_GETMINMAXINFO */
  /* The wanted rectangle, from where the drag began: the one in the message
   * may be relative to the last one we changed, and small steps get lost. */
  POINT pt;
  if (GetCursorPos(&pt) && m->drag_rect.x2 > m->drag_rect.x1) {
    int dx = pt.x - m->drag_x, dy = pt.y - m->drag_y;
    r->left = m->drag_rect.x1 + (edge == 1 || edge == 4 || edge == 7 ? dx : 0);
    r->right = m->drag_rect.x2 + (edge == 2 || edge == 5 || edge == 8 ? dx : 0);
    r->top = m->drag_rect.y1 + (edge == 3 || edge == 4 || edge == 5 ? dy : 0);
    r->bottom = m->drag_rect.y2 + (edge == 6 || edge == 7 || edge == 8 ? dy : 0);
  }
  DWORD style = (DWORD)GetWindowLongPtrW(h->hwnd, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(h->hwnd, GWL_EXSTYLE);
  RECT z = {0, 0, 0, 0};
  __bx_wm_adjust(h, &z, style, ex);
  int fw = z.right - z.left, fh = z.bottom - z.top;
  int w = r->right - r->left - fw, hh = r->bottom - r->top - fh, ow = w, oh = hh;
  if (m->asp[0] > 0 && m->asp[1] > 0 && m->asp[2] > 0 && m->asp[3] > 0) {
    long aw = w - m->abase_w, ah = hh - m->abase_h;
    int vert = edge == 3 || edge == 6;   /* top or bottom edge: the width follows */
    if (aw > 0 && ah > 0) {
      if ((long)aw * m->asp[1] < (long)ah * m->asp[0]) {   /* too narrow */
        if (vert)
          aw = (ah * m->asp[0] + m->asp[1] - 1) / m->asp[1];
        else
          ah = aw * m->asp[1] / m->asp[0];
      } else if ((long)aw * m->asp[3] > (long)ah * m->asp[2]) {   /* too wide */
        if (vert)
          aw = ah * m->asp[2] / m->asp[3];
        else
          ah = (aw * m->asp[3] + m->asp[2] - 1) / m->asp[2];
      }
      w = (int)aw + m->abase_w;
      hh = (int)ah + m->abase_h;
    }
  }
  if (m->inc_w > 1)
    w = m->base_w + (w - m->base_w) / m->inc_w * m->inc_w;
  if (m->inc_h > 1)
    hh = m->base_h + (hh - m->base_h) / m->inc_h * m->inc_h;
  if (w < h->min_w)
    w = h->min_w;
  if (hh < h->min_h)
    hh = h->min_h;
  if (w < 1)
    w = 1;
  if (hh < 1)
    hh = 1;
  if (h->max_w && w > h->max_w)
    w = h->max_w;
  if (h->max_h && hh > h->max_h)
    hh = h->max_h;
  int dw = w - ow, dh = hh - oh;
  if (edge == 1 || edge == 4 || edge == 7)   /* the left edges move */
    r->left -= dw;
  else
    r->right += dw;
  if (edge == 3 || edge == 4 || edge == 5)
    r->top -= dh;
  else
    r->bottom += dh;
}

/* returns 1 when the message is dealt with (*res is its result) */
int __bx_wm_msg(bx_host *h, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *res) {
  bx_window *w = h->w;
  *res = 0;
  switch (msg) {
  case WM_NCCALCSIZE:
    if (!h->wm.borderless)
      return 0;
    if (wp && IsZoomed(hwnd)) {
      RECT mon, work;
      monitor_of(hwnd, &mon, &work);
      RECT *r = (RECT *)lp;
      if (r->left < work.left)
        r->left = work.left;
      if (r->top < work.top)
        r->top = work.top;
      if (r->right > work.right)
        r->right = work.right;
      if (r->bottom > work.bottom)
        r->bottom = work.bottom;
    }
    return 1;   /* the client area is the whole window */
  case WM_GETMINMAXINFO:
    if (h->wm.borderless) {   /* maximized, it is exactly the work area */
      MINMAXINFO *mm = (MINMAXINFO *)lp;
      RECT mon, work;
      monitor_of(hwnd, &mon, &work);
      mm->ptMaxPosition.x = work.left - mon.left;
      mm->ptMaxPosition.y = work.top - mon.top;
      mm->ptMaxSize.x = work.right - work.left;
      mm->ptMaxSize.y = work.bottom - work.top;
    }
    return 0;
  case WM_NCHITTEST:
    if (!h->wm.borderless)
      return 0;
    *res = HTCLIENT;
    return 1;
  case WM_NCPAINT_:
    return h->wm.borderless;
  case WM_NCACTIVATE_:
    if (!h->wm.borderless)
      return 0;
    *res = TRUE;
    return 1;
  case WM_NCLBUTTONDOWN_:
    size_start(h);
    return 0;
  case WM_SIZING_:
    if (w->override_redirect)
      return 0;
    constrain(h, (int)wp, (RECT *)lp);
    *res = TRUE;
    return 1;
  case WM_MOUSEACTIVATE:
    if (!w->override_redirect && h->wm.type != T_POPUP)
      return 0;
    *res = 3;   /* MA_NOACTIVATE */
    return 1;
  case WM_ACTIVATEAPP_:
    /* the user went to another program: a menu that has grabbed the pointer
     * would see a click outside on X and go away */
    if (!wp)
      __bx_input_outside_click();
    return 0;
  case WM_BX_MOVERESIZE:
    run_moveresize(h, (int)wp);
    return 1;
  case WM_SETTINGCHANGE_:
    __bx_desk_changed(0);
    set_workarea();
    return 0;
  }
  return 0;
}
