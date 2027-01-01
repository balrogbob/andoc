/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_randr.c - BX: RANDR 1.3 and XINERAMA 1.1, both read-only.
 *
 * Every monitor of the desktop is one CRTC with one output and one mode (the
 * current one). Windows owns the configuration: the requests that change it
 * fail. When it changes, clients that asked get the events. */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

#define RR_EVENT 71          /* ScreenChangeNotify, Notify */
#define RR_ERROR 137         /* BadOutput, BadCrtc, BadMode */

#define CRTC_ID 0x200u
#define OUTPUT_ID 0x240u
#define MODE_ID 0x280u
#define MAXMON 32

typedef struct monitor {
  int x, y, w, h;            /* root coordinates */
  int mmw, mmh, hz, primary;
  char name[16], mode[16];
} monitor;

static monitor mon[MAXMON];
static int nmon;
static uint32_t config_time;

typedef struct listener {
  struct listener *next;
  bx_client *c;
  uint32_t window, mask;
} listener;
static listener *listeners;

/* ---- the monitors ---- */

typedef struct scan {
  monitor m[MAXMON];
  int n;
} scan;

static BOOL one_monitor(HMONITOR hm, HDC dc, RECT *r, LPARAM lp) {
  (void)dc;
  (void)r;
  scan *s = (scan *)lp;
  MONITORINFOEXW mi;
  memset(&mi, 0, sizeof mi);
  mi.cbSize = sizeof mi;
  if (s->n == MAXMON || !GetMonitorInfoW(hm, &mi))
    return TRUE;
  monitor *m = &s->m[s->n++];
  memset(m, 0, sizeof *m);
  m->x = mi.rcMonitor.left - __bx.vx;
  m->y = mi.rcMonitor.top - __bx.vy;
  m->w = mi.rcMonitor.right - mi.rcMonitor.left;
  m->h = mi.rcMonitor.bottom - mi.rcMonitor.top;
  m->primary = mi.dwFlags & 1;
  /* \\.\DISPLAY1 -> DISPLAY1 */
  int k = 0;
  for (const WCHAR *p = mi.szDevice; *p && k < 15; p++)
    if (*p > ' ' && *p < 127 && *p != '\\' && *p != '.')
      m->name[k++] = (char)*p;
  HDC d = CreateDCW(mi.szDevice, mi.szDevice, NULL, NULL);
  if (d) {
    m->mmw = GetDeviceCaps(d, 4 /* HORZSIZE */);
    m->mmh = GetDeviceCaps(d, 6 /* VERTSIZE */);
    m->hz = GetDeviceCaps(d, 116 /* VREFRESH */);
    DeleteDC(d);
  }
  if (m->mmw <= 0 || m->mmh <= 0) {
    m->mmw = __bx.sw > 0 ? m->w * __bx.mmw / __bx.sw : m->w * 254 / 960;
    m->mmh = __bx.sh > 0 ? m->h * __bx.mmh / __bx.sh : m->h * 254 / 960;
  }
  if (m->hz <= 1)            /* 0 and 1: the hardware's default */
    m->hz = 60;
  return TRUE;
}

/* reads the monitors; 1 if they are not as before */
static int rescan(void) {
  scan *s = calloc(1, sizeof *s);
  if (!s)
    return 0;
  EnumDisplayMonitors(NULL, NULL, one_monitor, (LPARAM)s);
  if (!s->n) {
    s->n = 1;
    s->m[0] = (monitor){0, 0, __bx.sw, __bx.sh, __bx.mmw, __bx.mmh, 60, 1, "DISPLAY1", ""};
  }
  for (int i = 0; i < s->n; i++) {
    /* WxH */
    char *q = s->m[i].mode, t[8];
    int v[2] = {s->m[i].w, s->m[i].h};
    for (int k = 0; k < 2; k++) {
      int j = 0;
      do
        t[j++] = (char)('0' + v[k] % 10);
      while ((v[k] /= 10) && j < 6);
      while (j)
        *q++ = t[--j];
      if (!k)
        *q++ = 'x';
    }
    *q = 0;
  }
  int changed = s->n != nmon || memcmp(mon, s->m, sizeof(monitor) * (size_t)nmon);
  if (changed) {
    memcpy(mon, s->m, sizeof mon);
    nmon = s->n;
    config_time = __bx_time();
  }
  free(s);
  return changed;
}

/* monitors with the same size and rate share a mode: the first one's */
static int mode_of(int i) {
  for (int k = 0; k < i; k++)
    if (mon[k].w == mon[i].w && mon[k].h == mon[i].h && mon[k].hz == mon[i].hz)
      return k;
  return i;
}

static int primary(void) {
  for (int i = 0; i < nmon; i++)
    if (mon[i].primary)
      return i;
  return -1;
}

/* ---- events ---- */

static void put16le(unsigned char *p, int v) {
  p[0] = (unsigned char)v;
  p[1] = (unsigned char)(v >> 8);
}

static int rate(void) { return nmon ? mon[primary() < 0 ? 0 : primary()].hz : 60; }

void __bx_randr_changed(void) {
  int w, h, mmw, mmh, vx, vy;
  __bx_host_screen(&w, &h, &mmw, &mmh, &vx, &vy);
  int resized = w != __bx.sw || h != __bx.sh;
  __bx.sw = w;
  __bx.sh = h;
  __bx.mmw = mmw;
  __bx.mmh = mmh;
  __bx.vx = vx;
  __bx.vy = vy;
  if (!rescan() && !resized)
    return;
  uint32_t t = __bx_time();
  unsigned char ev[32];
  if (resized) {
    __bx.root->d.width = w;
    __bx.root->d.height = h;
    memset(ev, 0, sizeof ev);
    ev[0] = BX_ConfigureNotify;
    bx_put32le(ev + 4, __bx.root->d.r.id);
    bx_put32le(ev + 8, __bx.root->d.r.id);
    put16le(ev + 20, w);
    put16le(ev + 22, h);
    __bx_deliver(__bx.root, BX_StructureNotifyMask, ev, NULL);
  }
  for (listener *l = listeners; l; l = l->next) {
    if (l->mask & 1) {       /* ScreenChangeNotify */
      memset(ev, 0, sizeof ev);
      ev[0] = RR_EVENT;
      ev[1] = 1;
      bx_put32le(ev + 4, t);
      bx_put32le(ev + 8, config_time);
      bx_put32le(ev + 12, __bx.root->d.r.id);
      bx_put32le(ev + 16, l->window);
      put16le(ev + 24, w);
      put16le(ev + 26, h);
      put16le(ev + 28, mmw);
      put16le(ev + 30, mmh);
      __bx_event(l->c, ev);
    }
    for (int i = 0; i < nmon; i++) {
      if (l->mask & 2) {     /* CrtcChange */
        memset(ev, 0, sizeof ev);
        ev[0] = RR_EVENT + 1;
        bx_put32le(ev + 4, t);
        bx_put32le(ev + 8, l->window);
        bx_put32le(ev + 12, CRTC_ID + (uint32_t)i);
        bx_put32le(ev + 16, MODE_ID + (uint32_t)mode_of(i));
        put16le(ev + 20, 1);
        put16le(ev + 24, mon[i].x);
        put16le(ev + 26, mon[i].y);
        put16le(ev + 28, mon[i].w);
        put16le(ev + 30, mon[i].h);
        __bx_event(l->c, ev);
      }
      if (l->mask & 4) {     /* OutputChange */
        memset(ev, 0, sizeof ev);
        ev[0] = RR_EVENT + 1;
        ev[1] = 1;
        bx_put32le(ev + 4, t);
        bx_put32le(ev + 8, config_time);
        bx_put32le(ev + 12, l->window);
        bx_put32le(ev + 16, OUTPUT_ID + (uint32_t)i);
        bx_put32le(ev + 20, CRTC_ID + (uint32_t)i);
        bx_put32le(ev + 24, MODE_ID + (uint32_t)mode_of(i));
        put16le(ev + 28, 1);
        __bx_event(l->c, ev);
      }
    }
  }
}

static int select_input(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  uint32_t wid = R32(r, 4), mask = R16(r, 8);
  if (!__bx_window_get(r, wid)) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (mask & ~0xffu) {
    *bad = mask;
    return BX_BadValue;
  }
  listener **p = &listeners;
  while (*p && ((*p)->c != r->c || (*p)->window != wid))
    p = &(*p)->next;
  if (!mask) {
    listener *l = *p;
    if (l) {
      *p = l->next;
      free(l);
    }
    return 0;
  }
  if (!*p) {
    *p = calloc(1, sizeof **p);
    if (!*p)
      return BX_BadAlloc;
    (*p)->c = r->c;
    (*p)->window = wid;
  }
  (*p)->mask = mask;
  return 0;
}

static void client_gone(bx_client *c) {
  for (listener **p = &listeners; *p;)
    if ((*p)->c == c) {
      listener *l = *p;
      *p = l->next;
      free(l);
    } else {
      p = &(*p)->next;
    }
}

static void window_gone(bx_window *w) {
  for (listener **p = &listeners; *p;)
    if ((*p)->window == w->d.r.id) {
      listener *l = *p;
      *p = l->next;
      free(l);
    } else {
      p = &(*p)->next;
    }
}

/* ---- replies ---- */

static int screen_info(bx_req *r) {
  bx_client *c = r->c;
  unsigned char *p = __bx_reply(c, 8 + 4);   /* one size with one rate */
  if (!p)
    return 0;
  p[1] = 1;                  /* rotations: only 0 */
  bx_wr32(c, p + 8, __bx.root->d.r.id);
  bx_wr32(c, p + 12, config_time);
  bx_wr32(c, p + 16, config_time);
  bx_wr16(c, p + 20, 1);
  bx_wr16(c, p + 24, 1);
  bx_wr16(c, p + 26, (uint32_t)rate());
  bx_wr16(c, p + 28, 2);
  bx_wr16(c, p + 32, (uint32_t)__bx.sw);
  bx_wr16(c, p + 34, (uint32_t)__bx.sh);
  bx_wr16(c, p + 36, (uint32_t)__bx.mmw);
  bx_wr16(c, p + 38, (uint32_t)__bx.mmh);
  bx_wr16(c, p + 40, 1);
  bx_wr16(c, p + 42, (uint32_t)rate());
  return 0;
}

static int screen_resources(bx_req *r) {
  bx_client *c = r->c;
  int modes = 0;
  size_t names = 0;
  for (int i = 0; i < nmon; i++)
    if (mode_of(i) == i) {
      modes++;
      names += strlen(mon[i].mode);
    }
  unsigned char *p = __bx_reply(c, 8 * (size_t)nmon + 32 * (size_t)modes + ((names + 3) & ~(size_t)3));
  if (!p)
    return 0;
  bx_wr32(c, p + 8, config_time);
  bx_wr32(c, p + 12, config_time);
  bx_wr16(c, p + 16, (uint32_t)nmon);
  bx_wr16(c, p + 18, (uint32_t)nmon);
  bx_wr16(c, p + 20, (uint32_t)modes);
  bx_wr16(c, p + 22, (uint32_t)names);
  unsigned char *q = p + 32;
  for (int i = 0; i < nmon; i++) {
    bx_wr32(c, q + 4 * i, CRTC_ID + (uint32_t)i);
    bx_wr32(c, q + 4 * (nmon + i), OUTPUT_ID + (uint32_t)i);
  }
  q += 8 * nmon;
  unsigned char *nm = q + 32 * modes;
  for (int i = 0; i < nmon; i++) {
    if (mode_of(i) != i)
      continue;
    const monitor *m = &mon[i];
    size_t n = strlen(m->mode);
    bx_wr32(c, q, MODE_ID + (uint32_t)i);
    bx_wr16(c, q + 4, (uint32_t)m->w);
    bx_wr16(c, q + 6, (uint32_t)m->h);
    bx_wr32(c, q + 8, (uint32_t)m->w * (uint32_t)m->h * (uint32_t)m->hz);   /* no blanking is known */
    bx_wr16(c, q + 12, (uint32_t)m->w);
    bx_wr16(c, q + 14, (uint32_t)m->w);
    bx_wr16(c, q + 16, (uint32_t)m->w);
    bx_wr16(c, q + 20, (uint32_t)m->h);
    bx_wr16(c, q + 22, (uint32_t)m->h);
    bx_wr16(c, q + 24, (uint32_t)m->h);
    bx_wr16(c, q + 26, (uint32_t)n);
    memcpy(nm, m->mode, n);
    nm += n;
    q += 32;
  }
  return 0;
}

static int output_info(bx_req *r, int i) {
  bx_client *c = r->c;
  const monitor *m = &mon[i];
  size_t n = strlen(m->name);
  unsigned char *p = __bx_reply(c, 4 + 8 + ((n + 3) & ~(size_t)3));
  if (!p)
    return 0;
  bx_wr32(c, p + 8, config_time);
  bx_wr32(c, p + 12, CRTC_ID + (uint32_t)i);
  bx_wr32(c, p + 16, (uint32_t)m->mmw);
  bx_wr32(c, p + 20, (uint32_t)m->mmh);
  p[24] = 0;                 /* Connected */
  p[25] = (unsigned char)__bx_host_subpixel();
  bx_wr16(c, p + 26, 1);
  bx_wr16(c, p + 28, 1);
  bx_wr16(c, p + 30, 1);
  bx_wr16(c, p + 34, (uint32_t)n);
  bx_wr32(c, p + 36, CRTC_ID + (uint32_t)i);
  bx_wr32(c, p + 40, MODE_ID + (uint32_t)mode_of(i));
  memcpy(p + 44, m->name, n);
  return 0;
}

static int crtc_info(bx_req *r, int i) {
  bx_client *c = r->c;
  const monitor *m = &mon[i];
  unsigned char *p = __bx_reply(c, 8);
  if (!p)
    return 0;
  bx_wr32(c, p + 8, config_time);
  bx_wr16(c, p + 12, (uint32_t)m->x);
  bx_wr16(c, p + 14, (uint32_t)m->y);
  bx_wr16(c, p + 16, (uint32_t)m->w);
  bx_wr16(c, p + 18, (uint32_t)m->h);
  bx_wr32(c, p + 20, MODE_ID + (uint32_t)mode_of(i));
  bx_wr16(c, p + 24, 1);
  bx_wr16(c, p + 26, 1);
  bx_wr16(c, p + 28, 1);
  bx_wr16(c, p + 30, 1);
  bx_wr32(c, p + 32, OUTPUT_ID + (uint32_t)i);
  bx_wr32(c, p + 36, OUTPUT_ID + (uint32_t)i);
  return 0;
}

static int dispatch(bx_req *r, uint32_t *bad) {
  static int scanned;
  if (!scanned) {
    rescan();
    scanned = 1;
  }
  bx_client *c = r->c;
  /* request sizes; 0: variable */
  static const uint8_t len[32] = {12, 0, 24, 0, 12, 8, 8, 20, 8, 12, 8, 12, 0, 0, 12, 28,
                                  0,  8, 12, 12, 12, 0, 8, 8, 0, 8, 0, 8, 8, 36, 12, 8};
  if (r->data >= 32 || r->data == 1 || r->data == 3)
    return BX_BadRequest;
  if (len[r->data] ? r->len != len[r->data] : r->len < 8)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  int i = 0;
  switch (r->data) {
  case 5: case 6: case 7: case 8: case 25: case 30: case 31:   /* a window: any of the screen */
    if (!__bx_window_get(r, id)) {
      *bad = id;
      return BX_BadWindow;
    }
    break;
  case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 18: case 19:
    i = (int)(id - OUTPUT_ID);
    if (id < OUTPUT_ID || i >= nmon) {
      *bad = id;
      return RR_ERROR;
    }
    break;
  case 20: case 21: case 22: case 23: case 24: case 26: case 27: case 28: case 29:
    i = (int)(id - CRTC_ID);
    if (id < CRTC_ID || i >= nmon) {
      *bad = id;
      return RR_ERROR + 1;
    }
    break;
  }
  unsigned char *p;
  switch (r->data) {
  case 0:
    p = __bx_reply(c, 0);
    if (p) {
      bx_wr32(c, p + 8, 1);
      bx_wr32(c, p + 12, 3);
    }
    return 0;
  case 2:                    /* SetScreenConfig: Failed */
  case 21:                   /* SetCrtcConfig: Failed */
    p = __bx_reply(c, 0);
    if (p) {
      p[1] = 3;
      bx_wr32(c, p + 8, config_time);
      if (r->data == 2) {
        bx_wr32(c, p + 12, config_time);
        bx_wr32(c, p + 16, __bx.root->d.r.id);
      }
    }
    return 0;
  case 4: return select_input(r, bad);
  case 5: return screen_info(r);
  case 6:
    p = __bx_reply(c, 0);
    for (int k = 0; p && k < 2; k++) {
      bx_wr16(c, p + 8 + 4 * k, (uint32_t)__bx.sw);
      bx_wr16(c, p + 10 + 4 * k, (uint32_t)__bx.sh);
    }
    return 0;
  case 8:
  case 25: return screen_resources(r);
  case 9: return output_info(r, i);
  case 10:                   /* ListOutputProperties: none */
    __bx_reply(c, 0);
    return 0;
  case 11:
    *bad = R32(r, 8);
    return BX_BadName;
  case 15:                   /* GetOutputProperty: type None */
    if (!__bx_atom_valid(R32(r, 8))) {
      *bad = R32(r, 8);
      return BX_BadAtom;
    }
    __bx_reply(c, 0);
    return 0;
  case 20: return crtc_info(r, i);
  case 22:                   /* gamma: no ramp */
  case 23:
    __bx_reply(c, 0);
    return 0;
  case 27:                   /* the identity, pending and current */
    p = __bx_reply(c, 64);
    for (int k = 0; p && k < 9; k += 4) {
      bx_wr32(c, p + 8 + 4 * k, 65536);
      bx_wr32(c, p + 48 + 4 * k, 65536);
    }
    return 0;
  case 28:
    p = __bx_reply(c, 4);
    if (p)
      bx_wr32(c, p + 8, config_time);
    return 0;
  case 31:
    p = __bx_reply(c, 0);
    if (p)
      bx_wr32(c, p + 8, primary() < 0 ? 0 : OUTPUT_ID + (uint32_t)primary());
    return 0;
  }
  return BX_BadAccess;       /* everything that would change the configuration */
}

/* ---- XINERAMA ---- */

static int xinerama(bx_req *r, uint32_t *bad) {
  static const uint8_t len[6] = {8, 8, 8, 12, 4, 4};
  bx_client *c = r->c;
  if (r->data > 5)
    return BX_BadRequest;
  if (r->len != len[r->data])
    return BX_BadLength;
  if (!nmon)
    rescan();
  uint32_t wid = 0;
  if (r->data >= 1 && r->data <= 3) {
    wid = R32(r, 4);
    if (!__bx_window_get(r, wid)) {
      *bad = wid;
      return BX_BadWindow;
    }
  }
  uint32_t k = r->data == 3 ? R32(r, 8) : 0;
  if (r->data == 3 && k >= (uint32_t)nmon)
    return BX_BadMatch;
  unsigned char *p = __bx_reply(c, r->data == 5 ? 8 * (size_t)nmon : 0);
  if (!p)
    return 0;
  switch (r->data) {
  case 0:
    bx_wr16(c, p + 8, 1);
    bx_wr16(c, p + 10, 1);
    break;
  case 1:
    p[1] = 1;
    bx_wr32(c, p + 8, wid);
    break;
  case 2:
    p[1] = (unsigned char)nmon;
    bx_wr32(c, p + 8, wid);
    break;
  case 3:
    bx_wr32(c, p + 8, (uint32_t)mon[k].w);
    bx_wr32(c, p + 12, (uint32_t)mon[k].h);
    bx_wr32(c, p + 16, wid);
    bx_wr32(c, p + 20, k);
    break;
  case 4: bx_wr32(c, p + 8, 1); break;
  case 5: {
    /* the primary monitor first, as clients expect */
    int at = 0, pr = primary();
    bx_wr32(c, p + 8, (uint32_t)nmon);
    for (int i = -1; i < nmon; i++) {
      if (i == pr || (i < 0 && pr < 0))
        continue;
      const monitor *m = &mon[i < 0 ? pr : i];
      unsigned char *q = p + 32 + 8 * at++;
      bx_wr16(c, q, (uint32_t)m->x);
      bx_wr16(c, q + 2, (uint32_t)m->y);
      bx_wr16(c, q + 4, (uint32_t)m->w);
      bx_wr16(c, q + 6, (uint32_t)m->h);
    }
    break;
  }
  }
  return 0;
}

/* ScreenChangeNotify; Notify is CrtcChange or OutputChange by its second byte */
static const char *layout_of(const unsigned char *ev) {
  return ev[0] == RR_EVENT ? "4444222222" : ev[1] == 0 ? "4444222222" : "444444211";
}

const bx_ext __bx_ext_randr = {.name = "RANDR", .major = 137, .first_event = RR_EVENT, .nevents = 2,
                               .first_error = RR_ERROR, .dispatch = dispatch, .client_gone = client_gone,
                               .window_gone = window_gone, .layout_of = layout_of};
const bx_ext __bx_ext_xinerama = {.name = "XINERAMA", .major = 138, .dispatch = xinerama};
