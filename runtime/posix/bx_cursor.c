/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_cursor.c - BX: colour (ARGB) and animated cursors for RENDER, and the
 * images of cursors for XFIXES.
 *
 * An animated cursor shows its frames from a thread timer while it is the
 * displayed cursor. */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

/* px: premultiplied ARGB. Windows wants straight alpha in cursors. */
static HCURSOR argb_cursor(const uint32_t *px, int w, int h, int hx, int hy) {
  BITMAPINFO bi;
  memset(&bi, 0, sizeof bi);
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void *bits = NULL;
  HBITMAP color = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
  if (!color)
    return NULL;
  size_t ms = (size_t)((w + 15) / 16 * 2);
  unsigned char *mb = calloc(ms, (size_t)h);
  uint32_t *out = bits;
  int any = 0;
  for (int y = 0; y < h && mb; y++)
    for (int x = 0; x < w; x++) {
      uint32_t v = px[(size_t)y * w + x], a = v >> 24, r = a << 24;
      if (a)
        any = 1;
      else
        mb[(size_t)y * ms + x / 8] |= (unsigned char)(0x80 >> (x % 8));
      for (int k = 0; k < 24 && a; k += 8) {
        uint32_t c = ((v >> k & 255) * 255 + a / 2) / a;
        r |= (c > 255 ? 255 : c) << k;
      }
      out[(size_t)y * w + x] = r;
    }
  /* with no alpha anywhere Windows takes the picture as opaque and uses the
   * mask alone, which here makes it wholly transparent, as wanted */
  (void)any;
  HBITMAP mask = mb ? CreateBitmap(w, h, 1, 1, mb) : NULL;
  free(mb);
  HCURSOR hc = NULL;
  if (mask) {
    ICONINFO ii = {FALSE, (DWORD)hx, (DWORD)hy, mask, color};
    hc = (HCURSOR)CreateIconIndirect(&ii);
    DeleteObject(mask);
  }
  DeleteObject(color);
  return hc;
}

static int add(bx_client *c, uint32_t cid, bx_cursor *cu) {
  cu->r.id = cid;
  cu->r.type = BX_RES_CURSOR;
  cu->r.owner = c;
  cu->refs = 1;
  cu->shape = -1;
  if (__bx_add(&cu->r) < 0) {
    __bx_cursor_unref(cu);
    return BX_BadAlloc;
  }
  return 0;
}

int __bx_cursor_new_argb(bx_client *c, uint32_t cid, uint32_t *px, int w, int h, int hx, int hy) {
  bx_cursor *cu = calloc(1, sizeof *cu);
  if (!cu) {
    free(px);
    return BX_BadAlloc;
  }
  cu->hc = argb_cursor(px, w, h, hx, hy);
  cu->owned = cu->hc != NULL;
  cu->argb = px;
  cu->w = w;
  cu->h = h;
  cu->hx = hx;
  cu->hy = hy;
  return add(c, cid, cu);
}

int __bx_cursor_new_anim(bx_client *c, uint32_t cid, bx_cursor **f, const uint32_t *ms, int n) {
  bx_cursor *cu = calloc(1, sizeof *cu);
  if (!cu)
    return BX_BadAlloc;
  cu->frames = calloc((size_t)n, sizeof *cu->frames);
  cu->delays = calloc((size_t)n, sizeof *cu->delays);
  if (!cu->frames || !cu->delays) {
    free(cu->frames);
    free(cu->delays);
    free(cu);
    return BX_BadAlloc;
  }
  for (int i = 0; i < n; i++) {
    cu->frames[i] = f[i];
    f[i]->refs++;
    cu->delays[i] = ms[i];
  }
  cu->nframes = n;
  cu->hc = f[0]->hc;   /* the frame shown now; the frames own their handles */
  return add(c, cid, cu);
}

/* ---- the displayed cursor ---- */

static bx_cursor *current, *shown;   /* shown: the same if it is animated */
static uint32_t last_serial = 1;     /* 1 is the default arrow */
static int frame;
static UINT_PTR timer;

static BOOL next_frame(HWND w, UINT msg, UINT_PTR id, DWORD time) {
  (void)w;
  (void)msg;
  (void)id;
  (void)time;
  if (timer)
    KillTimer(NULL, timer);
  timer = 0;
  if (!shown)
    return 0;
  frame = (frame + 1) % shown->nframes;
  shown->hc = shown->frames[frame]->hc;
  if (__bx.pointer_win)
    __bx_host_cursor(__bx.pointer_win);   /* calls __bx_cursor_shown, which goes on */
  return 0;
}

void __bx_cursor_shown(bx_cursor *cu) {
  if (cu != current) {
    current = cu;
    if (cu && !cu->serial)
      cu->serial = ++last_serial;
    __bx_xfixes_cursor(cu);
  }
  if (cu && !cu->nframes)
    cu = NULL;
  if (cu != shown) {
    if (timer)
      KillTimer(NULL, timer);
    timer = 0;
    shown = cu;
    frame = 0;
    if (cu)
      cu->hc = cu->frames[0]->hc;
  }
  if (shown && !timer && shown->nframes > 1) {
    uint32_t ms = shown->delays[frame];
    timer = SetTimer(NULL, 0, ms < 10 ? 10 : ms > 60000 ? 60000 : ms, next_frame);
  }
}

bx_cursor *__bx_cursor_current(void) { return current; }

/* drops what cu shows */
static void clear(bx_cursor *cu) {
  if (shown == cu) {
    if (timer)
      KillTimer(NULL, timer);
    timer = 0;
    shown = NULL;
  }
  free(cu->argb);
  cu->argb = NULL;
  int n = cu->nframes;
  cu->nframes = 0;
  for (int i = 0; i < n; i++)
    __bx_cursor_unref(cu->frames[i]);
  free(cu->frames);
  free(cu->delays);
  cu->frames = NULL;
  cu->delays = NULL;
}

/* called when the last reference to cu goes */
void __bx_cursor_release(bx_cursor *cu) {
  if (current == cu)
    current = NULL;
  clear(cu);
}

/* d becomes an animation with the frames of s, or with s as its only one */
void __bx_cursor_become(bx_cursor *d, bx_cursor *s) {
  int n = s->nframes ? s->nframes : 1;
  bx_cursor **f = calloc((size_t)n, sizeof *f);
  uint32_t *ms = calloc((size_t)n, sizeof *ms);
  if (!f || !ms) {
    free(f);
    free(ms);
    return;
  }
  for (int i = 0; i < n; i++) {
    f[i] = s->nframes ? s->frames[i] : s;
    ms[i] = s->nframes ? s->delays[i] : 0;
    if (f[i] == d) {   /* d is a frame of s: it cannot contain itself */
      free(f);
      free(ms);
      return;
    }
  }
  for (int i = 0; i < n; i++)
    f[i]->refs++;
  HCURSOR old = d->owned ? d->hc : NULL;
  clear(d);
  d->owned = 0;
  d->frames = f;
  d->delays = ms;
  d->nframes = n;
  d->hc = f[0]->hc;
  d->serial = 0;
  if (current == d)
    current = NULL;   /* so that the change is noticed */
  if (old)
    DestroyCursor(old);
}

/* the image of a Windows cursor, read back from its bitmaps */
static uint32_t *system_image(HCURSOR hc, int *w, int *h, int *hx, int *hy) {
  ICONINFO ii;
  memset(&ii, 0, sizeof ii);
  if (!hc || !GetIconInfo((HICON)hc, &ii))
    return NULL;
  BITMAPINFO bi;
  uint32_t *px = NULL, *m = NULL;
  HDC dc = CreateCompatibleDC(NULL);
  memset(&bi, 0, sizeof bi);
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  if (dc && ii.hbmMask && GetDIBits(dc, ii.hbmMask, 0, 0, NULL, &bi, DIB_RGB_COLORS)) {
    int mw = (int)bi.bmiHeader.biWidth, mh = (int)bi.bmiHeader.biHeight;
    if (mh < 0)
      mh = -mh;
    int ih = ii.hbmColor ? mh : mh / 2;   /* without colours: the and mask over the xor mask */
    size_t n = (size_t)mw * (size_t)mh;
    m = malloc(n * 4 + 4);
    px = calloc(n + 1, 4);
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = mw;
    bi.bmiHeader.biHeight = -mh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    if (m && px && GetDIBits(dc, ii.hbmMask, 0, (UINT)mh, m, &bi, DIB_RGB_COLORS) &&
        (!ii.hbmColor || GetDIBits(dc, ii.hbmColor, 0, (UINT)mh, px, &bi, DIB_RGB_COLORS))) {
      size_t k = (size_t)mw * (size_t)ih;
      int alpha = 0;
      for (size_t i = 0; i < k && ii.hbmColor; i++)
        alpha |= px[i] >> 24 != 0;
      for (size_t i = 0; i < k; i++) {
        int and = (m[i] & 0xffffff) != 0;
        if (!ii.hbmColor) {   /* and/xor: black, white, clear; inverting pixels become black */
          int xor = (m[k + i] & 0xffffff) != 0;
          px[i] = and ? (xor ? 0xff000000u : 0) : xor ? 0xffffffffu : 0xff000000u;
        } else if (!alpha) {
          px[i] = and ? 0 : px[i] | 0xff000000u;
        } else {
          uint32_t v = px[i], a = v >> 24, r = a << 24;
          for (int c = 0; c < 24; c += 8)
            r |= ((v >> c & 255) * a + 127) / 255 << c;
          px[i] = r;
        }
      }
      *w = mw;
      *h = ih;
      *hx = (int)ii.xHotspot;
      *hy = (int)ii.yHotspot;
    } else {
      free(px);
      px = NULL;
    }
  }
  free(m);
  if (dc)
    DeleteDC(dc);
  if (ii.hbmMask)
    DeleteObject(ii.hbmMask);
  if (ii.hbmColor)
    DeleteObject(ii.hbmColor);
  return px;
}

uint32_t *__bx_cursor_image(bx_cursor *cu, int *w, int *h, int *hx, int *hy) {
  if (cu && cu->nframes)
    cu = cu->frames[cu == shown ? frame : 0];
  if (!cu || !cu->argb)
    return system_image(cu ? cu->hc : LoadCursorW(NULL, MAKEINTRESOURCEW(32512)), w, h, hx, hy);
  size_t n = (size_t)cu->w * (size_t)cu->h * 4;
  uint32_t *px = malloc(n + 4);
  if (px)
    memcpy(px, cu->argb, n);
  *w = cu->w;
  *h = cu->h;
  *hx = cu->hx;
  *hy = cu->hy;
  return px;
}
