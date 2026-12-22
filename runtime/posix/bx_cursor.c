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

/* ---- animation ---- */

static bx_cursor *shown;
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

/* called when the last reference to cu goes */
void __bx_cursor_release(bx_cursor *cu) {
  if (shown == cu)
    __bx_cursor_shown(NULL);
  free(cu->argb);
  for (int i = 0; i < cu->nframes; i++)
    __bx_cursor_unref(cu->frames[i]);
  free(cu->frames);
  free(cu->delays);
}
