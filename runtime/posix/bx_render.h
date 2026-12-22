/* bx_render.h - internal to BX: what the RENDER extension's files share
 * (bx_render.c requests, bx_pix.c the pixel engine; bx_xfixes.c needs the
 * pictures too).
 *
 * All compositing is done on 32-bit premultiplied ARGB pixels, 8 bits per
 * channel, a run of a scanline at a time: fetch source and mask, combine
 * with the destination, store. Drawables hold one uint32_t per pixel in
 * their own format (an a8 pixmap holds 0..255 in each). */
#ifndef _ANDOC_BX_RENDER_H
#define _ANDOC_BX_RENDER_H

#include "bx_internal.h"

/* picture formats; the ids clients see are BX_FMT_ID + the enum value */
enum { BX_ARGB32, BX_XRGB24, BX_XRGB32, BX_A8, BX_A4, BX_A1, BX_NFORMATS };
#define BX_FMT_ID 0x40u

typedef struct bx_format {
  uint8_t depth;
  uint8_t alpha, rgb;        /* has an alpha channel / colour channels */
} bx_format;
extern const bx_format __bx_formats[BX_NFORMATS];

enum { BX_PIC_DRAWABLE, BX_PIC_SOLID, BX_PIC_LINEAR, BX_PIC_RADIAL, BX_PIC_CONICAL };
enum { BX_REPEAT_NONE, BX_REPEAT_NORMAL, BX_REPEAT_PAD, BX_REPEAT_REFLECT };
enum { BX_FILTER_NEAREST, BX_FILTER_BILINEAR, BX_FILTER_CONVOLUTION };

typedef struct bx_stop {
  double x;
  float c[4];                /* a r g b, not premultiplied, 0..1 */
} bx_stop;

typedef struct bx_picture {
  bx_xres x;
  int refs;
  int kind, fmt;
  struct bx_picture *next_on_window;
  bx_drawable *d;            /* BX_PIC_DRAWABLE; a pixmap is referenced, a window destroys its pictures */
  bx_gc clip;                /* only the clip and subwindow fields are used */
  uint8_t repeat, filter, component_alpha, poly_edge, poly_mode;
  uint8_t graphics_exposures;
  uint32_t dither;
  int has_transform;
  int32_t t[9];              /* 16.16, row major */
  int cw, ch;                /* convolution kernel */
  int32_t *kernel;
  uint32_t solid;
  double g[6];               /* linear: x1 y1 x2 y2; radial: x1 y1 r1 x2 y2 r2; conical: x y angle(degrees) */
  int nstops;
  bx_stop *stops;            /* [-1] and [nstops] are sentinels set per repeat mode */
} bx_picture;

/* an 8-bit coverage mask covering [x, x+w) x [y, y+h) of the destination */
typedef struct bx_mask {
  int x, y, w, h;
  uint8_t *a;
  uint32_t *ca;              /* instead of a: component alpha */
} bx_mask;

/* ---- bx_pix.c ---- */
typedef struct bx_line {
  int32_t x1, y1, x2, y2;    /* 16.16 */
} bx_line;
/* adds the trapezoid between two lines to an 8-bit mask, sampled on the grid
 * of a `bits`-bit mask (8: 17x15 samples a pixel, 4: 5x3, 1: 1) */
void __bx_mask_trap(bx_mask *m, int bits, int32_t top, int32_t bottom, const bx_line *l, const bx_line *r);
int32_t __bx_line_x(const bx_line *l, int32_t y);
int __bx_op_ok(int op);
/* nonzero if a transparent source leaves the destination as it is */
int __bx_op_zero_src_noop(int op);
/* dst (op)= src IN mask over rect (destination coordinates), clipped by t.
 * The source pixel for (x, y) is (x + sx, y + sy), the mask picture's
 * (x + mx, y + my); mask and m are alternatives (both NULL: no mask). */
void __bx_composite(int op, bx_picture *src, int sx, int sy, bx_picture *mask, int mx, int my, const bx_mask *m,
                    bx_target *t, int dstfmt, const bx_rect *rect);
/* n pixels of a picture starting at (x, y), as premultiplied ARGB */
void __bx_picture_read(bx_picture *p, int x, int y, int n, uint32_t *out);

/* ---- bx_render.c ---- */
bx_picture *__bx_picture_get(uint32_t id, uint32_t *bad, int *err);
/* sets the clip to rects (malloc'd, taken over; n < 0: no clip) at (x, y) */
void __bx_picture_clip(bx_picture *p, bx_rect *rects, int n, int x, int y);
#endif
