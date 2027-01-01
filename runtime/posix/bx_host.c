/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_host.c - BX: the Win32 side of the built-in X server.
 *
 * Every top-level X window (a child of the root) gets a bx_host: a 32 bpp
 * top-down DIB section that is the window's backing store (X's 24-bit
 * TrueColor pixels in LSBFirst order are exactly Windows' BGRX bytes, so
 * drawing writes straight into it), and, from its first MapWindow on, an
 * HWND that shows it. Subwindows are only regions of their top-level's
 * backing store (bx_window.c / bx_draw.c). Damage is collected during a pass
 * over the clients and pushed to the screen by __bx_host_flush.
 *
 * Input arrives as window messages on the BX thread and is turned into X
 * events by bx_window.c. Keycodes are the scan code plus 8 for the main
 * block, with the evdev numbers for the extended keys, so a key keeps its
 * keycode whatever the layout; keysyms come from the current Windows layout
 * (ToUnicodeEx). */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

#define BX_CLASS u"AndoCBXWindow"
#define BX_CLIP_CLASS u"AndoCBXClipboard"
#define SC_KEYMENU_ 0xF100
#define VK_SNAPSHOT_ 0x2C
#define VK_CANCEL_ 0x03
#define VK_F4_ 0x73
#define TIMER_SIZEMOVE 1

static HINSTANCE inst;
static HWND clip_hwnd;
static int clip_class_ok;
static bx_host *hosts;
static HKL kbd_layout;
static HCURSOR arrow_cursor;
static bx_window *input_top;   /* top-level of the message being handled */

/* ---- small helpers ---- */

/* UTF-8 (or Latin-1 when latin1) to a malloc'd NUL-terminated UTF-16 string */
uint16_t *__bx_to_utf16(const unsigned char *s, size_t n, int latin1) {
  uint16_t *w = malloc((n + 1) * sizeof *w);
  if (!w)
    return NULL;
  size_t o = 0;
  for (size_t i = 0; i < n;) {
    uint32_t c = s[i];
    if (latin1 || c < 0x80) {
      i++;
    } else {
      int k = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : -1;
      if (k < 0 || i + (size_t)k >= n) {
        w[o++] = 0xfffd;
        i++;
        continue;
      }
      c &= 0x3fu >> k;
      int ok = 1;
      for (int j = 1; j <= k; j++) {
        if ((s[i + j] & 0xc0) != 0x80)
          ok = 0;
        c = c << 6 | (s[i + j] & 0x3f);
      }
      if (!ok) {
        w[o++] = 0xfffd;
        i++;
        continue;
      }
      i += (size_t)k + 1;
    }
    if (c == 0)
      continue;
    if (c >= 0x10000 && c <= 0x10ffff) {
      c -= 0x10000;
      w[o++] = (uint16_t)(0xd800 | c >> 10);
      w[o++] = (uint16_t)(0xdc00 | (c & 0x3ff));
    } else if (c < 0x10000) {
      w[o++] = (uint16_t)c;
    } else {
      w[o++] = 0xfffd;
    }
  }
  w[o] = 0;
  return w;
}

/* UTF-16 (n units) to UTF-8 (latin1: Latin-1, '?' for the rest); malloc'd;
 * CR LF becomes LF */
unsigned char *__bx_from_utf16(const uint16_t *w, size_t n, int latin1, size_t *outlen) {
  unsigned char *s = malloc(n * 3 + 1);
  if (!s)
    return NULL;
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    uint32_t c = w[i];
    if (c == '\r' && i + 1 < n && w[i + 1] == '\n')
      continue;
    if (c >= 0xd800 && c < 0xdc00 && i + 1 < n && w[i + 1] >= 0xdc00 && w[i + 1] < 0xe000) {
      c = 0x10000 + ((c - 0xd800) << 10) + (w[i + 1] - 0xdc00);
      i++;
    }
    if (latin1) {
      s[o++] = c < 0x100 ? (unsigned char)c : '?';
    } else if (c < 0x80) {
      s[o++] = (unsigned char)c;
    } else if (c < 0x800) {
      s[o++] = (unsigned char)(0xc0 | c >> 6);
      s[o++] = (unsigned char)(0x80 | (c & 0x3f));
    } else if (c < 0x10000) {
      s[o++] = (unsigned char)(0xe0 | c >> 12);
      s[o++] = (unsigned char)(0x80 | (c >> 6 & 0x3f));
      s[o++] = (unsigned char)(0x80 | (c & 0x3f));
    } else {
      s[o++] = (unsigned char)(0xf0 | c >> 18);
      s[o++] = (unsigned char)(0x80 | (c >> 12 & 0x3f));
      s[o++] = (unsigned char)(0x80 | (c >> 6 & 0x3f));
      s[o++] = (unsigned char)(0x80 | (c & 0x3f));
    }
  }
  s[o] = 0;
  *outlen = o;
  return s;
}

static bx_host *host_of(HWND hwnd) {
  return (bx_host *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
}

/* ---- screen ---- */

BOOL UpdateLayeredWindow(HWND h, HDC dst, POINT *at, void *size, HDC src, POINT *from, COLORREF key, void *blend,
                         DWORD flags);
typedef BOOL (*dpi_ctx_fn)(HANDLE);

int __bx_host_init(void) {
  inst = GetModuleHandleW(NULL);
  /* X clients draw in device pixels: per-monitor DPI awareness keeps
   * Windows from scaling (and blurring) their windows */
  HMODULE u32 = GetModuleHandleW(u"user32.dll");
  dpi_ctx_fn set_ctx = u32 ? (dpi_ctx_fn)(void *)GetProcAddress(u32, "SetProcessDpiAwarenessContext") : NULL;
  if (!set_ctx || !set_ctx((HANDLE)(intptr_t)-4))   /* PER_MONITOR_AWARE_V2 */
    if (!set_ctx || !set_ctx((HANDLE)(intptr_t)-3))   /* PER_MONITOR_AWARE */
      SetProcessDPIAware();
  arrow_cursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
  extern LRESULT __bx_wndproc(HWND, UINT, WPARAM, LPARAM);
  extern LRESULT __bx_clip_wndproc(HWND, UINT, WPARAM, LPARAM);
  WNDCLASSEXW wc;
  memset(&wc, 0, sizeof wc);
  wc.cbSize = sizeof wc;
  wc.style = CS_DBLCLKS * 0;
  wc.lpfnWndProc = __bx_wndproc;
  wc.hInstance = inst;
  wc.hCursor = NULL;
  wc.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
  wc.lpszClassName = (LPCWSTR)BX_CLASS;
  if (!RegisterClassExW(&wc))
    return -1;
  memset(&wc, 0, sizeof wc);
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = __bx_clip_wndproc;
  wc.hInstance = inst;
  wc.lpszClassName = (LPCWSTR)BX_CLIP_CLASS;
  clip_class_ok = RegisterClassExW(&wc) != 0;
  return 0;
}

/* What belongs to the BX thread (__bx_host_init runs on the first
 * connecting thread): the clipboard window and the thread's keyboard
 * layout. Called from everything that needs them, all on the BX thread. */
static void thread_init(void) {
  static int done;
  if (done)
    return;
  done = 1;
  if (clip_class_ok)
    clip_hwnd = CreateWindowExW(0, (LPCWSTR)BX_CLIP_CLASS, (LPCWSTR)u"BX clipboard", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                NULL, inst, NULL);
  if (clip_hwnd)
    AddClipboardFormatListener(clip_hwnd);   /* WM_CLIPBOARDUPDATE, for XFIXES */
  kbd_layout = GetKeyboardLayout(0);
}

HWND __bx_clip_hwnd(void) {
  thread_init();
  return clip_hwnd;
}

void __bx_host_screen(int *w, int *h, int *mmw, int *mmh, int *vx, int *vy) {
  int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
  int cw = GetSystemMetrics(SM_CXVIRTUALSCREEN), ch = GetSystemMetrics(SM_CYVIRTUALSCREEN);
  if (cw <= 0 || ch <= 0) {
    x = y = 0;
    cw = GetSystemMetrics(SM_CXSCREEN);
    ch = GetSystemMetrics(SM_CYSCREEN);
  }
  if (cw <= 0 || ch <= 0) {
    cw = 1280;
    ch = 1024;
  }
  *w = cw;
  *h = ch;
  /* the size in millimetres the primary monitor reports, scaled to the whole
   * screen; one that cannot be true gives way to the logical resolution */
  int dpi = __bx_desk_dpi(), pw = 0, ph = 0, mw = 0, mh = 0;
  HDC dc = GetDC(NULL);
  if (dc) {
    pw = GetDeviceCaps(dc, HORZRES);
    ph = GetDeviceCaps(dc, VERTRES);
    mw = GetDeviceCaps(dc, HORZSIZE);
    mh = GetDeviceCaps(dc, VERTSIZE);
    ReleaseDC(NULL, dc);
  }
  int rx = mw > 0 ? (int)(pw * 254L / (mw * 10L)) : 0, ry = mh > 0 ? (int)(ph * 254L / (mh * 10L)) : 0;
  if (rx < 40 || rx > 600 || ry < 40 || ry > 600 || rx > ry * 5 / 4 || ry > rx * 5 / 4) {
    *mmw = (int)((cw * 254L + dpi * 5L) / (dpi * 10L));
    *mmh = (int)((ch * 254L + dpi * 5L) / (dpi * 10L));
  } else {
    *mmw = (int)(((long)cw * mw + pw / 2) / pw);
    *mmh = (int)(((long)ch * mh + ph / 2) / ph);
  }
  *vx = x;
  *vy = y;
}

/* ---- backing store ---- */

static int make_dib(bx_host *h, int w, int hh) {
  if (w < 1)
    w = 1;
  if (hh < 1)
    hh = 1;
  BITMAPINFO bi;
  memset(&bi, 0, sizeof bi);
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -hh;   /* top-down */
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void *bits = NULL;
  HBITMAP dib = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
  if (!dib || !bits) {
    if (dib)
      DeleteObject(dib);
    return -1;
  }
  uint32_t *px = bits;
  /* keep the north-west content */
  if (h->px) {
    int cw = w < h->pw ? w : h->pw, chh = hh < h->ph ? hh : h->ph;
    for (int y = 0; y < chh; y++)
      memcpy(px + (size_t)y * w, h->px + (size_t)y * h->pw, (size_t)cw * 4);
  }
  if (!h->memdc)
    h->memdc = CreateCompatibleDC(NULL);
  if (!h->memdc) {
    DeleteObject(dib);
    return -1;
  }
  HGDIOBJ old = SelectObject(h->memdc, dib);
  if (h->dib)
    DeleteObject(h->dib);
  else
    h->olddib = old;
  h->dib = dib;
  h->px = px;
  h->pw = w;
  h->ph = hh;
  return 0;
}

int __bx_host_create(bx_window *w) {
  if (w->host)
    return 0;
  bx_host *h = calloc(1, sizeof *h);
  if (!h)
    return -1;
  h->w = w;
  h->dirty.x1 = h->dirty.y1 = 1;
  if (w->cls == 1 && make_dib(h, w->d.width, w->d.height) < 0) {
    free(h);
    return -1;
  }
  h->hnext = hosts;
  if (hosts)
    hosts->hprev = h;
  hosts = h;
  w->host = h;
  return 0;
}

void __bx_host_destroy(bx_window *w) {
  bx_host *h = w->host;
  if (!h)
    return;
  w->host = NULL;
  if (input_top == w)
    input_top = NULL;
  if (h->hwnd) {
    if (h->drops)
      __bx_clip_drop_revoke(h->hwnd);
    SetWindowLongPtrW(h->hwnd, GWLP_USERDATA, 0);
    DestroyWindow(h->hwnd);
  }
  if (h->memdc) {
    if (h->olddib)
      SelectObject(h->memdc, h->olddib);
    DeleteDC(h->memdc);
  }
  if (h->dib)
    DeleteObject(h->dib);
  if (h->pdc)
    DeleteDC(h->pdc);
  if (h->pdib)
    DeleteObject(h->pdib);
  if (h->icon_big)
    DestroyIcon(h->icon_big);
  if (h->icon_small)
    DestroyIcon(h->icon_small);
  if (h->hprev)
    h->hprev->hnext = h->hnext;
  else
    hosts = h->hnext;
  if (h->hnext)
    h->hnext->hprev = h->hprev;
  free(h);
}

void __bx_host_resize(bx_window *w) {
  bx_host *h = w->host;
  if (!h || w->cls != 1)
    return;
  if (h->pw == w->d.width && h->ph == w->d.height)
    return;
  make_dib(h, w->d.width, w->d.height);   /* on failure the old one stays: drawing is clipped to it */
}

void __bx_host_damage(bx_host *h, int x1, int y1, int x2, int y2) {
  if (!h || x1 >= x2 || y1 >= y2)
    return;
  if (__bx_ndamage) {
    bx_rect r = {x1, y1, x2, y2};
    __bx_damage_host(h->w, &r);
  }
  if (h->dirty.x1 >= h->dirty.x2) {
    h->dirty.x1 = x1;
    h->dirty.y1 = y1;
    h->dirty.x2 = x2;
    h->dirty.y2 = y2;
    return;
  }
  if (x1 < h->dirty.x1)
    h->dirty.x1 = x1;
  if (y1 < h->dirty.y1)
    h->dirty.y1 = y1;
  if (x2 > h->dirty.x2)
    h->dirty.x2 = x2;
  if (y2 > h->dirty.y2)
    h->dirty.y2 = y2;
}

void __bx_host_flush(void) {
  for (bx_host *h = hosts; h; h = h->hnext) {
    if (h->dirty.x1 >= h->dirty.x2)
      continue;
    if (h->hwnd && h->shown && h->wm.argb) {
      __bx_host_present(h);
    } else if (h->hwnd && h->shown) {
      RECT r = {h->dirty.x1, h->dirty.y1, h->dirty.x2, h->dirty.y2};
      InvalidateRect(h->hwnd, &r, FALSE);
      UpdateWindow(h->hwnd);
    }
    h->dirty.x1 = h->dirty.x2 = 0;
  }
}

/* ---- the HWND ---- */

static void outer_rect(bx_window *w, DWORD style, DWORD ex, RECT *r) {
  r->left = w->x + w->bw + __bx.vx;
  r->top = w->y + w->bw + __bx.vy;
  r->right = r->left + w->d.width;
  r->bottom = r->top + w->d.height;
  __bx_wm_adjust(w->host, r, style, ex);
}

/* the X window follows the HWND (moved or resized by the user) */
void __bx_host_sync(bx_host *h) {
  if (!h->hwnd || h->updating || IsIconic(h->hwnd) || !h->w)
    return;
  RECT cr;
  if (!GetClientRect(h->hwnd, &cr))
    return;
  POINT o = {0, 0};
  ClientToScreen(h->hwnd, &o);
  int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
  if (cw < 1 || ch < 1)
    return;
  bx_window *w = h->w;
  __bx_host_moved(w, o.x - __bx.vx - w->bw, o.y - __bx.vy - w->bw, cw, ch);
}

void __bx_host_shape(bx_window *w) {
  bx_host *h = w->host;
  if (!h || !h->hwnd)
    return;
  HRGN rgn = NULL;
  if (w->shape && w->shape->set[BX_SHAPE_BOUNDING]) {
    const bx_region *g = &w->shape->g[BX_SHAPE_BOUNDING];
    size_t size = sizeof(RGNDATAHEADER) + sizeof(RECT) * (size_t)g->n;
    RGNDATA *d = calloc(1, size + sizeof(RECT));
    if (!d)
      return;
    /* the client area's place in the window */
    RECT wr = {0, 0, 0, 0};
    POINT o = {0, 0};
    GetWindowRect(h->hwnd, &wr);
    ClientToScreen(h->hwnd, &o);
    int dx = o.x - wr.left, dy = o.y - wr.top;
    RECT *q = (RECT *)d->Buffer;
    for (int i = 0; i < g->n; i++)
      q[i] = (RECT){g->r[i].x1 + dx, g->r[i].y1 + dy, g->r[i].x2 + dx, g->r[i].y2 + dy};
    bx_rect e = __bx_region_extents(g);
    d->rdh.dwSize = sizeof(RGNDATAHEADER);
    d->rdh.iType = 1;   /* RDH_RECTANGLES */
    d->rdh.nCount = (DWORD)g->n;
    d->rdh.nRgnSize = (DWORD)(sizeof(RECT) * (size_t)g->n);
    d->rdh.rcBound = (RECT){e.x1 + dx, e.y1 + dy, e.x2 + dx, e.y2 + dy};
    rgn = g->n ? ExtCreateRegion(NULL, (DWORD)size, d) : CreateRectRgn(0, 0, 0, 0);
    free(d);
    if (!rgn)
      return;
  }
  h->updating++;
  if (!SetWindowRgn(h->hwnd, rgn, TRUE) && rgn)   /* on success the system owns rgn */
    DeleteObject(rgn);
  h->updating--;
}

static uint16_t *prop_text(bx_window *w, const char *name, int len, int *ok) {
  uint32_t a = __bx_atom(name, len, 1);
  *ok = 0;
  if (!a)
    return NULL;
  bx_prop *p = __bx_prop_find(w, a);
  if (!p || p->format != 8)
    return NULL;
  uint32_t utf8 = __bx_atom("UTF8_STRING", 11, 1);
  *ok = 1;
  return __bx_to_utf16(p->data, p->nbytes, utf8 == 0 || p->type != utf8);
}

static void apply_title(bx_host *h) {
  if (!h->hwnd)
    return;
  int ok;
  uint16_t *t = prop_text(h->w, "_NET_WM_NAME", 12, &ok);
  if (!t)
    t = prop_text(h->w, "WM_NAME", 7, &ok);
  SetWindowTextW(h->hwnd, (LPCWSTR)(t ? t : u""));
  free(t);
}

static void create_hwnd(bx_window *w) {
  bx_host *h = w->host;
  DWORD style, ex;
  HWND owner = __bx_wm_owner(w);
  __bx_wm_styles(w, &style, &ex);
  RECT r;
  outer_rect(w, style, ex, &r);
  int x = r.left, y = r.top;
  if (!w->override_redirect && h->wm.no_place)
    x = y = CW_USEDEFAULT;   /* no position asked for: Windows places it */
  h->updating++;
  h->hwnd = CreateWindowExW(ex, (LPCWSTR)BX_CLASS, (LPCWSTR)u"", style, x, y, r.right - r.left, r.bottom - r.top,
                            owner, NULL, inst, h);
  h->updating--;
  if (!h->hwnd)
    return;
  if (w->shape)
    __bx_host_shape(w);
  apply_title(h);
  if (h->icon_big)
    SendMessageW(h->hwnd, WM_SETICON, ICON_BIG, (LPARAM)h->icon_big);
  if (h->icon_small)
    SendMessageW(h->hwnd, WM_SETICON, ICON_SMALL, (LPARAM)h->icon_small);
}

void __bx_host_map(bx_window *w, int map) {
  bx_host *h = w->host;
  if (!h || w->cls != 1)
    return;
  if (map) {
    __bx_wm_premap(w);
    if (!h->hwnd)
      create_hwnd(w);
    else
      __bx_host_configure(w);
    if (!h->hwnd)
      return;
    h->updating++;
    if (h->wm.argb)
      __bx_host_present(h);
    ShowWindow(h->hwnd, __bx_wm_showcmd(w));
    if (w->override_redirect)
      SetWindowPos(h->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    h->updating--;
    h->shown = 1;
    __bx_wm_mapped(w);
    __bx_clip_mapped(w);
    __bx_host_sync(h);
    RECT all = {0, 0, h->pw, h->ph};
    InvalidateRect(h->hwnd, &all, FALSE);
  } else {
    if (h->hwnd)
      __bx_wm_unmapped(w);
    h->shown = 0;
    if (h->hwnd) {
      h->updating++;
      ShowWindow(h->hwnd, SW_HIDE);
      h->updating--;
    }
  }
}

/* An ARGB window is shown with per-pixel alpha: X's pixels are premultiplied,
 * as UpdateLayeredWindow wants them. Windows lets clicks through where alpha
 * is 0 but X does not, so those pixels get alpha 1 in the copy presented. */
void __bx_host_present(bx_host *h) {
  if (!h->hwnd || !h->px)
    return;
  int w = h->pw, hh = h->ph;
  RECT now;
  /* UpdateLayeredWindow also sets the size: not to one that is out of date */
  if (h->shown && (IsIconic(h->hwnd) || !GetWindowRect(h->hwnd, &now) || now.right - now.left != w ||
                   now.bottom - now.top != hh))
    return;
  if (!h->pdc)
    h->pdc = CreateCompatibleDC(NULL);
  if (!h->pdc)
    return;
  bx_rect d = h->dirty;
  if (h->ppw != w || h->pph != hh) {
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -hh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP dib = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dib)
      return;
    SelectObject(h->pdc, dib);
    if (h->pdib)
      DeleteObject(h->pdib);
    h->pdib = dib;
    h->ppx = bits;
    h->ppw = w;
    h->pph = hh;
    d.x1 = d.x2 = 0;
  }
  if (d.x1 >= d.x2)
    d = (bx_rect){0, 0, w, hh};
  for (int y = d.y1 < 0 ? 0 : d.y1; y < d.y2 && y < hh; y++) {
    const uint32_t *s = h->px + (size_t)y * w;
    uint32_t *t = h->ppx + (size_t)y * w;
    for (int x = d.x1 < 0 ? 0 : d.x1; x < d.x2 && x < w; x++)
      t[x] = s[x] >> 24 ? s[x] : 0x01000000u;
  }
  struct {
    LONG cx, cy;
  } size = {w, hh};
  POINT src = {0, 0};
  struct {
    BYTE op, flags, alpha, format;
  } blend = {0, 0, h->wm.opacity, 1};
  UpdateLayeredWindow(h->hwnd, NULL, NULL, &size, h->pdc, &src, 0, &blend, 2);
}

void __bx_host_configure(bx_window *w) {
  bx_host *h = w->host;
  if (!h || !h->hwnd || IsIconic(h->hwnd))
    return;
  DWORD style = (DWORD)GetWindowLongPtrW(h->hwnd, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(h->hwnd, GWL_EXSTYLE);
  RECT r;
  outer_rect(w, style, ex, &r);
  h->updating++;
  SetWindowPos(h->hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
  h->updating--;
}

void __bx_host_title(bx_window *w) {
  if (w->host)
    apply_title(w->host);
}

void __bx_host_hints(bx_window *w) {
  bx_host *h = w->host;
  if (!h)
    return;
  h->min_w = h->min_h = h->max_w = h->max_h = 0;
  h->user_pos = 0;
  bx_prop *p = __bx_prop_find(w, BX_ATOM_WM_NORMAL_HINTS);
  if (p && p->format == 32 && p->nbytes >= 9 * 4) {
    uint32_t v[18];
    memset(v, 0, sizeof v);
    memcpy(v, p->data, p->nbytes < sizeof v ? p->nbytes : sizeof v);
    uint32_t flags = v[0];
    if (flags & 5)   /* USPosition | PPosition */
      h->user_pos = 1;
    if (flags & 16) {   /* PMinSize */
      h->min_w = (int)v[5] > 0 ? (int)v[5] : 0;
      h->min_h = (int)v[6] > 0 ? (int)v[6] : 0;
    }
    if (flags & 32) {   /* PMaxSize */
      h->max_w = (int)v[7] > 0 ? (int)v[7] : 0;
      h->max_h = (int)v[8] > 0 ? (int)v[8] : 0;
    }
    bx_wm *m = &h->wm;
    m->inc_w = flags & 64 ? (int)v[9] : 0;   /* PResizeInc */
    m->inc_h = flags & 64 ? (int)v[10] : 0;
    /* the base size and the minimum size stand in for each other */
    m->base_w = flags & 256 ? (int)v[15] : h->min_w;
    m->base_h = flags & 256 ? (int)v[16] : h->min_h;
    if (!(flags & 16) && (flags & 256)) {
      h->min_w = m->base_w > 0 ? m->base_w : 0;
      h->min_h = m->base_h > 0 ? m->base_h : 0;
    }
    for (int i = 0; i < 4; i++)
      m->asp[i] = flags & 128 && (int)v[11 + i] < 32768 ? (int)v[11 + i] : 0;
    m->abase_w = flags & 256 ? m->base_w : 0;
    m->abase_h = flags & 256 ? m->base_h : 0;
    m->gravity = flags & 512 && v[17] <= 10 ? (uint8_t)v[17] : 1;
  }
}

/* an icon from one _NET_WM_ICON image (ARGB, non-premultiplied) */
static HICON make_icon(const uint32_t *argb, int w, int hh) {
  BITMAPINFO bi;
  memset(&bi, 0, sizeof bi);
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -hh;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void *bits = NULL;
  HBITMAP color = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
  if (!color)
    return NULL;
  memcpy(bits, argb, (size_t)w * hh * 4);
  size_t mstride = (size_t)((w + 15) / 16 * 2);
  unsigned char *mbits = calloc(mstride * hh, 1);   /* all 0: the alpha channel decides */
  HBITMAP mask = mbits ? CreateBitmap(w, hh, 1, 1, mbits) : NULL;
  free(mbits);
  HICON ic = NULL;
  if (mask) {
    ICONINFO ii = {TRUE, 0, 0, mask, color};
    ic = CreateIconIndirect(&ii);
    DeleteObject(mask);
  }
  DeleteObject(color);
  return ic;
}

static void use_icons(bx_host *h, HICON big, HICON small_) {
  if (h->icon_big)
    DestroyIcon(h->icon_big);
  if (h->icon_small)
    DestroyIcon(h->icon_small);
  h->icon_big = big;
  h->icon_small = small_;
  if (h->hwnd) {
    SendMessageW(h->hwnd, WM_SETICON, ICON_BIG, (LPARAM)h->icon_big);
    SendMessageW(h->hwnd, WM_SETICON, ICON_SMALL, (LPARAM)h->icon_small);
  }
}

void __bx_host_icon(bx_window *w) {
  bx_host *h = w->host;
  if (!h)
    return;
  uint32_t a = __bx_atom("_NET_WM_ICON", 12, 1);
  bx_prop *p = a ? __bx_prop_find(w, a) : NULL;
  if (!p || p->format != 32)
    return;
  size_t n = p->nbytes / 4;
  uint32_t *v = malloc(n * 4 + 4);
  if (!v)
    return;
  memcpy(v, p->data, n * 4);
  int want[2] = {GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CXSMICON)};
  HICON got[2] = {NULL, NULL};
  for (int k = 0; k < 2; k++) {
    if (want[k] <= 0)
      want[k] = k ? 16 : 32;
    size_t best = (size_t)-1;
    long bestd = 0;
    for (size_t i = 0; i + 2 <= n;) {
      uint32_t iw = v[i], ih = v[i + 1];
      if (!iw || !ih || iw > 1024 || ih > 1024 || (n - i - 2) < (size_t)iw * ih)
        break;
      long d = (long)iw - want[k];
      if (d < 0)
        d = -d * 4;   /* prefer scaling down */
      if (best == (size_t)-1 || d < bestd) {
        best = i;
        bestd = d;
      }
      i += 2 + (size_t)iw * ih;
    }
    if (best != (size_t)-1)
      got[k] = make_icon(v + best + 2, (int)v[best], (int)v[best + 1]);
  }
  free(v);
  use_icons(h, got[0], got[1]);
}

void __bx_host_set_icon(bx_window *w, const uint32_t *argb, int iw, int ih) {
  if (w->host)
    use_icons(w->host, make_icon(argb, iw, ih), make_icon(argb, iw, ih));
}

void __bx_host_raise(bx_window *w, int above) {
  bx_host *h = w->host;
  if (!h || !h->hwnd)
    return;
  h->updating++;
  SetWindowPos(h->hwnd, above ? (w->override_redirect ? HWND_TOPMOST : HWND_TOP) : HWND_BOTTOM, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  h->updating--;
}

void __bx_host_focus(bx_window *w) {
  bx_window *t = __bx_toplevel(w);
  if (!t || !t->host || !t->host->hwnd || t->override_redirect)
    return;
  if (GetFocus() != t->host->hwnd) {
    SetForegroundWindow(t->host->hwnd);
    SetFocus(t->host->hwnd);
  }
}

/* ---- cursors ---- */

static HCURSOR effective_cursor(bx_window *w) {
  bx_cursor *cu = NULL;
  if (__bx.pgrab_client && __bx.pgrab_cursor && __bx.pgrab_cursor->hc)
    cu = __bx.pgrab_cursor;
  for (; w && !cu; w = w->parent)
    if (w->cursor && w->cursor->hc)
      cu = w->cursor;
  __bx_cursor_shown(cu);
  return cu ? cu->hc : arrow_cursor;
}

uint32_t __bx_host_subpixel(void) {
  UINT type = 0, order = 0;
  if (!SystemParametersInfoW(0x200A /* SPI_GETFONTSMOOTHINGTYPE */, 0, &type, 0) || type != 2 /* ClearType */)
    return 0;
  if (!SystemParametersInfoW(0x2012 /* SPI_GETFONTSMOOTHINGORIENTATION */, 0, &order, 0))
    return 0;
  return order == 1 ? 1 : 2;   /* HorizontalRGB, HorizontalBGR */
}

void __bx_host_cursor(bx_window *w) {
  bx_window *t = __bx_toplevel(w);
  if (!t || !t->host)
    return;
  HCURSOR hc = effective_cursor(w);
  if (__bx_cursor_hidden())
    hc = NULL;
  t->host->cursor = hc;
  if (!t->host->hwnd)
    return;
  POINT pt;
  if (GetCapture() == t->host->hwnd || (GetCursorPos(&pt) && WindowFromPoint(pt) == t->host->hwnd))
    SetCursor(hc);
}

HCURSOR __bx_glyph_cursor(int glyph) {
  int id;
  switch (glyph) {
  case 152: id = 32513; break;                       /* xterm: IDC_IBEAM */
  case 150: id = 32514; break;                       /* watch: IDC_WAIT */
  case 58: case 60: id = 32649; break;               /* hand1, hand2: IDC_HAND */
  case 30: case 34: case 90: case 130: id = 32515; break;   /* cross, crosshair, plus, tcross */
  case 52: case 120: id = 32646; break;              /* fleur, sizing: IDC_SIZEALL */
  case 108: case 70: case 96: id = 32644; break;     /* sb_h_double_arrow, left/right_side */
  case 116: case 138: case 16: case 42: id = 32645; break;  /* sb_v_double_arrow, top/bottom_side, double_arrow */
  case 134: case 14: id = 32642; break;              /* top_left / bottom_right corner */
  case 136: case 12: id = 32643; break;              /* top_right / bottom_left corner */
  case 92: id = IDC_HELP_PX; break;                  /* question_arrow */
  case 0: case 88: id = IDC_NO_PX; break;            /* X_cursor, pirate */
  case 114: case 6: id = 32516; break;               /* sb_up_arrow, based_arrow_up */
  default: id = 32512; break;                        /* IDC_ARROW */
  }
  return LoadCursorW(NULL, MAKEINTRESOURCEW(id));
}

HCURSOR __bx_pixmap_cursor(bx_pixmap *src, bx_pixmap *mask, uint16_t fg[3], uint16_t bg[3], int hx, int hy) {
  int w = src->d.width, hh = src->d.height;
  if (w < 1 || hh < 1 || w > 256 || hh > 256)
    return NULL;
  BITMAPINFO bi;
  memset(&bi, 0, sizeof bi);
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -hh;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void *bits = NULL;
  HBITMAP color = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
  if (!color)
    return NULL;
  uint32_t f = 0xff000000u | (uint32_t)(fg[0] >> 8) << 16 | (uint32_t)(fg[1] >> 8) << 8 | (fg[2] >> 8);
  uint32_t b = 0xff000000u | (uint32_t)(bg[0] >> 8) << 16 | (uint32_t)(bg[1] >> 8) << 8 | (bg[2] >> 8);
  uint32_t *px = bits;
  size_t mstride = (size_t)((w + 15) / 16 * 2);
  unsigned char *mbits = malloc(mstride * hh);
  if (!mbits) {
    DeleteObject(color);
    return NULL;
  }
  memset(mbits, 0xff, mstride * hh);
  for (int y = 0; y < hh; y++)
    for (int x = 0; x < w; x++) {
      size_t i = (size_t)y * w + x;
      int on = !mask || (mask->px[i] & 1);
      if (on) {
        px[i] = (src->px[i] & 1) ? f : b;
        mbits[y * mstride + x / 8] &= (unsigned char)~(0x80 >> (x % 8));
      } else {
        px[i] = 0;
      }
    }
  HBITMAP m = CreateBitmap(w, hh, 1, 1, mbits);
  free(mbits);
  HCURSOR hc = NULL;
  if (m) {
    ICONINFO ii = {FALSE, (DWORD)hx, (DWORD)hy, m, color};
    hc = (HCURSOR)CreateIconIndirect(&ii);
    DeleteObject(m);
  }
  DeleteObject(color);
  return hc;
}

void __bx_host_capture(int on) {
  if (on) {
    bx_window *t = input_top;
    if (!t && __bx.pointer_win)
      t = __bx_toplevel(__bx.pointer_win);
    if (t && t->host && t->host->hwnd && GetCapture() != t->host->hwnd)
      SetCapture(t->host->hwnd);
  } else {
    HWND c = GetCapture();
    if (c && host_of(c))
      ReleaseCapture();
  }
}

void __bx_host_warp(int x, int y) { SetCursorPos(x + __bx.vx, y + __bx.vy); }

void __bx_host_bell(int percent) {
  if (percent > -100)
    MessageBeep(MB_OK_BEEP);
}

/* ---- the keyboard ---- */

#define KS_PER 6
static uint32_t keymap[256][KS_PER];
static int has_altgr;

/* evdev keycodes of the E0-prefixed scan codes */
static const struct {
  uint8_t sc, kc;
} ext_codes[] = {
    {0x1c, 104}, {0x1d, 105}, {0x35, 106}, {0x37, 107}, {0x38, 108}, {0x47, 110}, {0x48, 111},
    {0x49, 112}, {0x4b, 113}, {0x4d, 114}, {0x4f, 115}, {0x50, 116}, {0x51, 117}, {0x52, 118},
    {0x53, 119}, {0x5b, 133}, {0x5c, 134}, {0x5d, 135}, {0x45, 77},  {0x46, 127}, {0x20, 121},
    {0x2e, 122}, {0x30, 123}, {0x22, 172}, {0x19, 171}, {0x10, 173}, {0x24, 174},
};
/* the main-block scan codes above 0x58 that have evdev numbers */
static const struct {
  uint8_t sc, kc;
} hi_codes[] = {
    {0x73, 97},  {0x70, 101}, {0x79, 100}, {0x7b, 102}, {0x7d, 132}, {0x7e, 129}, {0x64, 191}, {0x65, 192},
    {0x66, 193}, {0x67, 194}, {0x68, 195}, {0x69, 196}, {0x6a, 197}, {0x6b, 198}, {0x6c, 199}, {0x6d, 200},
    {0x6e, 201}, {0x76, 202},
};

static void thread_init(void);
static int keycode_of(UINT vk, int sc, int ext) {
  if (vk == VK_PAUSE || vk == VK_CANCEL_)
    return 127;
  if (vk == VK_NUMLOCK)
    return 77;
  if (vk == VK_SNAPSHOT_)
    return 107;
  if (sc == 0) {
    UINT x = MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC_EX, kbd_layout);
    sc = (int)(x & 0xff);
    ext = (x & 0xff00) == 0xe000 || (x & 0xff00) == 0xe100;
  }
  if (ext) {
    for (size_t i = 0; i < sizeof ext_codes / sizeof ext_codes[0]; i++)
      if (ext_codes[i].sc == sc)
        return ext_codes[i].kc;
    return 0;
  }
  if (sc >= 1 && sc <= 0x58)
    return sc + 8;
  for (size_t i = 0; i < sizeof hi_codes / sizeof hi_codes[0]; i++)
    if (hi_codes[i].sc == sc)
      return hi_codes[i].kc;
  return 0;
}

/* the scan code of a keycode: 0 if none; *ext for E0 codes */
static int scan_of(int kc, int *ext) {
  *ext = 0;
  for (size_t i = 0; i < sizeof ext_codes / sizeof ext_codes[0]; i++)
    if (ext_codes[i].kc == kc) {
      *ext = 1;
      return ext_codes[i].sc;
    }
  for (size_t i = 0; i < sizeof hi_codes / sizeof hi_codes[0]; i++)
    if (hi_codes[i].kc == kc)
      return hi_codes[i].sc;
  if (kc >= 9 && kc <= 0x58 + 8)
    return kc - 8;
  return 0;
}

/* keysyms of the keys that don't type characters: keycode, col 0, col 1 */
static const uint32_t fixed_syms[][3] = {
    {9, 0xff1b, 0},        {22, 0xff08, 0},       {23, 0xff09, 0xfe20},  {36, 0xff0d, 0},       {37, 0xffe3, 0},
    {50, 0xffe1, 0},       {62, 0xffe2, 0},       {64, 0xffe9, 0xffe7},  {66, 0xffe5, 0},       {67, 0xffbe, 0},
    {68, 0xffbf, 0},       {69, 0xffc0, 0},       {70, 0xffc1, 0},       {71, 0xffc2, 0},       {72, 0xffc3, 0},
    {73, 0xffc4, 0},       {74, 0xffc5, 0},       {75, 0xffc6, 0},       {76, 0xffc7, 0},       {77, 0xff7f, 0},
    {78, 0xff14, 0},       {79, 0xff95, 0xffb7},  {80, 0xff97, 0xffb8},  {81, 0xff9a, 0xffb9},  {82, 0xffad, 0},
    {83, 0xff96, 0xffb4},  {84, 0xff9d, 0xffb5},  {85, 0xff98, 0xffb6},  {86, 0xffab, 0},       {87, 0xff9c, 0xffb1},
    {88, 0xff99, 0xffb2},  {89, 0xff9b, 0xffb3},  {90, 0xff9e, 0xffb0},  {91, 0xff9f, 0xffae},  {63, 0xffaa, 0},
    {95, 0xffc8, 0},       {96, 0xffc9, 0},       {104, 0xff8d, 0},      {105, 0xffe4, 0},      {106, 0xffaf, 0},
    {107, 0xff61, 0},      {108, 0xffea, 0},      {110, 0xff50, 0},      {111, 0xff52, 0},      {112, 0xff55, 0},
    {113, 0xff51, 0},      {114, 0xff53, 0},      {115, 0xff57, 0},      {116, 0xff54, 0},      {117, 0xff56, 0},
    {118, 0xff63, 0},      {119, 0xffff, 0},      {127, 0xff13, 0},      {133, 0xffeb, 0},      {134, 0xffec, 0},
    {135, 0xff67, 0},      {121, 0x1008ff12, 0},  {122, 0x1008ff11, 0},  {123, 0x1008ff13, 0},  {171, 0x1008ff17, 0},
    {172, 0x1008ff14, 0},  {173, 0x1008ff16, 0},  {174, 0x1008ff15, 0},  {100, 0xff23, 0},      {101, 0xff27, 0},
    {102, 0xff22, 0},      {129, 0xffac, 0},      {191, 0xffca, 0},      {192, 0xffcb, 0},      {193, 0xffcc, 0},
    {194, 0xffcd, 0},      {195, 0xffce, 0},      {196, 0xffcf, 0},      {197, 0xffd0, 0},      {198, 0xffd1, 0},
    {199, 0xffd2, 0},      {200, 0xffd3, 0},      {201, 0xffd4, 0},      {202, 0xffd5, 0},
};

static uint32_t dead_sym(uint32_t c) {
  switch (c) {
  case '`': return 0xfe50;
  case 0xb4: case '\'': return 0xfe51;
  case '^': return 0xfe52;
  case '~': return 0xfe53;
  case 0xaf: return 0xfe54;
  case 0x2d8: return 0xfe55;
  case 0x2d9: return 0xfe56;
  case 0xa8: case '"': return 0xfe57;
  case 0xb0: case 0x2da: return 0xfe58;
  case 0x2dd: return 0xfe59;
  case 0x2c7: return 0xfe5a;
  case 0xb8: case ',': return 0xfe5b;
  case 0x2db: return 0xfe5c;
  default: return 0;
  }
}

static uint32_t char_sym(uint32_t c) {
  if ((c >= 0x20 && c < 0x7f) || (c >= 0xa0 && c <= 0xff))
    return c;
  if (c < 0x20 || c == 0x7f || (c >= 0x80 && c < 0xa0))
    return 0;
  return 0x01000000u | c;
}

/* the keysym a key types in a modifier state; 0 if nothing */
static uint32_t typed_sym(UINT vk, int sc, const BYTE *ks) {
  WCHAR buf[8];
  int n = ToUnicodeEx(vk, (UINT)sc, ks, buf, 8, 4, kbd_layout);
  if (n < 0) {
    /* a dead key: flush the layout's dead-key state */
    static const BYTE none[256];
    WCHAR junk[8];
    for (int i = 0; i < 4 && ToUnicodeEx(0x20, 0x39, none, junk, 8, 4, kbd_layout) < 0; i++)
      ;
    uint32_t d = dead_sym(buf[0]);
    return d ? d : char_sym(buf[0]);
  }
  if (n == 1)
    return char_sym(buf[0]);
  if (n == 2 && buf[0] >= 0xd800 && buf[0] < 0xdc00)
    return char_sym(0x10000 + ((uint32_t)(buf[0] - 0xd800) << 10) + (buf[1] - 0xdc00));
  return 0;
}

static void build_keymap(void) {
  memset(keymap, 0, sizeof keymap);
  BYTE st[4][256];
  memset(st, 0, sizeof st);
  st[1][VK_SHIFT] = st[1][VK_LSHIFT] = 0x80;
  st[2][VK_CONTROL] = st[2][VK_LCONTROL] = st[2][VK_MENU] = st[2][VK_RMENU] = 0x80;
  memcpy(st[3], st[2], 256);
  st[3][VK_SHIFT] = st[3][VK_LSHIFT] = 0x80;
  has_altgr = 0;
  for (int kc = 8; kc < 256; kc++) {
    int ext, sc = scan_of(kc, &ext);
    uint32_t *k = keymap[kc];
    int fixed = 0;
    for (size_t i = 0; i < sizeof fixed_syms / sizeof fixed_syms[0]; i++)
      if (fixed_syms[i][0] == (uint32_t)kc) {
        k[0] = fixed_syms[i][1];
        k[1] = fixed_syms[i][2];
        fixed = 1;
      }
    if (!fixed && sc) {
      UINT vk = MapVirtualKeyExW((UINT)(ext ? 0xe000 | sc : sc), MAPVK_VSC_TO_VK_EX, kbd_layout);
      if (vk) {
        k[0] = typed_sym(vk, sc, st[0]);
        k[1] = typed_sym(vk, sc, st[1]);
        k[4] = typed_sym(vk, sc, st[2]);
        k[5] = typed_sym(vk, sc, st[3]);
        if (k[4] || k[5])
          has_altgr = 1;
        if (k[1] == k[0])
          k[1] = 0;
        if (k[5] == k[4])
          k[5] = 0;
      }
    }
    if (k[0] || k[1]) {
      k[2] = k[0];
      k[3] = k[1];
    }
  }
  if (has_altgr)
    keymap[108][0] = 0xfe03;   /* ISO_Level3_Shift */
}

static void ensure_keymap(void) {
  static int built;
  thread_init();
  if (!built) {
    build_keymap();
    built = 1;
  }
}

int __bx_keymap_get(int first, int count, int *per, uint32_t **syms) {
  ensure_keymap();
  if (first < 8 || count < 0 || first + count > 256)
    return -1;
  uint32_t *s = malloc((size_t)(count ? count : 1) * KS_PER * 4);
  if (!s)
    return -1;
  for (int i = 0; i < count; i++)
    memcpy(s + (size_t)i * KS_PER, keymap[first + i], KS_PER * 4);
  *per = KS_PER;
  *syms = s;
  return 0;
}

uint32_t __bx_keymap_keysym(int keycode, int col) {
  ensure_keymap();
  if (keycode < 8 || keycode > 255 || col < 0 || col >= KS_PER)
    return 0;
  return keymap[keycode][col];
}

void __bx_modmap_get(uint8_t map[8][4]) {
  ensure_keymap();
  memset(map, 0, 32);
  map[0][0] = 50;
  map[0][1] = 62;   /* Shift */
  map[1][0] = 66;   /* Lock */
  map[2][0] = 37;
  map[2][1] = 105;  /* Control */
  map[3][0] = 64;   /* Mod1: Alt */
  if (!has_altgr)
    map[3][1] = 108;
  map[4][0] = 77;   /* Mod2: Num_Lock */
  map[6][0] = 133;
  map[6][1] = 134;  /* Mod4: Super */
  if (has_altgr)
    map[7][0] = 108;   /* Mod5: ISO_Level3_Shift */
}

static void layout_changed(void) {
  HKL l = GetKeyboardLayout(0);
  if (l == kbd_layout)
    return;
  kbd_layout = l;
  int old_altgr = has_altgr;
  build_keymap();
  __bx_mapping_notify(1, 8, 248);   /* MappingKeyboard */
  if (old_altgr != has_altgr)
    __bx_mapping_notify(0, 0, 0);   /* MappingModifier */
}

/* AltGr arrives as a made-up left Control followed by the right Alt with the
 * same time stamp: the Control is dropped */
static int fake_altgr_ctrl(HWND hwnd, UINT msg, LPARAM lp) {
  if (lp & (1L << 24))
    return 0;
  MSG next;
  if (!PeekMessageW(&next, hwnd, WM_KEYFIRST, WM_KEYLAST, PM_NOREMOVE))
    return 0;
  int down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
  int ndown = next.message == WM_KEYDOWN || next.message == WM_SYSKEYDOWN;
  int nup = next.message == WM_KEYUP || next.message == WM_SYSKEYUP;
  return (down ? ndown : nup) && next.wParam == VK_MENU && (next.lParam & (1L << 24)) &&
         next.time == (DWORD)GetMessageTime();
}

/* ---- the window procedure ---- */

static void pointer_xy(LPARAM lp, int *x, int *y) {
  *x = (short)(lp & 0xffff);
  *y = (short)((lp >> 16) & 0xffff);
}

static void wheel(bx_host *h, HWND hwnd, int *acc, int delta, int up_btn, int down_btn, LPARAM lp) {
  POINT pt = {(short)(lp & 0xffff), (short)((lp >> 16) & 0xffff)};
  ScreenToClient(hwnd, &pt);
  *acc += delta;
  while (*acc >= 120 || *acc <= -120) {
    int b = *acc > 0 ? up_btn : down_btn;
    *acc += *acc > 0 ? -120 : 120;
    uint32_t t = __bx_time();
    __bx_input_button(h->w, pt.x, pt.y, b, 1, 0, t);
    __bx_input_button(h->w, pt.x, pt.y, b, 0, 0, t);
  }
}

static int nested;   /* serving clients from inside a window message */

static void serve_nested(void) {
  if (nested)
    return;
  nested = 1;
  __bx_serve();
  __bx_host_flush();
  __bx_flush_all();
  nested = 0;
}

LRESULT __bx_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTA *)lp)->lpCreateParams);
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
  bx_host *h = host_of(hwnd);
  if (!h || !h->w)
    return DefWindowProcW(hwnd, msg, wp, lp);
  bx_window *w = h->w;
  bx_window *saved_top = input_top;
  LRESULT res = 0;
  if (__bx_wm_msg(h, hwnd, msg, wp, lp, &res))
    return res;
  input_top = w;
  switch (msg) {
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    if (dc) {
      RECT r = ps.rcPaint;
      int x2 = r.right < h->pw ? r.right : h->pw, y2 = r.bottom < h->ph ? r.bottom : h->ph;
      if (h->memdc && x2 > r.left && y2 > r.top)
        BitBlt(dc, r.left, r.top, x2 - r.left, y2 - r.top, h->memdc, r.left, r.top, SRCCOPY);
      if (r.right > h->pw) {
        RECT f = {h->pw > r.left ? h->pw : r.left, r.top, r.right, r.bottom};
        FillRect(dc, &f, (HBRUSH)GetStockObject(BLACK_BRUSH));
      }
      if (r.bottom > h->ph) {
        RECT f = {r.left, h->ph > r.top ? h->ph : r.top, r.right, r.bottom};
        FillRect(dc, &f, (HBRUSH)GetStockObject(BLACK_BRUSH));
      }
      EndPaint(hwnd, &ps);
    }
    break;
  }
  case WM_ERASEBKGND:
    res = 1;
    break;
  case WM_WINDOWPOSCHANGED:
    if (!h->updating) {
      __bx_wm_sync(h);
      __bx_host_sync(h);
    }
    break;
  case WM_ENTERSIZEMOVE:
    h->in_sizemove = 1;
    SetTimer(hwnd, TIMER_SIZEMOVE, 10, NULL);
    break;
  case WM_EXITSIZEMOVE:
    h->in_sizemove = 0;
    KillTimer(hwnd, TIMER_SIZEMOVE);
    __bx_host_sync(h);
    break;
  case WM_TIMER:
    /* the modal move/size loop owns the thread: keep serving the clients */
    if (wp == TIMER_SIZEMOVE)
      serve_nested();
    break;
  case WM_GETMINMAXINFO: {
    MINMAXINFO *mm = (MINMAXINFO *)lp;
    DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (h->min_w || h->min_h) {
      RECT r = {0, 0, h->min_w ? h->min_w : 1, h->min_h ? h->min_h : 1};
      __bx_wm_adjust(h, &r, style, ex);
      if (h->min_w)
        mm->ptMinTrackSize.x = r.right - r.left;
      if (h->min_h)
        mm->ptMinTrackSize.y = r.bottom - r.top;
    }
    if (h->max_w || h->max_h) {
      RECT r = {0, 0, h->max_w ? h->max_w : 30000, h->max_h ? h->max_h : 30000};
      __bx_wm_adjust(h, &r, style, ex);
      if (h->max_w)
        mm->ptMaxTrackSize.x = mm->ptMaxSize.x = r.right - r.left;
      if (h->max_h)
        mm->ptMaxTrackSize.y = mm->ptMaxSize.y = r.bottom - r.top;
    }
    break;
  }
  case WM_CLOSE:
    __bx_wm_close(h);
    break;
  case WM_SETFOCUS:
    __bx_wm_focus(h, 1);
    break;
  case WM_KILLFOCUS:
    __bx_wm_focus(h, 0);
    break;
  case WM_SETCURSOR:
    if ((lp & 0xffff) == HTCLIENT) {
      SetCursor(h->cursor || __bx_cursor_hidden() ? h->cursor : arrow_cursor);
      res = TRUE;
    } else {
      res = DefWindowProcW(hwnd, msg, wp, lp);
    }
    break;
  case WM_MOUSEMOVE: {
    if (!h->tracking) {
      TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, hwnd, 0};
      if (TrackMouseEvent(&tme))
        h->tracking = 1;
    }
    int x, y;
    pointer_xy(lp, &x, &y);
    __bx_input_motion(w, x, y, 0, __bx_time());
    break;
  }
  case WM_MOUSELEAVE:
    h->tracking = 0;
    if (GetCapture() != hwnd)
      __bx_input_leave(w, __bx_time());
    break;
  case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
  case WM_MBUTTONDOWN: case WM_MBUTTONUP: case 0x0209:
  case WM_RBUTTONDOWN: case WM_RBUTTONUP: case 0x0206:
  case WM_XBUTTONDOWN: case WM_XBUTTONUP: case 0x020D: {
    int x, y, b, press;
    pointer_xy(lp, &x, &y);
    switch (msg) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: b = 1; press = 1; break;
    case WM_LBUTTONUP: b = 1; press = 0; break;
    case WM_MBUTTONDOWN: case 0x0209: b = 2; press = 1; break;
    case WM_MBUTTONUP: b = 2; press = 0; break;
    case WM_RBUTTONDOWN: case 0x0206: b = 3; press = 1; break;
    case WM_RBUTTONUP: b = 3; press = 0; break;
    default:
      b = ((wp >> 16) & 0xffff) == 2 ? 9 : 8;
      press = msg != WM_XBUTTONUP;
      res = TRUE;
      break;
    }
    __bx_input_button(w, x, y, b, press, 0, __bx_time());
    break;
  }
  case WM_MOUSEWHEEL:
    wheel(h, hwnd, &h->wheel, (short)((wp >> 16) & 0xffff), 4, 5, lp);
    break;
  case WM_MOUSEHWHEEL:
    wheel(h, hwnd, &h->hwheel, (short)((wp >> 16) & 0xffff), 7, 6, lp);
    break;
  case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: {
    int press = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    if (msg == WM_SYSKEYDOWN && wp == VK_F4_ && !w->override_redirect) {
      res = DefWindowProcW(hwnd, msg, wp, lp);   /* Alt+F4: WM_CLOSE, as a window manager would */
      break;
    }
    if (wp == VK_CONTROL && fake_altgr_ctrl(hwnd, msg, lp))
      break;
    int kc = keycode_of((UINT)wp, (int)((lp >> 16) & 0xff), (int)((lp >> 24) & 1));
    if (kc < 8 || kc > 255)
      break;
    uint32_t t = __bx_time();
    if (press && (lp & (1L << 30))) {   /* autorepeat: Release + Press with the same time */
      if (!__bx_xkb_repeats())
        break;
      __bx_key_repeat = 1;
      __bx_input_key(w, kc, 0, 0, t);
      __bx_key_repeat = 0;
    }
    __bx_input_key(w, kc, press, 0, t);
    break;
  }
  case WM_SYSCHAR: case WM_CHAR: case WM_DEADCHAR:
    break;
  case WM_SYSCOMMAND:
    if ((wp & 0xfff0) == SC_KEYMENU_)
      break;   /* Alt alone must not open the system menu */
    res = DefWindowProcW(hwnd, msg, wp, lp);
    break;
  case WM_INPUTLANGCHANGE:
    layout_changed();
    res = DefWindowProcW(hwnd, msg, wp, lp);
    break;
  case WM_DPICHANGED:
    /* X clients draw in pixels: the window keeps its size */
    __bx_desk_changed((int)(wp & 0xffff));
    break;
  case WM_DISPLAYCHANGE:
    __bx_randr_changed();
    res = DefWindowProcW(hwnd, msg, wp, lp);
    break;
  default:
    res = DefWindowProcW(hwnd, msg, wp, lp);
    break;
  }
  input_top = saved_top;
  return res;
}

int __bx_host_pump(void) {
  MSG m;
  int n = 0;
  thread_init();
  while (n < 256 && PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
    n++;
    if (m.message == WM_QUIT)
      continue;
    DispatchMessageW(&m);
  }
  __bx_clip_poll();
  return n;
}
